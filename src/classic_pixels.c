// SPDX-License-Identifier: GPL-2.0-only
#include <linux/kernel.h>
#include <linux/string.h>
#include <linux/videodev2.h>
#include "classic.h"

u32 classic_stride(u32 fmt, u32 w)
{
	switch (fmt) {
	case V4L2_PIX_FMT_NV12:
		return w;
	case V4L2_PIX_FMT_YUYV:
		return w * 2;
	case V4L2_PIX_FMT_RGB24:
	case V4L2_PIX_FMT_BGR24:
		return ALIGN(w * 3, 4);
	case V4L2_PIX_FMT_XBGR32:
		return w * 4;
	default:
		return 0;
	}
}

/* Same limited-range YUY2 matrix as the Windows software scaler. */
static inline void classic_rgb(u8 *out, int y, int r, int g, int b, bool rgb)
{
	int luma = 298 * max(0, y - 16) + 128;

	out[rgb ? 0 : 2] = clamp((luma + r) >> 8, 0, 255);
	out[1] = clamp((luma + g) >> 8, 0, 255);
	out[rgb ? 2 : 0] = clamp((luma + b) >> 8, 0, 255);
}

/* Separate buffers, top down. The input is always packed Y0 U Y1 V. */
void classic_convert(u8 *dst, const u8 *src, u32 w, u32 h, u32 fmt)
{
	u32 x, y, pitch = classic_stride(fmt, w);
	bool rgb = fmt == V4L2_PIX_FMT_RGB24;
	u32 step = fmt == V4L2_PIX_FMT_XBGR32 ? 4 : 3;

	if (fmt == V4L2_PIX_FMT_NV12) {
		u8 *uv = dst + pitch * h;

		for (y = 0; y < h; y++) {
			for (x = 0; x < w; x += 2, src += 4) {
				dst[x] = src[0];
				dst[x + 1] = src[2];
				/* Use the first chroma row of each pair. */
				if (!(y & 1)) {
					*uv++ = src[1];
					*uv++ = src[3];
				}
			}
			dst += pitch;
		}
		return;
	}
	if (WARN_ON_ONCE(!pitch || fmt == V4L2_PIX_FMT_YUYV))
		return;
	for (y = 0; y < h; y++, dst += pitch) {
		u8 *p = dst;

		for (x = 0; x < w; x += 2, src += 4, p += 2 * step) {
			int u = src[1] - 128, v = src[3] - 128;
			int r = 409 * v, g = -100 * u - 208 * v, b = 516 * u;

			classic_rgb(p, src[0], r, g, b, rgb);
			classic_rgb(p + step, src[2], r, g, b, rgb);
			if (step == 4)
				p[3] = p[7] = 0xff;
		}
		memset(p, 0, pitch - w * step);
	}
}
