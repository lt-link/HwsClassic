/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CLASSIC_LINEIN_STATE_H
#define CLASSIC_LINEIN_STATE_H

/* Hardware input 4 is not a video channel or an embedded-audio array index. */
struct classic_linein {
	struct snd_card *card;
	struct snd_pcm_substream *stream;
	struct tasklet_struct tasklet;
	spinlock_t lock;
	struct mutex drain;
	snd_pcm_uframes_t position, period_used;
	bool removing, pending;
	u8 half;
};
#endif
