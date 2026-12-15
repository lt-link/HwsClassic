/* SPDX-License-Identifier: GPL-2.0-only */
/* Register numbering and DMA layout follow HwsSDVideo/device.cpp. */
#ifndef HWS_SD_HW_H
#define HWS_SD_HW_H

static void __iomem *sd_bar(struct hws_pcie_dev *dev)
{
	return dev->info.mem[0].internal_addr;
}

static u32 sd_read(struct hws_pcie_dev *dev, int reg)
{
	if (READ_ONCE(dev->mmio_dead))
		return U32_MAX;
	return ioread32(sd_bar(dev) + CVBS_IN_BASE + 4 * reg);
}

static void sd_write(struct hws_pcie_dev *dev, int reg, u32 value)
{
	if (!READ_ONCE(dev->mmio_dead))
		iowrite32(value, sd_bar(dev) + CVBS_IN_BASE + 4 * reg);
}

static void sd_enable(struct hws_pcie_dev *dev, int reg, int ch, bool on)
{
	unsigned long flags;
	u32 mask;

	spin_lock_irqsave(&dev->reg_lock, flags);
	mask = sd_read(dev, reg);
	if (mask != U32_MAX && (!on || dev->m_bStartRun))
		sd_write(dev, reg, on ? mask | BIT(ch) : mask & ~BIT(ch));
	spin_unlock_irqrestore(&dev->reg_lock, flags);
}

static int ReadChipId(struct hws_pcie_dev *dev)
{
	u32 ver;

	if (dev->dwVendorID != 0x8888 ||
	    (dev->dwDeviceID != 0x5301 && dev->dwDeviceID != 0x5304))
		return -ENODEV;
	ver = sd_read(dev, 88);
	if (ver == U32_MAX || (ver >> 28) > 2)
		return -ENODEV;
	dev->m_Device_Version = (ver >> 8) & 0xff;
	dev->m_Device_SubVersion = (ver >> 16) & 0xff;
	dev->port = (ver >> 24) & 3;
	dev->packing = ver >> 28;
	dev->m_nMaxChl = MAX_VID_CHANNELS;
	dev->m_nCurreMaxVideoChl = dev->dwDeviceID == 0x5301 ? 1 : 4;
	dev->audio_channels = dev->dwDeviceID == 0x5301 ? 1 : 0;
	if (pci_resource_len(dev->pdev, 0) < CVBS_IN_BASE + 4 *
	    ((dev->m_Device_Version > 121 ? 130 : 96) + dev->m_nCurreMaxVideoChl))
		return -ENODEV;
	if (dma_set_mask_and_coherent(&dev->pdev->dev, DMA_BIT_MASK(64)) &&
	    dma_set_mask_and_coherent(&dev->pdev->dev, DMA_BIT_MASK(32)))
		return -EIO;

	sd_write(dev, 0, 0);
	udelay(100);
	sd_write(dev, 0, 0x10);
	udelay(500);
	if (dev->m_Device_Version > 121)
		sd_write(dev, 9, SD_FRAME_BYTES / 16);
	return 0;
}

/* Firmware 123+ implements the packed colour controls at 91 + 2*ch. */
static int sd_set_control(struct v4l2_ctrl *ctrl)
{
	struct hws_video *v = container_of(ctrl->handler, struct hws_video, controls);
	u32 shift;

	switch (ctrl->id) {
	case V4L2_CID_BRIGHTNESS: shift = 0; break;
	case V4L2_CID_CONTRAST: shift = 8; break;
	case V4L2_CID_HUE: shift = 16; break;
	case V4L2_CID_SATURATION: shift = 24; break;
	default: return -EINVAL;
	}
	WRITE_ONCE(v->csc, (v->csc & ~(0xffU << shift)) | ((u32)ctrl->val << shift));
	return 0;
}

static const struct v4l2_ctrl_ops sd_ctrl_ops = {
	.s_ctrl = sd_set_control,
};

