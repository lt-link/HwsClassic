/* SPDX-License-Identifier: GPL-2.0-only */
/* Included by the VideoPro and UHDX1 backends after their MMIO helpers. */
#ifndef CLASSIC_LINEIN_H
#define CLASSIC_LINEIN_H

#define CLASSIC_HAS_LINEIN 1
#define LINEIN_PACKET 4096U
/* Linux DMA blocks are 4 MiB. Keep the existing embedded PCM at -10 KiB
 * and the DDK Line In address at -20 KiB relative to the same block end.
 * The largest active block-0 payload is 1080p YUYV or 1/4 of 3840x2160.
 */
#define LINEIN_OFFSET (MAX_MM_VIDEO_SIZE - 20U * 1024)
#define LINEIN_IRQ BIT(12)

static bool linein_dma_valid(struct hws_pcie_dev *dev)
{
	u64 start = dev->m_pbyVideo_phys[0];

	BUILD_BUG_ON(LINEIN_OFFSET + 2 * LINEIN_PACKET > MAX_MM_VIDEO_SIZE - MAX_AUDIO_CAP_SIZE);
	BUILD_BUG_ON(1920U * 1080 * 2 > LINEIN_OFFSET);
	BUILD_BUG_ON(3840U * 2160 * 2 / 4 > LINEIN_OFFSET);
	if (dev->m_MaxHWVideoBufferSize != MAX_MM_VIDEO_SIZE)
		return false;
	return (start & PCI_E_BAR_ADD_LOWMASK) <= PCIEBAR_AXI_BASE - MAX_MM_VIDEO_SIZE;
}

static void linein_program(struct hws_pcie_dev *dev)
{
	u32 offset = (dev->m_pbyVideo_phys[0] & PCI_E_BAR_ADD_LOWMASK) + LINEIN_OFFSET;
	u32 reg = CBVS_IN_BUF_BASE + 12 * PCIE_BARADDROFSIZE;

	/* DDK: audio 4 uses the first PCI translation window, not window 5. */
	WRITE_REGISTER_ULONG(dev, reg, PCIEBAR_AXI_BASE + offset);
	READ_REGISTER_ULONG(dev, reg);
}

static const struct snd_pcm_hardware linein_pcm_hw = {
	.info = SNDRV_PCM_INFO_INTERLEAVED | SNDRV_PCM_INFO_BLOCK_TRANSFER |
		SNDRV_PCM_INFO_MMAP | SNDRV_PCM_INFO_MMAP_VALID,
	.formats = SNDRV_PCM_FMTBIT_S16_LE,
	.rates = SNDRV_PCM_RATE_48000,
	.rate_min = 48000, .rate_max = 48000,
	.channels_min = 2, .channels_max = 2,
	.buffer_bytes_max = 65536,
	.period_bytes_min = LINEIN_PACKET,
	.period_bytes_max = 16384,
	.periods_min = 2, .periods_max = 16,
};

static int linein_pcm_open(struct snd_pcm_substream *s)
{
	s->runtime->hw = linein_pcm_hw;
	return 0;
}

static int linein_pcm_params(struct snd_pcm_substream *s, struct snd_pcm_hw_params *p)
{
	return snd_pcm_lib_malloc_pages(s, params_buffer_bytes(p));
}

static int linein_pcm_trigger(struct snd_pcm_substream *s, int cmd);

/* ALSA hw_free and PCI removal may run concurrently. */
static void linein_drain(struct hws_pcie_dev *dev)
{
	mutex_lock(&dev->linein.drain);
	tasklet_kill(&dev->linein.tasklet);
	mutex_unlock(&dev->linein.drain);
}

static int linein_pcm_free(struct snd_pcm_substream *s)
{
	struct hws_pcie_dev *dev = snd_pcm_substream_chip(s);

	linein_pcm_trigger(s, SNDRV_PCM_TRIGGER_STOP);
	/* A tasklet may have dropped the lock to notify ALSA. */
	linein_drain(dev);
	return snd_pcm_lib_free_pages(s);
}

static int linein_pcm_prepare(struct snd_pcm_substream *s)
{
	struct hws_pcie_dev *dev = snd_pcm_substream_chip(s);
	struct classic_linein *a = &dev->linein;
	unsigned long flags;

	spin_lock_irqsave(&a->lock, flags);
	if (a->removing || !READ_ONCE(dev->m_bStartRun) || READ_ONCE(dev->m_PciDeviceLost)) {
		spin_unlock_irqrestore(&a->lock, flags);
		return -ENODEV;
	}
	a->position = a->period_used = 0;
	spin_unlock_irqrestore(&a->lock, flags);
	return 0;
}

static int linein_pcm_trigger(struct snd_pcm_substream *s, int cmd)
{
	struct hws_pcie_dev *dev = snd_pcm_substream_chip(s);
	struct classic_linein *a = &dev->linein;
	unsigned long flags;
	bool start = cmd == SNDRV_PCM_TRIGGER_START;

	if (!start && cmd != SNDRV_PCM_TRIGGER_STOP)
		return -EINVAL;
	spin_lock_irqsave(&a->lock, flags);
	if (start && (a->removing || !READ_ONCE(dev->m_bStartRun) ||
		      READ_ONCE(dev->m_PciDeviceLost))) {
		spin_unlock_irqrestore(&a->lock, flags);
		return -ENODEV;
	}
	if (!a->removing && (start || a->stream))
		EnableAudioCapture(dev, 4, start);
	a->pending = false;
	a->stream = start ? s : NULL;
	spin_unlock_irqrestore(&a->lock, flags);
	return 0;
}

