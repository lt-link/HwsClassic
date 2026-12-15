/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef HWS_SD_FRAMES_H
#define HWS_SD_FRAMES_H

/* SD status bit 0 selects the half, bits 1..16 identify its frame.
 * Never publish a lower half after a busy IRQ, source change or full ring. */
static void sd_video_done(unsigned long data)
{
	struct hws_video *v = (struct hws_video *)data;
	struct hws_pcie_dev *dev = v->dev;
	spinlock_t *lock = &dev->videoslock[v->index];
	struct sd_layout layout;
	unsigned long flags;
	unsigned int epoch, slot, offset, size, stride, mark;
	bool upper, deliver = false;
	u16 id;
	u32 sentinel = 0x55aaaa55, old;
	u8 *src;

	spin_lock_irqsave(lock, flags);
	epoch = v->event_epoch;
	if (!v->running || !v->signal || epoch != v->epoch || v->ready == SD_SLOTS)
		goto drop;
	upper = v->event & 1;
	id = (v->event >> 1) & 0xffff;
	if (!upper && (!v->upper_valid || v->upper_id != id))
		goto drop;
	layout = v->input;
	slot = v->head;
	spin_unlock_irqrestore(lock, flags);

	offset = upper ? 0 : layout.upper;
	size = upper ? layout.upper : layout.total - layout.upper;
	stride = dev->packing == 1 ? layout.width * 3 / 2 : layout.width * 2;
	/* Windows places the stale-data marker one line past the remainder. */
	mark = size % stride + stride;
	if (mark + sizeof(old) > size || offset + size > SD_FRAME_BYTES)
		goto invalid;
	src = (u8 *)dev->dma[v->index] + offset;
	dma_rmb();
	memcpy(&old, src + mark, sizeof(old));
	if (old == sentinel)
		goto invalid;
	memcpy(v->raw[slot] + offset, src, size);
	memcpy(src + mark, &sentinel, sizeof(sentinel));
	dma_wmb();

	spin_lock_irqsave(lock, flags);
	if (epoch != v->epoch || !v->running)
		goto drop;
	v->upper_valid = upper;
	v->upper_id = id;
	if (!upper) {
		v->captured_ns[slot] = v->event_ns;
		v->head = (slot + 1) % SD_SLOTS;
		v->ready++;
		deliver = true;
	}
	goto done;
invalid:
	spin_lock_irqsave(lock, flags);
drop:
	v->upper_valid = false;
done:
	v->pending = false;
	spin_unlock_irqrestore(lock, flags);
	if (deliver)
		queue_work(dev->wq, &v->videowork);
}

static irqreturn_t irqhandler(int irq, void *data)
{
	struct hws_pcie_dev *dev = data;
	u32 status = sd_read(dev, 0);
	u32 events;
	int i;

	if (status == U32_MAX || !(status & BIT(2)))
		return IRQ_NONE;
	events = sd_read(dev, 1);
	if (events == U32_MAX || !(events & 0xf0f))
		return IRQ_NONE;
	for (i = 0; i < dev->m_nCurreMaxVideoChl; ++i) {
		struct hws_video *v = &dev->video[i];

		if (!(events & BIT(i)))
			continue;
		spin_lock(&dev->videoslock[i]);
		if (v->pending) {
			v->epoch++;
			v->upper_valid = false;
		} else if (v->running && v->signal) {
			v->event = sd_read(dev, 32 + i);
			v->event_ns = ktime_get_ns();
			v->event_epoch = v->epoch;
			v->pending = true;
			tasklet_schedule(&dev->dpc_video_tasklet[i]);
		}
		spin_unlock(&dev->videoslock[i]);
	}
	if (dev->audio_channels && (events & BIT(8))) {
		struct hws_audio *a = &dev->audio[0];

		spin_lock(&a->lock);
		if (a->running) {
			a->half = sd_read(dev, 40) & 1;
			tasklet_schedule(&dev->dpc_audio_tasklet[0]);
		}
		spin_unlock(&a->lock);
	}
	sd_write(dev, 1, events & 0xf0f);
	return IRQ_HANDLED;
}

/* Windows FillYUU2 and FillNV12ToYUY2 use groups of eight Y samples
 * surrounding four chroma samples. Neither wire packing is V4L2 NV12. */
