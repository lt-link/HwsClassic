/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CLASSIC_FORMAT_H
#define CLASSIC_FORMAT_H

static const u32 classic_formats[] = {
	V4L2_PIX_FMT_YUYV, V4L2_PIX_FMT_NV12, V4L2_PIX_FMT_RGB24,
	V4L2_PIX_FMT_BGR24, V4L2_PIX_FMT_XBGR32,
};

static bool classic_format_supported(u32 fmt)
{
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(classic_formats); i++)
		if (classic_formats[i] == fmt)
			return true;
	return false;
}

static int classic_enum_fmt(struct file *file, void *fh, struct v4l2_fmtdesc *f)
{
	if (f->index >= ARRAY_SIZE(classic_formats))
		return -EINVAL;
	f->pixelformat = classic_formats[f->index];
	return 0;
}

#ifdef CLASSIC_SD_RATES
#define CLASSIC_MODE(i) sd_modes[i]
#define CLASSIC_COUNT ARRAY_SIZE(sd_modes)
#else
#define CLASSIC_MODE(i) support_videofmt[i].frame_size
#define CLASSIC_COUNT ARRAY_SIZE(support_videofmt)
#endif

static int classic_mode_index(u32 w, u32 h)
{
	unsigned int i;

	for (i = 0; i < CLASSIC_COUNT; i++)
		if (w && h && CLASSIC_MODE(i).width == w && CLASSIC_MODE(i).height == h)
			return i;
	return -EINVAL;
}

static int classic_sizes(struct file *file, void *fh, struct v4l2_frmsizeenum *f)
{
	u32 i, n = 0;

	if (!classic_format_supported(f->pixel_format))
		return -EINVAL;
	for (i = 0; i < CLASSIC_COUNT; i++) {
		if (!CLASSIC_MODE(i).width || !CLASSIC_MODE(i).height || n++ != f->index)
			continue;
		f->type = V4L2_FRMSIZE_TYPE_DISCRETE;
		f->discrete.width = CLASSIC_MODE(i).width;
		f->discrete.height = CLASSIC_MODE(i).height;
		return 0;
	}
	return -EINVAL;
}

static int classic_intervals(struct file *file, void *fh, struct v4l2_frmivalenum *f)
{
	int mode = classic_mode_index(f->width, f->height);
	u32 i, n = 0;
#ifdef CLASSIC_SD_RATES
#define CLASSIC_RATES sd_modes[mode].fps
#else
#define CLASSIC_RATES framegrabber_support_refreshrate
#endif
	if (mode < 0 || !classic_format_supported(f->pixel_format))
		return -EINVAL;
	for (i = 0; i < ARRAY_SIZE(CLASSIC_RATES); i++) {
		if (!CLASSIC_RATES[i] || n++ != f->index)
			continue;
		f->type = V4L2_FRMIVAL_TYPE_DISCRETE;
		f->discrete.numerator = 1;
		f->discrete.denominator = CLASSIC_RATES[i];
		return 0;
	}
#undef CLASSIC_RATES
	return -EINVAL;
}

static int classic_layout(struct v4l2_pix_format *p, u32 fmt, u32 w, u32 h)
{
	u32 pitch = classic_stride(fmt, w);
#ifdef HWS_FRAME_CAPACITY
	size_t raw;

	if (!hws_frame_bytes(w, h, &raw))
		return -EINVAL;
#endif
	if (!pitch || !w || !h || ((w | h) & 1) || w > 4096 || h > 4096)
		return -EINVAL;
	memset(p, 0, sizeof(*p));
	p->width = w;
	p->height = h;
	p->pixelformat = fmt;
	p->field = V4L2_FIELD_NONE;
	p->bytesperline = pitch;
	p->sizeimage = pitch * (fmt == V4L2_PIX_FMT_NV12 ? h + h / 2 : h);
	if (fmt == V4L2_PIX_FMT_YUYV || fmt == V4L2_PIX_FMT_NV12) {
#ifdef CLASSIC_SD_RATES
		p->colorspace = V4L2_COLORSPACE_SMPTE170M;
#else
		p->colorspace = V4L2_COLORSPACE_REC709;
#endif
	} else {
		p->colorspace = V4L2_COLORSPACE_SRGB;
		p->quantization = V4L2_QUANTIZATION_FULL_RANGE;
	}
	return 0;
}

