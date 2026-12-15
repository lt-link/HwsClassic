/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CLASSIC_RATE_H
#define CLASSIC_RATE_H
#include <linux/vmalloc.h>
#include <linux/math64.h>

#include <linux/sched.h>

static void classic_log_caps(struct file *file, struct v4l2_capability *cap)
{
	struct hws_video *v = video_drvdata(file);

	pr_info_ratelimited("HwsClassic video%d %s[%d] QUERYCAP card=%s caps=%#x\n",
			    v->vdev.num, current->comm, current->tgid, cap->card, cap->device_caps);
}

static void hws_collect_frame_buffers(struct hws_video *videodev,
                                      struct list_head *frame_buffers)
{
    struct hws_vfh_ctx *ctx;
    unsigned long flags;

    if (VideoLive) {
        /* Private conversion target. Only the timer worker dequeues VB2 buffers. */
        list_add_tail(&videodev->cache.stage.queue, frame_buffers);
        return;
    }
    spin_lock_irqsave(&videodev->consumers_lock, flags);
    list_for_each_entry(ctx, &videodev->consumers, node) {
        struct hwsvideo_buffer *buf;
        unsigned long qflags;

        if (!ctx->streaming)
            continue;
        spin_lock_irqsave(&ctx->qlock, qflags);
        if (!list_empty(&ctx->buf_queue)) {
            /* Reserve one buffer per consumer; requeues wait for the next frame. */
            buf = list_first_entry(&ctx->buf_queue, struct hwsvideo_buffer, queue);
            list_move_tail(&buf->queue, frame_buffers);
        }
        spin_unlock_irqrestore(&ctx->qlock, qflags);
    }
    spin_unlock_irqrestore(&videodev->consumers_lock, flags);
}

/* Use the mode list already advertised by this backend. */
static u32 classic_choose_fps(struct hws_video *v, u32 num, u32 den)
{
	u64 best_error = U64_MAX;
	u32 best = 0, i, fps, count;
#ifdef CLASSIC_SD_RATES
	const struct sd_mode *mode = sd_find_mode(v->current_out_width,
						  v->curren_out_height);
	if (!mode)
		return 0;
#endif
	if (!num || !den) {
		num = 1;
		den = v->current_out_framerate;
	}
#ifdef CLASSIC_SD_RATES
	count = ARRAY_SIZE(mode->fps);
#else
	count = ARRAY_SIZE(framegrabber_support_refreshrate);
#endif
	for (i = 0; i < count; i++) {
		u64 scaled, error;

#ifdef CLASSIC_SD_RATES
		fps = mode->fps[i];
#else
		fps = framegrabber_support_refreshrate[i];
#endif
		if (!fps)
			continue;
		scaled = (u64)num * fps;
		error = scaled > den ? scaled - den : den - scaled;
		if (error < best_error) {
			best = fps;
			best_error = error;
		}
	}
	return best;
}

static int classic_g_parm(struct file *file, void *fh, struct v4l2_streamparm *p)
{
	struct hws_vfh_ctx *ctx = container_of((struct v4l2_fh *)file->private_data,
					      struct hws_vfh_ctx, fh);
	u32 fps;

	if (p->type != V4L2_BUF_TYPE_VIDEO_CAPTURE)
		return -EINVAL;
	fps = classic_choose_fps(ctx->video, 1, ctx->cadence.fps);
	if (!fps)
		return -EINVAL;
	memset(&p->parm.capture, 0, sizeof(p->parm.capture));
	p->parm.capture.capability = V4L2_CAP_TIMEPERFRAME;
	p->parm.capture.timeperframe.numerator = 1;
	p->parm.capture.timeperframe.denominator = fps;
	return 0;
}

