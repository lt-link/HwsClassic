// SPDX-License-Identifier: GPL-2.0-only
/*
 * Longtimetech HwsSDVideo, PCI 8888:5301 and 8888:5304.
 * V4L2 per-file queues adapted from the HwsClassic hws backend.
 * Copyright (C) 2025 Longtimetech
 */
#include "hws.h"
#include "sd_hw.h"
#include "sd_audio.h"

struct sd_mode {
	u32 width, height, fps[4];
};

static const struct sd_mode sd_modes[] = {
	{ 720, 480, { 60, 30 } },
	{ 720, 576, { 50, 25 } },
	{ 640, 480, { 60 } },
	{ 1440, 1080, { 60, 50, 30, 25 } },
};

static const struct sd_mode *sd_find_mode(u32 width, u32 height)
{
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(sd_modes); ++i)
		if (sd_modes[i].width == width && sd_modes[i].height == height)
			return &sd_modes[i];
	return NULL;
}

#define CLASSIC_SD_RATES 1
#include "../../classic_rate.h"

static bool hws_frame_bytes(int w, int h, size_t *size)
{
	if (!sd_find_mode(w, h))
		return false;
	*size = w * h * 2;
	return true;
}

static bool hws_channel_buffers_busy(struct hws_video *video)
{
    struct hws_vfh_ctx *ctx;
    unsigned long flags;
    bool busy = false;
    spin_lock_irqsave(&video->consumers_lock, flags);
    list_for_each_entry(ctx, &video->consumers, node) {
        if (vb2_is_busy(&ctx->vbq)) {
            busy = true;
            break;
        }
    }
    spin_unlock_irqrestore(&video->consumers_lock, flags);
    return busy;
}

static inline struct hws_vfh_ctx *hws_ctx_from_file(struct file *file)
{
    return container_of(file->private_data, struct hws_vfh_ctx, fh);
}

static const struct vb2_ops hwspcie_video_multi_qops;
static int hws_open(struct file *file)
{
    struct hws_video *videodev = video_drvdata(file);
    struct hws_pcie_dev *pdx = videodev->dev;
    unsigned long flags;
    struct hws_vfh_ctx *ctx;
    struct vb2_queue *q;
    int ret;
    ctx = kzalloc(sizeof(*ctx), GFP_KERNEL);
    if (!ctx)
        return -ENOMEM;
    ctx->video = videodev;
    INIT_LIST_HEAD(&ctx->buf_queue);
    spin_lock_init(&ctx->qlock);
    ctx->streaming = false;
    v4l2_fh_init(&ctx->fh, &videodev->vdev);
    file->private_data = &ctx->fh;
    HWS_V4L2_FH_ADD(&ctx->fh, file);
    q = &ctx->vbq;
    memset(q, 0, sizeof(*q));
    q->type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    q->io_modes = VB2_READ | VB2_MMAP | VB2_USERPTR;
    q->gfp_flags = GFP_KERNEL | __GFP_ZERO;
    q->drv_priv = ctx;
    q->buf_struct_size = sizeof(struct hwsvideo_buffer);
    q->ops = &hwspcie_video_multi_qops;
    q->mem_ops = &vb2_vmalloc_memops;
    q->timestamp_flags = V4L2_BUF_FLAG_TIMESTAMP_MONOTONIC;
    q->lock = &videodev->ioctl_lock;
    q->dev = &pdx->pdev->dev;
    ret = vb2_queue_init(q);
    if (ret) {
        HWS_V4L2_FH_DEL(&ctx->fh,file);
        v4l2_fh_exit(&ctx->fh);
        kfree(ctx);
        file->private_data = NULL;
        return ret;
    }
    spin_lock_irqsave(&pdx->videoslock[videodev->index], flags);
    videodev->fileindex++;
    spin_unlock_irqrestore(&pdx->videoslock[videodev->index], flags);
    spin_lock_irqsave(&videodev->consumers_lock, flags);
    list_add_tail(&ctx->node, &videodev->consumers);
    spin_unlock_irqrestore(&videodev->consumers_lock, flags);
    return 0;
}


