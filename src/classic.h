/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef HWS_CLASSIC_H
#define HWS_CLASSIC_H

#include <linux/pci.h>

#define HWS_CLASSIC_VERSION "1.4.0"

u32 classic_stride(u32 fmt, u32 w);
void classic_convert(u8 *dst, const u8 *src, u32 w, u32 h, u32 fmt);
void classic_novideo(u8 *dst, u32 w, u32 h);

struct classic_card;

struct classic_backend {
	const char *name;
	int (*start)(struct classic_card *card);
	void (*stop)(struct classic_card *card);
};

/* Only the owning backend knows the layout of its private device. */
struct classic_card {
	struct pci_dev *pdev;
	const struct classic_backend *backend;
	void __iomem *bar0;
	void *priv;
};

extern const struct classic_backend classic_video;
extern const struct classic_backend classic_uhd;
extern const struct classic_backend classic_ahd;
extern const struct classic_backend classic_ahd8;
extern const struct classic_backend classic_sd;

#endif
