/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Included once per product, after the private hardware routines. The
 * hws_pcie_dev layouts differ, so these helpers must have internal linkage.
 */
#ifndef HWS_CLASSIC_LIFECYCLE_H
#define HWS_CLASSIC_LIFECYCLE_H
#include <linux/kref.h>

/* Some families have fewer PCM inputs than video inputs. */
#ifndef CLASSIC_AUDIO_CHANNELS
#define CLASSIC_AUDIO_CHANNELS(dev) ((dev)->m_nCurreMaxVideoChl)
#endif

#ifndef CLASSIC_PORT_ID
#define CLASSIC_PORT_ID(dev) ((dev)->m_Device_PortID)
#endif

struct classic_instance {
	struct hws_pcie_dev dev;
	struct kref refs;
	unsigned int adapters;
	unsigned int nodes;
};

/* PCI owns one reference through hardware teardown. Video adapters and
 * disconnected sound cards can outlive the PCI binding and even a replug. */
static void classic_instance_release(struct kref *ref)
{
	struct classic_instance *instance = container_of(ref, struct classic_instance, refs);

	pci_dev_put(instance->dev.pdev);
	kfree(instance);
}

#if CLASSIC_AUDIO_TASKLETS || defined(CLASSIC_HAS_LINEIN)
static void classic_sound_release(struct snd_card *card)
{
	struct classic_instance *instance = card->private_data;

	kref_put(&instance->refs, classic_instance_release);
}

static void classic_retire_sound(struct classic_instance *instance, struct snd_card *card)
{
	if (!card)
		return;
	/* PCM callbacks use pcm->private_data. The card itself is driver-owned
	 * until this handoff, even after snd_card_disconnect(). */
	kref_get(&instance->refs);
	card->private_data = instance;
	card->private_free = classic_sound_release;
	snd_card_free_when_closed(card);
}
#endif

static void classic_v4l2_release(struct v4l2_device *adapter)
{
	struct hws_video *video = container_of(adapter, struct hws_video, v4l2_dev);
	struct classic_instance *instance = container_of(video->dev, struct classic_instance, dev);

	kref_put(&instance->refs, classic_instance_release);
}

static int classic_register_video(struct classic_instance *instance)
{
	struct hws_pcie_dev *dev = &instance->dev;
	int i, ret;

	for (i = 0; i < dev->m_nCurreMaxVideoChl; ++i) {
		struct hws_video *video = &dev->video[i];
		struct video_device *vdev = &video->vdev;
		struct vb2_queue *q = &video->vq;

		video->dev = dev;
		video->v4l2_dev.release = classic_v4l2_release;
		ret = v4l2_device_register(&dev->pdev->dev, &video->v4l2_dev);
		if (ret)
			return ret;
		kref_get(&instance->refs);
		instance->adapters++;

		video->index = i;
		video->std = V4L2_STD_NTSC_M;
		video->pixfmt = V4L2_PIX_FMT_YUYV;
		video->m_Curr_Brightness = BrightnessDefault;
		video->m_Curr_Contrast = ContrastDefault;
		video->m_Curr_Saturation = SaturationDefault;
		video->m_Curr_Hue = HueDefault;

		mutex_init(&video->video_lock);
		mutex_init(&video->queue_lock);
		mutex_init(&video->ioctl_lock);
		spin_lock_init(&video->consumers_lock);
		spin_lock_init(&video->slock);
		INIT_LIST_HEAD(&video->consumers);
		INIT_LIST_HEAD(&video->queue);
		atomic_set(&video->engine_users, 0);
		mutex_init(&video->cache.writer);
		mutex_init(&video->cache.reader);
		INIT_WORK(&video->videowork, classic_source_work);

		vdev->device_caps = V4L2_CAP_VIDEO_CAPTURE | V4L2_CAP_STREAMING;
		vdev->v4l2_dev = &video->v4l2_dev;
		vdev->lock = &video->ioctl_lock;
		vdev->fops = &hws_fops;
		snprintf(vdev->name, sizeof(vdev->name), "%s %u D%u %s",
			 HWS_VIDEO_NAME, CLASSIC_PORT_ID(dev) * dev->m_nCurreMaxVideoChl + i + 1,
			 (unsigned int)CLASSIC_PORT_ID(dev), pci_name(dev->pdev));
		vdev->release = video_device_release_empty;
		vdev->vfl_dir = VFL_DIR_RX;
		vdev->ioctl_ops = &hws_ioctl_fops;
		video_set_drvdata(vdev, video);

		q->type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
		q->io_modes = VB2_READ | VB2_MMAP | VB2_USERPTR;
		q->gfp_flags = GFP_DMA32;
		q->drv_priv = video;
		q->buf_struct_size = sizeof(struct hwsvideo_buffer);
		q->ops = &hwspcie_video_qops;
		q->mem_ops = &vb2_vmalloc_memops;
		q->timestamp_flags = V4L2_BUF_FLAG_TIMESTAMP_MONOTONIC;
		q->lock = &video->ioctl_lock;
		q->dev = &dev->pdev->dev;
		vdev->queue = q;
		ret = vb2_queue_init(q);
		if (ret)
			return ret;
#if LINUX_VERSION_CODE < KERNEL_VERSION(5, 7, 0)
		ret = video_register_device(vdev, VFL_TYPE_GRABBER, -1);
#else
		ret = video_register_device(vdev, VFL_TYPE_VIDEO, -1);
#endif
		if (ret) {
			vb2_queue_release(q);
			return ret;
		}
		instance->nodes++;
	}
	return 0;
}

