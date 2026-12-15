/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CLASSIC_QUEUE_H
#define CLASSIC_QUEUE_H
#include <media/v4l2-event.h>
#include <linux/sched.h>

/* The V4L2 core and each VB2 queue use the same mutex. A blocking DQBUF
 * releases it through VB2, so another opener can run at a different rate.
 * Never replace video_device.queue while another thread is waiting. */
static int classic_open(struct file *file)
{
	struct hws_video *v = video_drvdata(file);
	int ret;

	mutex_lock(&v->ioctl_lock);
	ret = READ_ONCE(v->dev->removing) ? -ENODEV : hws_open(file);
	mutex_unlock(&v->ioctl_lock);
	pr_info_ratelimited("HwsClassic video%d %s[%d] OPEN ret=%d\n",
			    v->vdev.num, current->comm, current->tgid, ret);
	return ret;
}

static int classic_s_fmt(struct file *file, void *fh, struct v4l2_format *fmt)
{
	struct hws_video *v = video_drvdata(file);
	u32 w = fmt->fmt.pix.width, h = fmt->fmt.pix.height;
	int ret = classic_native_s_fmt(file, fh, fmt);

	pr_info_ratelimited("HwsClassic video%d %s[%d] S_FMT %ux%u -> %ux%u ret=%d\n",
			    v->vdev.num, current->comm, current->tgid, w, h,
			    fmt->fmt.pix.width, fmt->fmt.pix.height, ret);
	return ret;
}

static int classic_reqbufs(struct file *f, void *fh, struct v4l2_requestbuffers *b)
{
	struct hws_vfh_ctx *ctx = hws_ctx_from_file(f);
	int ret = vb2_reqbufs(&ctx->vbq, b);

	pr_info_ratelimited("HwsClassic video%d %s[%d] REQBUFS memory=%u count=%u ret=%d\n",
			    ctx->video->vdev.num, current->comm, current->tgid, b->memory, b->count, ret);
	return ret;
}

static int classic_create_bufs(struct file *f, void *fh, struct v4l2_create_buffers *b)
{
	struct hws_vfh_ctx *ctx = hws_ctx_from_file(f);
	struct hws_video *v = ctx->video;
	struct v4l2_pix_format *pix = &b->format.fmt.pix;
	int ret;

	if (b->format.type != V4L2_BUF_TYPE_VIDEO_CAPTURE)
		return -EINVAL;
	ret = v->vdev.ioctl_ops->vidioc_try_fmt_vid_cap(f, fh, &b->format);
	if (ret)
		return ret;
	if (pix->width != v->current_out_width || pix->height != v->curren_out_height ||
	    pix->pixelformat != v->pixfmt)
		return -EINVAL;
	return vb2_create_bufs(&ctx->vbq, b);
}

static int classic_prepare_buf(struct file *f, void *fh, struct v4l2_buffer *b)
{
	return vb2_prepare_buf(&hws_ctx_from_file(f)->vbq, NULL, b);
}

static int classic_querybuf(struct file *f, void *fh, struct v4l2_buffer *b)
{
	return vb2_querybuf(&hws_ctx_from_file(f)->vbq, b);
}

/* Export this opener's MMAP buffer, never the registration queue. */
static int classic_expbuf(struct file *f, void *fh, struct v4l2_exportbuffer *b)
{
	struct hws_vfh_ctx *ctx = hws_ctx_from_file(f);
	int ret = vb2_expbuf(&ctx->vbq, b);

	if (ret || !b->index)
		pr_info_ratelimited("HwsClassic video%d %s[%d] EXPBUF index=%u ret=%d\n",
				    ctx->video->vdev.num, current->comm, current->tgid, b->index, ret);
	return ret;
}

static int classic_qbuf(struct file *f, void *fh, struct v4l2_buffer *b)
{
	return vb2_qbuf(&hws_ctx_from_file(f)->vbq, NULL, b);
}

static int classic_dqbuf(struct file *f, void *fh, struct v4l2_buffer *b)
{
	struct hws_vfh_ctx *ctx = hws_ctx_from_file(f);
	int ret = vb2_dqbuf(&ctx->vbq, b, f->f_flags & O_NONBLOCK);

	if (!ret && ctx->first_frame_pending && !(b->flags & V4L2_BUF_FLAG_ERROR)) {
		ctx->first_frame_pending = false;
		pr_info_ratelimited("HwsClassic video%d %s[%d] first DQBUF bytes=%u seq=%u\n",
				    ctx->video->vdev.num, current->comm, current->tgid,
				    b->bytesused, b->sequence);
	}
	return ret;
}

static int classic_streamon(struct file *f, void *fh, enum v4l2_buf_type type)
{
	struct hws_vfh_ctx *ctx = hws_ctx_from_file(f);
	int ret = vb2_streamon(&ctx->vbq, type);

	if (!ret)
		ctx->first_frame_pending = true;
	pr_info_ratelimited("HwsClassic video%d %s[%d] STREAMON users=%d ret=%d\n",
			    ctx->video->vdev.num, current->comm, current->tgid,
			    atomic_read(&ctx->video->engine_users), ret);
	return ret;
}

static int classic_streamoff(struct file *f, void *fh, enum v4l2_buf_type type)
{
	return vb2_streamoff(&hws_ctx_from_file(f)->vbq, type);
}

static hws_poll_t hws_poll(struct file *file, struct poll_table_struct *wait)
{
	struct hws_vfh_ctx *ctx = hws_ctx_from_file(file);
	hws_poll_t ret;

	mutex_lock(&ctx->video->ioctl_lock);
	ret = READ_ONCE(ctx->video->cache.dead) ? HWS_POLLERR :
		vb2_poll(&ctx->vbq, file, wait);
	mutex_unlock(&ctx->video->ioctl_lock);
	return ret;
}

static int hws_mmap(struct file *file, struct vm_area_struct *vma)
{
	struct hws_vfh_ctx *ctx = hws_ctx_from_file(file);
	int ret;

	mutex_lock(&ctx->video->ioctl_lock);
	ret = READ_ONCE(ctx->video->cache.dead) ? -ENODEV : vb2_mmap(&ctx->vbq, vma);
	mutex_unlock(&ctx->video->ioctl_lock);
	return ret;
}

static int hws_release(struct file *file)
{
    struct hws_vfh_ctx *ctx;
    struct hws_video *video;
    struct hws_pcie_dev *pdx;
    unsigned long flags;

    if (!file->private_data)
        return 0;
    ctx = hws_ctx_from_file(file);
    video = ctx->video;
    pdx = video->dev;
    mutex_lock(&video->ioctl_lock);
    spin_lock_irqsave(&pdx->videoslock[video->index], flags);
    spin_lock(&video->consumers_lock);
    list_del_init(&ctx->node);
    spin_unlock(&video->consumers_lock);
    if (video->fileindex > 0)
        video->fileindex--;
    spin_unlock_irqrestore(&pdx->videoslock[video->index], flags);

    /* No worker can acquire this consumer now; stop callback drains its queue. */
    vb2_queue_release(&ctx->vbq);
    classic_detach(ctx); /* Also covers partial stream startup. */
    HWS_V4L2_FH_DEL(&ctx->fh, file);
    v4l2_fh_exit(&ctx->fh);
    file->private_data = NULL;
    kfree(ctx);
    mutex_unlock(&video->ioctl_lock);
    return 0;
}
#endif