static int sd_init_controls(struct hws_video *v)
{
	static const u32 ids[] = { V4L2_CID_BRIGHTNESS, V4L2_CID_CONTRAST,
				   V4L2_CID_HUE, V4L2_CID_SATURATION };
	unsigned int i;
	int ret;

	if (v->dev->m_Device_Version <= 122)
		return 0;
	v->csc = 0x80808080;
	ret = v4l2_ctrl_handler_init(&v->controls, ARRAY_SIZE(ids));
	if (ret)
		return ret;
	v->controls_initialized = true;
	for (i = 0; i < ARRAY_SIZE(ids); ++i)
		v4l2_ctrl_new_std(&v->controls, &sd_ctrl_ops, ids[i], 0, 255, 1, 128);
	v->vdev.ctrl_handler = &v->controls;
	return v->controls.error;
}

static void DmaMemFreePool(struct hws_pcie_dev *dev)
{
	int i, j;

	for (i = 0; i < MAX_VID_CHANNELS; ++i) {
		if (dev->video[i].controls_initialized)
			v4l2_ctrl_handler_free(&dev->video[i].controls);
		if (dev->dma[i])
			dma_free_coherent(&dev->pdev->dev, SD_DMA_BYTES,
					  dev->dma[i], dev->bus[i]);
		for (j = 0; j < SD_SLOTS; ++j)
			vfree(dev->video[i].raw[j]);
		vfree(dev->video[i].decoded);
	}
}

static int DmaMemAllocPool(struct hws_pcie_dev *dev)
{
	int i, j;

	/* classic_stop frees partial allocations on every failure path. */
	for (i = 0; i < MAX_VID_CHANNELS; ++i) {
		dev->dma[i] = dma_alloc_coherent(&dev->pdev->dev, SD_DMA_BYTES,
						  &dev->bus[i], GFP_KERNEL);
		if (!dev->dma[i]) {
			dev_err(&dev->pdev->dev, "SD DMA bank %d: cannot allocate %u bytes\n",
				i, (unsigned int)SD_DMA_BYTES);
			return -ENOMEM;
		}
		if ((dev->bus[i] & (SD_WINDOW - 1)) > SD_WINDOW - SD_DMA_BYTES) {
			dev_err(&dev->pdev->dev, "SD DMA bank %d crosses AXI window\n", i);
			return -ENOMEM;
		}
	}
	for (i = 0; i < dev->m_nCurreMaxVideoChl; ++i) {
		int ret = sd_init_controls(&dev->video[i]);

		if (ret)
			return ret;
		for (j = 0; j < SD_SLOTS; ++j) {
			dev->video[i].raw[j] = vmalloc(SD_FRAME_BYTES);
			if (!dev->video[i].raw[j])
				return -ENOMEM;
		}
		dev->video[i].decoded = vmalloc(SD_FRAME_BYTES);
		if (!dev->video[i].decoded)
			return -ENOMEM;
	}
	return 0;
}

/* One IRQ pair transfers a field for interlaced sources. */
static bool sd_layout(struct sd_layout *out, u32 timing, bool field, u32 packing)
{
	unsigned int w = timing & 0xffff, h = timing >> 16;
	unsigned int bytes;

	if (!w || !h || (w & 1) || w > 1024 || h > 768 ||
	    (field && (w != 720 || (h != 240 && h != 288))) ||
	    (packing && (w % 16 || h % (packing == 1 ? 2 : 4))))
		return false;
	bytes = w * h * (packing == 0 ? 8 : packing == 1 ? 6 : 5) / 4;
	out->width = w;
	out->lines = h;
	out->interlaced = field;
	out->total = bytes;
	out->upper = round_down(bytes / 2, 2048U);
	return out->upper >= 4 * w && bytes <= SD_FRAME_BYTES;
}