static int linein_pcm_close(struct snd_pcm_substream *s)
{
	return linein_pcm_trigger(s, SNDRV_PCM_TRIGGER_STOP);
}

static snd_pcm_uframes_t linein_pcm_pointer(struct snd_pcm_substream *s)
{
	struct hws_pcie_dev *dev = snd_pcm_substream_chip(s);

	return READ_ONCE(dev->linein.position);
}

static const struct snd_pcm_ops linein_pcm_ops = {
	.open = linein_pcm_open,
	.close = linein_pcm_close,
	.ioctl = snd_pcm_lib_ioctl,
	.hw_params = linein_pcm_params,
	.hw_free = linein_pcm_free,
	.prepare = linein_pcm_prepare,
	.trigger = linein_pcm_trigger,
	.pointer = linein_pcm_pointer,
};

static void linein_audio_done(unsigned long data)
{
	struct hws_pcie_dev *dev = (struct hws_pcie_dev *)data;
	struct classic_linein *a = &dev->linein;
	struct snd_pcm_substream *s;
	struct snd_pcm_runtime *rt;
	unsigned long flags;
	const unsigned int frames = LINEIN_PACKET / 4;
	unsigned int first;
	u8 *src;
	bool notify = false;

	spin_lock_irqsave(&a->lock, flags);
	s = a->stream;
	if (!a->pending || !s)
		goto out;
	a->pending = false;
	rt = s->runtime;
	if (!rt->dma_area || rt->buffer_size < frames ||
	    a->position >= rt->buffer_size || !rt->period_size)
		goto out;
	src = dev->m_pbyVideoBuffer[0] + LINEIN_OFFSET + (a->half ? 0 : LINEIN_PACKET);
	first = min_t(unsigned int, frames, rt->buffer_size - a->position);
	dma_rmb();
	memcpy(rt->dma_area + 4 * a->position, src, first * 4);
	if (first < frames)
		memcpy(rt->dma_area, src + first * 4, (frames - first) * 4);
	WRITE_ONCE(a->position, (a->position + frames) % rt->buffer_size);
	a->period_used += frames;
	if (a->period_used >= rt->period_size) {
		a->period_used -= rt->period_size;
		notify = true;
	}
out:
	spin_unlock_irqrestore(&a->lock, flags);
	if (notify)
		snd_pcm_period_elapsed(s);
}

static void linein_irq(struct hws_pcie_dev *dev)
{
	struct classic_linein *a = &dev->linein;
	unsigned long flags;

	spin_lock_irqsave(&a->lock, flags);
	if (a->stream && !a->removing) {
		a->half = READ_REGISTER_ULONG(dev, CVBS_IN_BASE + 44 * PCIE_BARADDROFSIZE) & 1;
		a->pending = true;
		tasklet_schedule(&a->tasklet);
	}
	spin_unlock_irqrestore(&a->lock, flags);
}

static void linein_disconnect(struct hws_pcie_dev *dev)
{
	struct classic_linein *a = &dev->linein;
	unsigned long flags;

	spin_lock_irqsave(&a->lock, flags);
	a->removing = true;
	a->pending = false;
	a->stream = NULL;
	if (dev->m_bStartRun)
		EnableAudioCapture(dev, 4, 0);
	spin_unlock_irqrestore(&a->lock, flags);
	if (a->card)
		snd_card_disconnect(a->card);
}

static int linein_register(struct hws_pcie_dev *dev)
{
	struct snd_card *card;
	struct snd_pcm *pcm;
	char id[16];
	int ret;

	if (!dev->m_nCurreMaxLineInChl)
		return -ENODEV;
	/* Keep the DDK number, disambiguate identical DIP settings by PCI address. */
	snprintf(id, sizeof(id), "HLI%02u%04x%02x%02x", dev->m_Device_PortID + 1,
		 pci_domain_nr(dev->pdev->bus) & 0xffff, dev->pdev->bus->number, dev->pdev->devfn);
	ret = snd_card_new(&dev->pdev->dev, -1, id, THIS_MODULE, 0, &card);
	if (ret < 0)
		return ret;
	dev->linein.card = card;
	strscpy(card->driver, KBUILD_MODNAME, sizeof(card->driver));
	snprintf(card->shortname, sizeof(card->shortname), "Hws LineIn %u %s", dev->m_Device_PortID + 1, pci_name(dev->pdev));
	snprintf(card->longname, sizeof(card->longname), "%s (DIP %u)",
		 card->shortname, dev->m_Device_PortID);
	ret = snd_pcm_new(card, "Hws LineIn", 0, 0, 1, &pcm);
	if (ret < 0)
		return ret;
	pcm->private_data = dev;
	strscpy(pcm->name, card->shortname, sizeof(pcm->name));
	snd_pcm_set_ops(pcm, SNDRV_PCM_STREAM_CAPTURE, &linein_pcm_ops);
	snd_pcm_lib_preallocate_pages_for_all(pcm, SNDRV_DMA_TYPE_CONTINUOUS,
#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 19, 0)
					     card->dev,
#else
					     snd_dma_continuous_data(GFP_KERNEL),
#endif
					     65536, 65536);
	return snd_card_register(card);
}

#endif