static int classic_get_fmt(struct file *file, void *fh, struct v4l2_format *f)
{
	struct hws_video *v = video_drvdata(file);

	return classic_layout(&f->fmt.pix, v->pixfmt, v->current_out_width, v->curren_out_height);
}

static int classic_try_fmt(struct file *file, void *fh, struct v4l2_format *f)
{
	struct v4l2_pix_format *p = &f->fmt.pix;
	struct hws_video *v = video_drvdata(file);
	int mode = classic_mode_index(p->width, p->height);
	u32 fmt = p->pixelformat;

	if (mode < 0)
		mode = classic_mode_index(v->current_out_width, v->curren_out_height);
	if (mode < 0)
		mode = 0;
	if (!classic_format_supported(fmt))
		fmt = V4L2_PIX_FMT_YUYV;
	return classic_layout(p, fmt, CLASSIC_MODE(mode).width, CLASSIC_MODE(mode).height);
}
#undef CLASSIC_MODE
#undef CLASSIC_COUNT

/* ioctl_lock serializes allocation and format changes across file handles. */
static int classic_native_s_fmt(struct file *file, void *fh, struct v4l2_format *f)
{
	struct hws_video *v = video_drvdata(file);
	struct v4l2_pix_format *p = &f->fmt.pix;
	struct hws_vfh_ctx *ctx;
	unsigned long flags;
	int mode, ret = classic_try_fmt(file, fh, f);

	if (ret)
		return ret;
	if (v->pixfmt == p->pixelformat && v->current_out_width == p->width &&
	    v->curren_out_height == p->height)
		return 0;
	mode = classic_mode_index(p->width, p->height);
	if (mode < 0)
		return -EINVAL;
	spin_lock_irqsave(&v->consumers_lock, flags);
	list_for_each_entry(ctx, &v->consumers, node) {
		if (vb2_is_busy(&ctx->vbq)) {
			ret = -EBUSY;
			break;
		}
	}
	spin_unlock_irqrestore(&v->consumers_lock, flags);
	if (ret)
		return ret;
#ifdef CLASSIC_SD_RATES
	mutex_lock(&v->delivery);
	v->current_out_framerate = sd_modes[mode].fps[0];
#else
	spin_lock_irqsave(&v->dev->videoslock[v->index], flags);
	v->current_out_size_index = mode;
#endif
	v->pixfmt = p->pixelformat;
	v->current_out_width = p->width;
	v->curren_out_height = p->height;
#ifdef CLASSIC_SD_RATES
	mutex_unlock(&v->delivery);
#else
	spin_unlock_irqrestore(&v->dev->videoslock[v->index], flags);
#endif
	return 0;
}

static unsigned int classic_output_bytes(struct hws_video *v)
{
	struct v4l2_pix_format p;

	if (classic_layout(&p, v->pixfmt, v->current_out_width, v->curren_out_height))
		return 0;
	return p.sizeimage;
}

static int hws_queue_setup_multi(struct vb2_queue *q, unsigned int *count,
				 unsigned int *planes, unsigned int sizes[], struct device *devs[])
{
	struct hws_vfh_ctx *ctx = q->drv_priv;
	unsigned int size = classic_output_bytes(ctx->video);

	if (!size || (*planes && (*planes != 1 || sizes[0] < size)))
		return -EINVAL;
	if (!*planes) {
		*planes = 1;
		sizes[0] = size;
	}
	return 0;
}

static int hws_buffer_prepare_multi(struct vb2_buffer *vb)
{
	struct hws_vfh_ctx *ctx = vb->vb2_queue->drv_priv;
	struct hwsvideo_buffer *buf = container_of(to_vb2_v4l2_buffer(vb),
						    struct hwsvideo_buffer, vb);
	unsigned int size = classic_output_bytes(ctx->video);

	if (!size || vb2_plane_size(vb, 0) < size)
		return -EINVAL;
	buf->mem = vb2_plane_vaddr(vb, 0);
	if (!buf->mem)
		return -EFAULT;
	vb2_set_plane_payload(vb, 0, size);
	return 0;
}
#endif
