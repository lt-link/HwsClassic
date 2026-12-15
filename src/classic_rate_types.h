/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CLASSIC_RATE_TYPES_H
#define CLASSIC_RATE_TYPES_H
#include "hws_config.h"
#include <linux/hrtimer.h>
#include <linux/workqueue.h>
#include <linux/mutex.h>

struct classic_clock {
	u32 fps;
	u32 sequence;
	struct hrtimer timer;
	struct work_struct work;
	ktime_t period;
	bool attached;
};

/* One writer and one published frame per physical channel. */
struct classic_cache {
	struct mutex writer;
	struct mutex reader;
	unsigned int users;
	size_t bytes;
	size_t raw_bytes;
	struct list_head pending;
	void *converted;
	void *latest;
	struct hwsvideo_buffer stage;
	bool updated;
	bool dead;
};
#endif