static int classic_request_irq(struct hws_pcie_dev *dev)
{
	struct pci_dev *pdev = dev->pdev;
	unsigned long flags = 0;
	int irq, ret;

	ret = pci_alloc_irq_vectors(pdev, 1, 1, PCI_IRQ_MSI);
	if (ret < 0) {
		ret = pci_alloc_irq_vectors(pdev, 1, 1, HWS_PCI_IRQ_INTX_FLAG);
		if (ret < 0)
			return ret;
		flags = IRQF_SHARED;
	} else {
		dev->msi_enabled = 1;
	}
	dev->irq_vectors_allocated = 1;
	irq = pci_irq_vector(pdev, 0);
	if (irq < 0)
		return irq;
	ret = request_irq(irq, irqhandler, flags, pci_name(pdev), dev);
	if (!ret)
		dev->irq_line = irq;
	return ret;
}

/* Also used on partial startup, once the product tasklets are initialized. */
static void classic_stop(struct classic_card *card)
{
	struct classic_instance *instance = card->priv;
	struct hws_pcie_dev *dev = &instance->dev;
	unsigned int i;

	WRITE_ONCE(dev->removing, true);
	if (pci_channel_offline(card->pdev) || !pci_device_is_present(card->pdev))
		WRITE_ONCE(dev->mmio_dead, true);

	for (i = 0; i < instance->nodes; ++i) {
		struct hws_video *video = &dev->video[i];
		struct hws_vfh_ctx *ctx;
		unsigned long flags;

		WRITE_ONCE(video->cache.dead, true);
		/* Wake DQBUF and poll before taking any sleeping lock. */
		spin_lock_irqsave(&video->consumers_lock, flags);
		list_for_each_entry(ctx, &video->consumers, node)
			vb2_queue_error(&ctx->vbq);
		spin_unlock_irqrestore(&video->consumers_lock, flags);
		video_unregister_device(&video->vdev);
		/* Open, release and VB2 operations serialize here. A sleeping
		 * DQBUF drops this mutex. No spinlock across streamoff. */
		mutex_lock(&video->ioctl_lock);
		list_for_each_entry(ctx, &video->consumers, node) {
			if (vb2_is_streaming(&ctx->vbq))
				vb2_streamoff(&ctx->vbq, ctx->vbq.type);
			classic_detach(ctx);
			vb2_queue_error(&ctx->vbq);
		}
		mutex_unlock(&video->ioctl_lock);
	}
#if CLASSIC_AUDIO_TASKLETS
	for (i = 0; i < CLASSIC_AUDIO_CHANNELS(dev); ++i)
		if (dev->audio[i].card)
			snd_card_disconnect(dev->audio[i].card);
#endif

#ifdef CLASSIC_HAS_LINEIN
	if (dev->m_nCurreMaxLineInChl)
		linein_disconnect(dev);
#endif
	if (dev->mMain_tsk)
		kthread_stop(dev->mMain_tsk);
	if (dev->m_bStartRun && !READ_ONCE(dev->mmio_dead))
		StopDevice(dev);
	WRITE_ONCE(dev->m_bStartRun, 0);
	WRITE_ONCE(dev->mmio_dead, true);
	if (dev->irq_line >= 0)
		free_irq(dev->irq_line, dev);
	if (dev->irq_vectors_allocated)
		pci_free_irq_vectors(card->pdev);
	for (i = 0; i < CLASSIC_VIDEO_TASKLETS; ++i)
		tasklet_kill(&dev->dpc_video_tasklet[i]);
#if CLASSIC_AUDIO_TASKLETS
	for (i = 0; i < CLASSIC_AUDIO_TASKLETS; ++i)
		tasklet_kill(&dev->dpc_audio_tasklet[i]);
#endif
#ifdef CLASSIC_HAS_LINEIN
	linein_drain(dev);
	classic_retire_sound(instance, dev->linein.card);
#endif
	if (dev->wq)
		destroy_workqueue(dev->wq);
	if (dev->auwq)
		destroy_workqueue(dev->auwq);

	/* Embedded video devices must outlive any file handles still closing. */
	for (i = 0; i < instance->adapters; ++i) {
		struct hws_video *video = &dev->video[i];

		v4l2_device_unregister(&video->v4l2_dev);
		v4l2_device_put(&video->v4l2_dev);
		if (i < instance->nodes)
			vb2_queue_release(&video->vq);
	}
#if CLASSIC_AUDIO_TASKLETS
	for (i = 0; i < CLASSIC_AUDIO_CHANNELS(dev); ++i) {
		classic_retire_sound(instance, dev->audio[i].card);
		vfree(dev->audio[i].resampled_buf);
	}
#endif
	pci_clear_master(card->pdev);
	DmaMemFreePool(dev);
	card->priv = NULL;
	dev_info(&card->pdev->dev, "hardware released, outstanding video/audio refs=%u\n",
		 kref_read(&instance->refs) - 1);
	kref_put(&instance->refs, classic_instance_release);
}