static int classic_s_parm(struct file *file, void *fh, struct v4l2_streamparm *p)
{
	struct hws_vfh_ctx *ctx = container_of((struct v4l2_fh *)file->private_data,
					      struct hws_vfh_ctx, fh);
	struct v4l2_fract t = p->parm.capture.timeperframe;
	u32 fps;

	if (p->type != V4L2_BUF_TYPE_VIDEO_CAPTURE)
		return -EINVAL;
	fps = classic_choose_fps(ctx->video, t.numerator, t.denominator);
	if (!fps)
		return -EINVAL;
	if (VideoLive && ctx->cadence.attached && fps != ctx->cadence.fps)
		return -EBUSY;
	ctx->cadence.fps = fps;
	return classic_g_parm(file, fh, p);
}

/* DMA work runs in process context. No timer or client can observe a
 * partially converted frame. Neither mutex is taken under a device spinlock. */
static void video_data_process(struct work_struct *work);
static void classic_source_work(struct work_struct *work)
{
	struct hws_video *v = container_of(work, struct hws_video, videowork);
	struct classic_cache *c = &v->cache;

	if (!VideoLive) {
		video_data_process(work);
		return;
	}
	mutex_lock(&c->writer);
	if (c->users && !READ_ONCE(c->dead)) {
		c->updated = false;
		video_data_process(work);
		if (c->updated) {
			mutex_lock(&c->reader);
			swap(c->latest, c->stage.mem);
			mutex_unlock(&c->reader);
		}
	}
	mutex_unlock(&c->writer);
}

/* Only a real application buffer may be passed to VB2. */
static inline size_t classic_capacity(struct hws_video *v, struct hwsvideo_buffer *b)
{
	return VideoLive ? v->cache.bytes : vb2_plane_size(&b->vb.vb2_buf, 0);
}

static inline void classic_payload(struct hwsvideo_buffer *b, size_t bytes)
{
	if (!VideoLive)
		vb2_set_plane_payload(&b->vb.vb2_buf, 0, bytes);
}

static inline void classic_complete(struct hws_video *v, struct hwsvideo_buffer *b,
				    enum vb2_buffer_state state)
{
	if (VideoLive)
		v->cache.updated = state == VB2_BUF_STATE_DONE;
	else
		vb2_buffer_done(&b->vb.vb2_buf, state);
}

static void classic_deliver(struct work_struct *work)
{
	struct classic_clock *cl = container_of(work, struct classic_clock, work);
	struct hws_vfh_ctx *ctx = container_of(cl, struct hws_vfh_ctx, cadence);
	struct classic_cache *c = &ctx->video->cache;
	struct hwsvideo_buffer *buf;
	unsigned long flags;
	u64 stamp;

	if (READ_ONCE(c->dead))
		return;
	spin_lock_irqsave(&ctx->qlock, flags);
	if (list_empty(&ctx->buf_queue)) {
		spin_unlock_irqrestore(&ctx->qlock, flags);
		return;
	}
	buf = list_first_entry(&ctx->buf_queue, struct hwsvideo_buffer, queue);
	list_del_init(&buf->queue);
	spin_unlock_irqrestore(&ctx->qlock, flags);

	if (!buf->mem || vb2_plane_size(&buf->vb.vb2_buf, 0) < c->bytes) {
		vb2_set_plane_payload(&buf->vb.vb2_buf, 0, 0);
		vb2_buffer_done(&buf->vb.vb2_buf, VB2_BUF_STATE_ERROR);
		return;
	}
	mutex_lock(&c->reader);
	stamp = ktime_get_ns();
	memcpy(buf->mem, c->latest, c->bytes);
	mutex_unlock(&c->reader);
	buf->vb.vb2_buf.timestamp = stamp;
	buf->vb.sequence = cl->sequence++;
	buf->vb.field = V4L2_FIELD_NONE;
	vb2_set_plane_payload(&buf->vb.vb2_buf, 0, c->bytes);
	vb2_buffer_done(&buf->vb.vb2_buf, READ_ONCE(c->dead) ?
			VB2_BUF_STATE_ERROR : VB2_BUF_STATE_DONE);
}