static int hws_queue_setup_multi(struct vb2_queue *q,
               unsigned int *num_buffers, unsigned int *num_planes,
               unsigned int sizes[], struct device *alloc_devs[])
{
    struct hws_vfh_ctx *ctx = q->drv_priv;
    struct hws_video *videodev = ctx->video;
    struct hws_pcie_dev *pdx = videodev->dev;
    unsigned long flags;
    size_t size;
    bool valid;
    spin_lock_irqsave(&pdx->videoslock[videodev->index], flags);
    valid = hws_frame_bytes(videodev->current_out_width,
                            videodev->curren_out_height, &size);
    spin_unlock_irqrestore(&pdx->videoslock[videodev->index], flags);
    if (!valid)
        return -EINVAL;
    if (*num_planes) {
        if (*num_planes != 1 || sizes[0] < size)
            return -EINVAL;
        return 0;
    }
    *num_planes = 1;
    sizes[0] = size;
    pr_info_ratelimited("HwsClassic ch%d: queue buffers=%u bytes=%zu\n",
                        videodev->index, *num_buffers, size);
    return 0;
}

static int hws_buffer_prepare_multi(struct vb2_buffer *vb)
{
    struct vb2_v4l2_buffer *vbuf = to_vb2_v4l2_buffer(vb);
    struct hwsvideo_buffer *buf = container_of(vbuf, struct hwsvideo_buffer, vb);
    struct hws_vfh_ctx *ctx = vb->vb2_queue->drv_priv;
    struct hws_video *videodev = ctx->video;
    struct hws_pcie_dev *pdx = videodev->dev;
    unsigned long flags;
    size_t size;
    bool valid;
    spin_lock_irqsave(&pdx->videoslock[videodev->index], flags);
    valid = hws_frame_bytes(videodev->current_out_width,
                            videodev->curren_out_height, &size);
    spin_unlock_irqrestore(&pdx->videoslock[videodev->index], flags);
    if (!valid)
        return -EINVAL;
    if (vb2_plane_size(vb, 0) < size)
        return -EINVAL;
    vb2_set_plane_payload(vb, 0, size);
    buf->mem = vb2_plane_vaddr(vb, 0);
    return buf->mem ? 0 : -EFAULT;
}

static void hws_buffer_queue_multi(struct vb2_buffer *vb)
{
    struct vb2_v4l2_buffer *vbuf = to_vb2_v4l2_buffer(vb);
    struct hwsvideo_buffer *buf = container_of(vbuf, struct hwsvideo_buffer, vb);
    struct hws_vfh_ctx *ctx = vb->vb2_queue->drv_priv;
    unsigned long flags;
    spin_lock_irqsave(&ctx->qlock, flags);
    list_add_tail(&buf->queue, &ctx->buf_queue);
    spin_unlock_irqrestore(&ctx->qlock, flags);
}

#include "sd_frames.h"

static void sd_return_buffers(struct hws_vfh_ctx *ctx, enum vb2_buffer_state state)
{
	struct hwsvideo_buffer *buf;
	unsigned long flags;
	LIST_HEAD(pending);

	spin_lock_irqsave(&ctx->qlock, flags);
	list_splice_init(&ctx->buf_queue, &pending);
	spin_unlock_irqrestore(&ctx->qlock, flags);
	while (!list_empty(&pending)) {
		buf = list_first_entry(&pending, struct hwsvideo_buffer, queue);
		list_del_init(&buf->queue);
		vb2_buffer_done(&buf->vb.vb2_buf, state);
	}
}

static int sd_streamon(struct vb2_queue *q, unsigned int count)
{
	struct hws_vfh_ctx *ctx = q->drv_priv;
	struct hws_video *v = ctx->video;
	struct hws_pcie_dev *dev = v->dev;
	unsigned long flags;

	int ret = classic_prepare_stream(ctx);

	if (ret)
		return ret;
	mutex_lock(&v->delivery);
	if (!READ_ONCE(dev->m_bStartRun)) {
		sd_return_buffers(ctx, VB2_BUF_STATE_QUEUED);
		mutex_unlock(&v->delivery);
		classic_detach(ctx);
		return -ENODEV;
	}
	ctx->streaming = true;
	if (atomic_inc_return(&v->engine_users) == 1) {
		v->seqnr = 0;
		sd_update_signal(v);
		spin_lock_irqsave(&dev->videoslock[v->index], flags);
		v->epoch++;
		v->upper_valid = false;
		v->head = v->tail = v->ready = 0;
		v->running = true;
		spin_unlock_irqrestore(&dev->videoslock[v->index], flags);
		sd_enable(dev, 2, v->index, true);
	}
	mutex_unlock(&v->delivery);
	classic_arm(ctx);
	return 0;
}