static void InitVideoSys(struct hws_pcie_dev *dev, int unused)
{
	int i;

	sd_write(dev, 0, 0);
	for (i = 0; i < MAX_VID_CHANNELS; ++i) {
		void __iomem *table = sd_bar(dev) + 0x208 + 8 * i;
		u32 addr = lower_32_bits(dev->bus[i]);
		u32 axi = (i + 1) * SD_WINDOW + (addr & (SD_WINDOW - 1));

		iowrite32(upper_32_bits(dev->bus[i]), table);
		iowrite32(addr & ~(SD_WINDOW - 1), table + 4);
		ioread32(table);
		ioread32(table + 4);
		sd_write(dev, 16 + i, axi);
		sd_write(dev, 50 + i, dev->video[i].input.upper / 16);
		sd_read(dev, 16 + i);
		sd_read(dev, 50 + i);
		sd_write(dev, 24 + i, axi + SD_AUDIO_OFFSET);
		sd_read(dev, 24 + i);
	}
	for (i = 0; i < dev->m_nCurreMaxVideoChl; ++i) {
		sd_enable(dev, 2, i, false);
		sd_enable(dev, 3, i, false);
	}
	iowrite32(0x3ffff, sd_bar(dev) + 0x134);
	sd_write(dev, 0, 0x80000000);
	udelay(500);
	sd_write(dev, 0, 0x80ffffff);
	sd_write(dev, 0, 0x13);
	WRITE_ONCE(dev->m_bStartRun, true);
}

static void StopDevice(struct hws_pcie_dev *dev)
{
	int i;

	WRITE_ONCE(dev->m_bStartRun, false);
	sd_write(dev, 0, 0x10);
	for (i = 0; i < 10000; ++i) {
		u32 status = sd_read(dev, 0);

		if (status == U32_MAX)
			return;
		if (!(status & BIT(3)))
			break;
		udelay(10);
	}
	if (i == 10000)
		dev_warn(&dev->pdev->dev, "SD DMA stop timeout\n");
	usleep_range(3000, 4000);
	for (i = 0; i < dev->m_nCurreMaxVideoChl; ++i) {
		sd_enable(dev, 2, i, false);
		sd_enable(dev, 3, i, false);
	}
}

static void sd_update_signal(struct hws_video *video)
{
	struct hws_pcie_dev *dev = video->dev;
	int ch = video->index;
	u32 status = sd_read(dev, 5);
	struct sd_layout next;
	unsigned long flags;
	bool valid = status != U32_MAX && (status & BIT(ch)) &&
		sd_layout(&next, sd_read(dev, 90 + ch * 2), status & BIT(ch + 8),
			  dev->packing);

	if (valid && dev->m_Device_Version > 121) {
		u32 size = (video->curren_out_height << 16) | video->current_out_width;
		u32 fps = video->current_out_framerate;

		/* 1440x1080 is software only. Never ask the SD FPGA to upscale. */
		if (video->current_out_width > 1024)
			size = (next.lines << (16 + next.interlaced)) | next.width;
		if (sd_read(dev, 120 + ch) != size)
			sd_write(dev, 120 + ch, size);
		if (sd_read(dev, 130 + ch) != fps)
			sd_write(dev, 130 + ch, fps);
		if (dev->m_Device_Version > 122) {
			u32 csc = READ_ONCE(video->csc);

			if (sd_read(dev, 91 + ch * 2) != csc)
				sd_write(dev, 91 + ch * 2, csc);
		}
	}
	spin_lock_irqsave(&dev->videoslock[ch], flags);
	if (valid != video->signal || (valid &&
	    (next.width != video->input.width || next.lines != video->input.lines ||
	     next.interlaced != video->input.interlaced))) {
		video->epoch++;
		video->upper_valid = false;
		video->head = video->tail = video->ready = 0;
		video->signal = valid;
		if (valid) {
			video->input = next;
			sd_write(dev, 50 + ch, next.upper / 16);
		}
	}
	spin_unlock_irqrestore(&dev->videoslock[ch], flags);
}

static int MainKsThreadHandle(void *data)
{
	struct hws_pcie_dev *dev = data;
	int i;

	while (!kthread_should_stop()) {
		for (i = 0; i < dev->m_nCurreMaxVideoChl; ++i) {
			struct hws_video *v = &dev->video[i];

			mutex_lock(&v->delivery);
			if (v->running) {
				sd_update_signal(v);
				if (!v->signal)
					queue_work(dev->wq, &v->videowork);
			}
			mutex_unlock(&v->delivery);
		}
		msleep_interruptible(100);
	}
	return 0;
}

#endif