static void sd_decode(struct hws_video *v, const u8 *src)
{
	const struct sd_layout *in = &v->input;
	unsigned int w = in->width, y, x, packing = v->dev->packing;
	unsigned int pitch = w * 3 / 2;

	for (y = 0; y < in->lines; ++y) {
		u8 *dst = v->decoded + y * (in->interlaced ? 4 : 2) * w;
		const u8 *luma, *u, *cr;

		if (!packing) {
			memcpy(dst, src + y * w * 2, w * 2);
		} else {
			if (packing == 1) {
				unsigned int other = y + 1 < in->lines ? y + 1 : y - 1;

				luma = src + y * pitch;
				u = y & 1 ? src + other * pitch : luma;
				cr = y & 1 ? luma : src + other * pitch;
			} else {
				/* Four lines occupy 5*w bytes: U+Y, Y, V+Y, Y. */
				u = src + (y / 4) * w * 5;
				cr = u + pitch + w;
				luma = (y & 2 ? cr : u) + (y & 1 ? pitch : 0);
			}
			for (x = 0; x < w; x += 2) {
				unsigned int base = x / 8 * 12;
				unsigned int c = base + 4 + (x % 8) / 2;
				unsigned int k = packing == 2 && (y & 1) ? x :
					base + x % 8 + (x & 4);

				dst[2*x] = luma[k];
				dst[2*x + 1] = u[c];
				dst[2*x + 2] = luma[k + 1];
				dst[2*x + 3] = cr[c];
			}
		}
		if (in->interlaced)
			memcpy(dst + w * 2, dst, w * 2);
	}
}

static void sd_black(u8 *dst, unsigned int pixels)
{
	unsigned int i;

	for (i = 0; i < pixels; ++i) {
		dst[2*i] = 16;
		dst[2*i + 1] = 128;
	}
}

static void sd_scale(struct hws_video *v, u8 *dst)
{
	unsigned int sw = v->input.width, sh = v->input.lines << v->input.interlaced;
	unsigned int w = v->current_out_width, h = v->curren_out_height;
	unsigned int x, y;

	if (!v->signal) {
		classic_novideo(dst, w, h);
		return;
	}
	if (w == sw && h == sh) {
		memcpy(dst, v->decoded, w * h * 2);
		return;
	}
	if (w == 720 && sw == 720 && sh == 480 && h == 576) {
		sd_black(dst, 48 * w);
		memcpy(dst + 48 * w * 2, v->decoded, 480 * w * 2);
		sd_black(dst + 528 * w * 2, 48 * w);
		return;
	}
	for (y = 0; y < h; ++y) {
		const u8 *row = v->decoded + (y * sh / h) * sw * 2;

		for (x = 0; x < w; x += 2) {
			unsigned int a = x * sw / w, b = (x + 1) * sw / w;

			dst[0] = row[2*a];
			dst[1] = row[2*(a & ~1U) + 1];
			dst[2] = row[2*b];
			dst[3] = row[2*(a & ~1U) + 3];
			dst += 4;
		}
	}
}

static void video_data_process(struct work_struct *work)
{
	struct hws_video *v = container_of(work, struct hws_video, videowork);
	spinlock_t *lock = &v->dev->videoslock[v->index];
	unsigned long flags;
	unsigned int bytes, slot, count;
	struct hwsvideo_buffer *buf;
	u64 now;
	LIST_HEAD(buffers);

	mutex_lock(&v->delivery);
	bytes = v->current_out_width * v->curren_out_height * 2;
	for (count = 0; count < SD_SLOTS && v->running; ++count) {
		spin_lock_irqsave(lock, flags);
		if (v->signal && !v->ready) {
			spin_unlock_irqrestore(lock, flags);
			break;
		}
		slot = v->tail;
		now = v->signal ? v->captured_ns[slot] : ktime_get_ns();
		spin_unlock_irqrestore(lock, flags);
		hws_collect_frame_buffers(v, &buffers);
		if (!list_empty(&buffers)) {
			if (v->signal)
				sd_decode(v, v->raw[slot]);
			v->seqnr++;
		}
		while (!list_empty(&buffers)) {
			buf = list_first_entry(&buffers, struct hwsvideo_buffer, queue);
			list_del_init(&buf->queue);
			if (!buf->mem || classic_capacity(v, buf) < bytes) {
				classic_payload(buf, 0);
				classic_complete(v, buf, VB2_BUF_STATE_ERROR);
				continue;
			}
			sd_scale(v, buf->mem);
			buf->vb.vb2_buf.timestamp = now;
			buf->vb.sequence = v->seqnr - 1;
			buf->vb.field = V4L2_FIELD_NONE;
			classic_payload(buf, bytes);
			classic_complete(v, buf, VB2_BUF_STATE_DONE);
		}
		/* This worker may drain more than one captured slot. */
		if (!VideoLive)
			classic_publish(v);
		if (!v->signal)
			break;
		spin_lock_irqsave(lock, flags);
		v->tail = (slot + 1) % SD_SLOTS;
		v->ready--;
		spin_unlock_irqrestore(lock, flags);
	}
	mutex_unlock(&v->delivery);
}

#endif