static void sd_streamoff(struct vb2_queue *q)
{
	struct hws_vfh_ctx *ctx = q->drv_priv;
	struct hws_video *v = ctx->video;
	struct hws_pcie_dev *dev = v->dev;
	unsigned long flags;

	classic_detach(ctx);
	mutex_lock(&v->delivery);
	if (ctx->streaming && atomic_dec_and_test(&v->engine_users)) {
		spin_lock_irqsave(&dev->videoslock[v->index], flags);
		v->running = false;
		v->epoch++;
		spin_unlock_irqrestore(&dev->videoslock[v->index], flags);
		sd_enable(dev, 2, v->index, false);
	}
	ctx->streaming = false;
	sd_return_buffers(ctx, VB2_BUF_STATE_ERROR);
	mutex_unlock(&v->delivery);
}

static const struct vb2_ops hwspcie_video_multi_qops = {
	.queue_setup = hws_queue_setup_multi,
	.buf_prepare = hws_buffer_prepare_multi,
	.buf_queue = hws_buffer_queue_multi,
	.start_streaming = sd_streamon,
	.stop_streaming = sd_streamoff,
	HWS_VB2_WAIT_OPS
};

/* All user-facing operations select the queue of the open file. */
#define hwspcie_video_qops hwspcie_video_multi_qops

static int sd_querycap(struct file *file, void *fh, struct v4l2_capability *cap)
{
	struct hws_video *v = video_drvdata(file);

	strscpy(cap->driver, KBUILD_MODNAME, sizeof(cap->driver));
	snprintf(cap->card, sizeof(cap->card), "HwsSD Video %u",
		 v->index + 1 + v->dev->port * v->dev->m_nCurreMaxVideoChl);
	snprintf(cap->bus_info, sizeof(cap->bus_info), "PCI:%s", pci_name(v->dev->pdev));
	cap->device_caps = V4L2_CAP_VIDEO_CAPTURE | V4L2_CAP_STREAMING;
	cap->capabilities = cap->device_caps | V4L2_CAP_DEVICE_CAPS;
	classic_log_caps(file, cap);
	return 0;
}

static int sd_enum_input(struct file *file, void *fh, struct v4l2_input *input)
{
	if (input->index)
		return -EINVAL;
	input->type = V4L2_INPUT_TYPE_CAMERA;
	strscpy(input->name, "SD Video", sizeof(input->name));
	return 0;
}

static int sd_g_input(struct file *file, void *fh, unsigned int *input)
{
	*input = 0;
	return 0;
}

static int sd_s_input(struct file *file, void *fh, unsigned int input)
{
	return input ? -EINVAL : 0;
}

static int sd_enum_fmt(struct file *file, void *fh, struct v4l2_fmtdesc *fmt)
{
	if (fmt->index)
		return -EINVAL;
	fmt->pixelformat = V4L2_PIX_FMT_YUYV;
	strscpy(fmt->description, "YUYV 4:2:2", sizeof(fmt->description));
	return 0;
}

static int sd_sizes(struct file *file, void *fh, struct v4l2_frmsizeenum *f)
{
	if (f->pixel_format != V4L2_PIX_FMT_YUYV || f->index >= ARRAY_SIZE(sd_modes))
		return -EINVAL;
	f->type = V4L2_FRMSIZE_TYPE_DISCRETE;
	f->discrete.width = sd_modes[f->index].width;
	f->discrete.height = sd_modes[f->index].height;
	return 0;
}

static int sd_intervals(struct file *file, void *fh, struct v4l2_frmivalenum *f)
{
	const struct sd_mode *m = sd_find_mode(f->width, f->height);

	if (f->pixel_format != V4L2_PIX_FMT_YUYV || !m ||
	    f->index >= ARRAY_SIZE(m->fps) || !m->fps[f->index])
		return -EINVAL;
	f->type = V4L2_FRMIVAL_TYPE_DISCRETE;
	f->discrete.numerator = 1;
	f->discrete.denominator = m->fps[f->index];
	return 0;
}