static enum hrtimer_restart classic_tick(struct hrtimer *timer)
{
	struct classic_clock *cl = container_of(timer, struct classic_clock, timer);
	struct hws_vfh_ctx *ctx = container_of(cl, struct hws_vfh_ctx, cadence);

	if (READ_ONCE(ctx->video->cache.dead))
		return HRTIMER_NORESTART;
	schedule_work(&cl->work);
	hrtimer_forward_now(timer, cl->period);
	return HRTIMER_RESTART;
}

/* Called before taking the hardware or SD delivery lock. */
static int classic_attach(struct hws_vfh_ctx *ctx)
{
	struct hws_video *v = ctx->video;
	struct classic_cache *c = &v->cache;
	struct classic_clock *cl = &ctx->cadence;
	u32 w = v->current_out_width, h = v->curren_out_height;
	size_t bytes;
	int ret = 0;

	if (!VideoLive)
		return 0;
	cl->fps = classic_choose_fps(v, 1, cl->fps);
	if (!cl->fps || !w || !h || w > 4096 || h > 4096 || (w & 1))
		return -EINVAL;
	bytes = (size_t)w * h * 2;
	mutex_lock(&c->writer);
	if (READ_ONCE(c->dead)) {
		ret = -ENODEV;
		goto out;
	}
	if (!c->users) {
		c->latest = vmalloc(bytes);
		c->stage.mem = vzalloc(bytes);
		if (!c->latest || !c->stage.mem) {
			vfree(c->latest);
			vfree(c->stage.mem);
			c->latest = c->stage.mem = NULL;
			ret = -ENOMEM;
			goto out;
		}
		c->bytes = bytes;
		classic_novideo(c->latest, w, h);
	} else if (bytes != c->bytes) {
		ret = -EBUSY;
		goto out;
	}
	c->users++;
	cl->sequence = 0;
	cl->period = ns_to_ktime(DIV_ROUND_CLOSEST(NSEC_PER_SEC, cl->fps));
	INIT_WORK(&cl->work, classic_deliver);
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 13, 0)
	hrtimer_setup(&cl->timer, classic_tick, CLOCK_MONOTONIC, HRTIMER_MODE_REL);
#else
	hrtimer_init(&cl->timer, CLOCK_MONOTONIC, HRTIMER_MODE_REL);
	cl->timer.function = classic_tick;
#endif
	cl->attached = true;
out:
	mutex_unlock(&c->writer);
	return ret;
}

static void classic_arm(struct hws_vfh_ctx *ctx)
{
	if (VideoLive && ctx->cadence.attached)
		hrtimer_start(&ctx->cadence.timer, ctx->cadence.period, HRTIMER_MODE_REL);
}

static void classic_detach(struct hws_vfh_ctx *ctx)
{
	struct classic_cache *c = &ctx->video->cache;

	if (!VideoLive || !ctx->cadence.attached)
		return;
	hrtimer_cancel(&ctx->cadence.timer);
	cancel_work_sync(&ctx->cadence.work);
	ctx->cadence.attached = false;
	mutex_lock(&c->writer);
	if (!--c->users) {
		vfree(c->latest);
		vfree(c->stage.mem);
		c->latest = c->stage.mem = NULL;
		c->bytes = 0;
	}
	mutex_unlock(&c->writer);
}

static int classic_prepare_stream(struct hws_vfh_ctx *ctx)
{
	int ret = READ_ONCE(ctx->video->dev->removing) ? -ENODEV : classic_attach(ctx);
	struct hwsvideo_buffer *buf, *tmp;
	unsigned long flags;
	LIST_HEAD(queued);

	if (!ret)
		return 0;
	spin_lock_irqsave(&ctx->qlock, flags);
	list_splice_init(&ctx->buf_queue, &queued);
	spin_unlock_irqrestore(&ctx->qlock, flags);
	list_for_each_entry_safe(buf, tmp, &queued, queue) {
		list_del_init(&buf->queue);
		vb2_buffer_done(&buf->vb.vb2_buf, VB2_BUF_STATE_QUEUED);
	}
	return ret;
}
#endif
