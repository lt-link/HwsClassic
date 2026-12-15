/* SPDX-License-Identifier: GPL-2.0-only */
/* Only 8888:5301 exposes the SD PCM input. */
#ifndef HWS_SD_AUDIO_H
#define HWS_SD_AUDIO_H

static const struct snd_pcm_hardware sd_pcm_hw = {
	.info = SNDRV_PCM_INFO_INTERLEAVED | SNDRV_PCM_INFO_BLOCK_TRANSFER |
		SNDRV_PCM_INFO_MMAP | SNDRV_PCM_INFO_MMAP_VALID,
	.formats = SNDRV_PCM_FMTBIT_S16_LE,
	.rates = SNDRV_PCM_RATE_48000,
	.rate_min = 48000, .rate_max = 48000,
	.channels_min = 2, .channels_max = 2,
	.buffer_bytes_max = 65536,
	.period_bytes_min = SD_AUDIO_PACKET,
	.period_bytes_max = 16384,
	.periods_min = 2, .periods_max = 16,
};

static int sd_pcm_open(struct snd_pcm_substream *s)
{
	s->runtime->hw = sd_pcm_hw;
	return 0;
}

static int sd_pcm_params(struct snd_pcm_substream *s, struct snd_pcm_hw_params *p)
{
	return snd_pcm_lib_malloc_pages(s, params_buffer_bytes(p));
}

static int sd_pcm_free(struct snd_pcm_substream *s)
{
	struct hws_pcie_dev *dev = snd_pcm_substream_chip(s);

	/* A tasklet may have dropped the lock to notify ALSA. */
	tasklet_kill(&dev->dpc_audio_tasklet[0]);
	return snd_pcm_lib_free_pages(s);
}

static int sd_pcm_prepare(struct snd_pcm_substream *s)
{
	struct hws_pcie_dev *dev = snd_pcm_substream_chip(s);
	struct hws_audio *a = &dev->audio[0];
	unsigned long flags;

	spin_lock_irqsave(&a->lock, flags);
	a->position = a->period_used = 0;
	spin_unlock_irqrestore(&a->lock, flags);
	return 0;
}

static int sd_pcm_trigger(struct snd_pcm_substream *s, int cmd)
{
	struct hws_pcie_dev *dev = snd_pcm_substream_chip(s);
	struct hws_audio *a = &dev->audio[0];
	unsigned long flags;
	bool start = cmd == SNDRV_PCM_TRIGGER_START;

	if (!start && cmd != SNDRV_PCM_TRIGGER_STOP)
		return -EINVAL;
	if (start && (READ_ONCE(dev->removing) || !READ_ONCE(dev->m_bStartRun)))
		return -ENODEV;
	spin_lock_irqsave(&a->lock, flags);
	a->running = start;
	a->stream = start ? s : NULL;
	if (!READ_ONCE(dev->removing))
		sd_enable(dev, 3, 0, start);
	spin_unlock_irqrestore(&a->lock, flags);
	return 0;
}

static int sd_pcm_close(struct snd_pcm_substream *s)
{
	return sd_pcm_trigger(s, SNDRV_PCM_TRIGGER_STOP);
}

static snd_pcm_uframes_t sd_pcm_pointer(struct snd_pcm_substream *s)
{
	struct hws_pcie_dev *dev = snd_pcm_substream_chip(s);

	return READ_ONCE(dev->audio[0].position);
}

static const struct snd_pcm_ops sd_pcm_ops = {
	.open = sd_pcm_open,
	.close = sd_pcm_close,
	.ioctl = snd_pcm_lib_ioctl,
	.hw_params = sd_pcm_params,
	.hw_free = sd_pcm_free,
	.prepare = sd_pcm_prepare,
	.trigger = sd_pcm_trigger,
	.pointer = sd_pcm_pointer,
};

static void sd_audio_done(unsigned long data)
{
	struct hws_pcie_dev *dev = (struct hws_pcie_dev *)data;
	struct hws_audio *a = &dev->audio[0];
	struct snd_pcm_substream *s;
	struct snd_pcm_runtime *rt;
	unsigned long flags;
	const unsigned int frames = SD_AUDIO_PACKET / 4;
	unsigned int first;
	u8 *src;
	bool notify = false;

	spin_lock_irqsave(&a->lock, flags);
	s = a->stream;
	if (!a->running || !s)
		goto out;
	rt = s->runtime;
	if (!rt->dma_area || rt->buffer_size < frames ||
	    a->position >= rt->buffer_size || !rt->period_size)
		goto out;
	src = (u8 *)dev->dma[0] + SD_AUDIO_OFFSET + (a->half ? 0 : SD_AUDIO_PACKET);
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

static int hws_audio_register(struct hws_pcie_dev *dev)
{
	struct snd_card *card;
	struct snd_pcm *pcm;
	int ret;

	if (dev->dwDeviceID != 0x5301 || dev->audio_channels != 1)
		return -ENODEV;
	ret = snd_card_new(&dev->pdev->dev, -1, NULL, THIS_MODULE, 0, &card);
	if (ret < 0)
		return ret;
	dev->audio[0].card = card;
	strscpy(card->driver, KBUILD_MODNAME, sizeof(card->driver));
	snprintf(card->shortname, sizeof(card->shortname), "HwsSD Audio %u", dev->port + 1);
	snprintf(card->longname, sizeof(card->longname), "%s at %s",
		 card->shortname, pci_name(dev->pdev));
	ret = snd_pcm_new(card, "HwsSD PCM", 0, 0, 1, &pcm);
	if (ret < 0)
		return ret;
	pcm->private_data = dev;
	strscpy(pcm->name, card->shortname, sizeof(pcm->name));
	snd_pcm_set_ops(pcm, SNDRV_PCM_STREAM_CAPTURE, &sd_pcm_ops);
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