static int sd_try_fmt(struct file *file, void *fh, struct v4l2_format *fmt)
{
	struct v4l2_pix_format *p = &fmt->fmt.pix;
	const struct sd_mode *m = sd_find_mode(p->width, p->height);

	if (!m)
		m = &sd_modes[0];
	memset(p, 0, sizeof(*p));
	p->width = m->width;
	p->height = m->height;
	p->field = V4L2_FIELD_NONE;
	p->pixelformat = V4L2_PIX_FMT_YUYV;
	p->bytesperline = p->width * 2;
	p->sizeimage = p->height * p->bytesperline;
	p->colorspace = V4L2_COLORSPACE_SMPTE170M;
	return 0;
}

static int sd_g_fmt(struct file *file, void *fh, struct v4l2_format *fmt)
{
	struct hws_video *v = video_drvdata(file);

	fmt->fmt.pix.width = v->current_out_width;
	fmt->fmt.pix.height = v->curren_out_height;
	return sd_try_fmt(file, fh, fmt);
}

static int classic_native_s_fmt(struct file *file, void *fh, struct v4l2_format *fmt)
{
	struct hws_video *v = video_drvdata(file);
	struct v4l2_pix_format *p = &fmt->fmt.pix;

	sd_try_fmt(file, fh, fmt);
	if (v->current_out_width == p->width && v->curren_out_height == p->height)
		return 0;
	if (hws_channel_buffers_busy(v))
		return -EBUSY;
	mutex_lock(&v->delivery);
	v->current_out_width = p->width;
	v->curren_out_height = p->height;
	v->current_out_framerate = sd_find_mode(p->width, p->height)->fps[0];
	mutex_unlock(&v->delivery);
	return 0;
}

#include "../../classic_queue.h"

static const struct v4l2_file_operations hws_fops = {
	.owner = THIS_MODULE,
	.open = classic_open,
	.release = hws_release,
	.poll = hws_poll,
	.unlocked_ioctl = video_ioctl2,
	.mmap = hws_mmap,
};

static const struct v4l2_ioctl_ops hws_ioctl_fops = {
	.vidioc_querycap = sd_querycap,
	.vidioc_enum_input = sd_enum_input,
	.vidioc_g_input = sd_g_input,
	.vidioc_s_input = sd_s_input,
	.vidioc_enum_fmt_vid_cap = sd_enum_fmt,
	.vidioc_enum_framesizes = sd_sizes,
	.vidioc_enum_frameintervals = sd_intervals,
	.vidioc_try_fmt_vid_cap = sd_try_fmt,
	.vidioc_g_fmt_vid_cap = sd_g_fmt,
	.vidioc_s_fmt_vid_cap = classic_s_fmt,
	.vidioc_g_parm = classic_g_parm,
	.vidioc_s_parm = classic_s_parm,
	.vidioc_reqbufs = classic_reqbufs,
	.vidioc_prepare_buf = classic_prepare_buf,
	.vidioc_create_bufs = classic_create_bufs,
	.vidioc_querybuf = classic_querybuf,
	.vidioc_expbuf = classic_expbuf,
	.vidioc_qbuf = classic_qbuf,
	.vidioc_dqbuf = classic_dqbuf,
	.vidioc_streamon = classic_streamon,
	.vidioc_streamoff = classic_streamoff,
};

static void classic_init_channels(struct hws_pcie_dev *dev)
{
	int i;

	spin_lock_init(&dev->reg_lock);
	spin_lock_init(&dev->audio[0].lock);
	tasklet_init(&dev->dpc_audio_tasklet[0], sd_audio_done, (unsigned long)dev);
	for (i = 0; i < MAX_VID_CHANNELS; ++i) {
		struct hws_video *v = &dev->video[i];

		v->dev = dev;
		v->index = i;
		mutex_init(&v->delivery);
		spin_lock_init(&dev->videoslock[i]);
		sd_layout(&v->input, (480U << 16) | 720U, false, dev->packing);
		tasklet_init(&dev->dpc_video_tasklet[i], sd_video_done, (unsigned long)v);
	}
}

static void hws_adapters_init(struct hws_pcie_dev *dev)
{
	int i;

	for (i = 0; i < dev->m_nCurreMaxVideoChl; ++i) {
		struct hws_video *v = &dev->video[i];

		v->current_out_width = 720;
		v->curren_out_height = 480;
		v->current_out_framerate = 60;
	}
}

#define CLASSIC_PORT_ID(dev) ((dev)->port)
#define HWS_VIDEO_NAME "HwsSD Video"
#include "../../classic_lifecycle.h"

const struct classic_backend classic_sd = {
	.name = "HwsSDVideo",
	.start = classic_start,
	.stop = classic_stop,
};