static int classic_start(struct classic_card *card)
{
	struct pci_dev *pdev = card->pdev;
	struct classic_instance *instance;
	struct hws_pcie_dev *dev;
	int ret;

	/* All backends read the chip version at register 88 in BAR0. */
	if (pci_resource_len(pdev, 0) < CVBS_IN_BASE + 89 * PCIE_BARADDROFSIZE)
		return -ENODEV;
	instance = kzalloc(sizeof(*instance), GFP_KERNEL);
	if (!instance)
		return -ENOMEM;
	dev = &instance->dev;
	dev->pdev = pdev;
	dev->dwDeviceID = pdev->device;
	dev->dwVendorID = pdev->vendor;
	dev->irq_line = -1;
	dev->info.mem[0].internal_addr = card->bar0;
	dev->info.mem[0].size = pci_resource_len(pdev, 0);
	dev->info.mem[0].memtype = UIO_MEM_PHYS;
	dev->map_bar0_addr = (u32 *)card->bar0;

	ret = ReadChipId(dev);
	if (ret || dev->m_nMaxChl < 1 || dev->m_nMaxChl > MAX_VID_CHANNELS ||
	    dev->m_nCurreMaxVideoChl < 1 ||
	    dev->m_nCurreMaxVideoChl > CLASSIC_VIDEO_TASKLETS ||
	    (CLASSIC_AUDIO_TASKLETS && CLASSIC_AUDIO_CHANNELS(dev) > CLASSIC_AUDIO_TASKLETS) ||
	    dev->m_nCurreMaxVideoChl > dev->m_nMaxChl) {
		kfree(instance);
		return ret < 0 ? ret : -ENODEV;
	}
#ifdef CLASSIC_HAS_LINEIN
	spin_lock_init(&dev->audio_enable_lock);
	spin_lock_init(&dev->linein.lock);
	mutex_init(&dev->linein.drain);
	tasklet_init(&dev->linein.tasklet, linein_audio_done, (unsigned long)dev);
#endif
	kref_init(&instance->refs);
	pci_dev_get(pdev);
	classic_init_channels(dev);
	card->priv = instance;

	dev->wq = create_singlethread_workqueue("HwsClassic-video");
#if CLASSIC_AUDIO_TASKLETS
	if (CLASSIC_AUDIO_CHANNELS(dev))
		dev->auwq = create_singlethread_workqueue("HwsClassic-audio");
#endif
	if (!dev->wq || (CLASSIC_AUDIO_TASKLETS && CLASSIC_AUDIO_CHANNELS(dev) && !dev->auwq)) {
		ret = -ENOMEM;
		goto fail;
	}
	ret = DmaMemAllocPool(dev);
	if (ret) {
		if (ret != -ERANGE)
			ret = -ENOMEM;
		goto fail;
	}
	ret = classic_request_irq(dev);
	if (ret)
		goto fail;
	InitVideoSys(dev, 0);
	hws_adapters_init(dev);
	dev->mMain_tsk = kthread_run(MainKsThreadHandle, dev, "hws-%s", pci_name(pdev));
	if (IS_ERR(dev->mMain_tsk)) {
		ret = PTR_ERR(dev->mMain_tsk);
		dev->mMain_tsk = NULL;
		goto fail;
	}
	ret = classic_register_video(instance);
	if (ret)
		goto fail;
#if CLASSIC_AUDIO_TASKLETS
	if (CLASSIC_AUDIO_CHANNELS(dev)) {
		ret = hws_audio_register(dev);
		if (ret)
			goto fail;
	}
#endif
#ifdef CLASSIC_HAS_LINEIN
	if (dev->m_nCurreMaxLineInChl) {
		ret = linein_register(dev);
		if (ret)
			goto fail;
		dev_info(&pdev->dev, "DIP=%u LineIn=%u ALSA=%s\n",
			 dev->m_Device_PortID, dev->m_Device_PortID + 1, dev->linein.card->id);
	}
#endif
	dev_info(&pdev->dev, "%s version %u.%u channels %d IRQ %d (%s) VideoLive=%d\n",
		 card->backend->name, (unsigned int)dev->m_Device_Version,
		 (unsigned int)dev->m_Device_SubVersion, dev->m_nCurreMaxVideoChl,
		 dev->irq_line, dev->msi_enabled ? "MSI" : "INTx", VideoLive);
	return 0;
fail:
	classic_stop(card);
	return ret;
}

#endif
