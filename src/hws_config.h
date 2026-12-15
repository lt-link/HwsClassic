/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef HWS_CLASSIC_CONFIG_H
#define HWS_CLASSIC_CONFIG_H

/* 0: deliver on source completion. 1: per-open fixed output cadence. */
#define VideoLive 0
#if VideoLive != 0 && VideoLive != 1
#error "VideoLive must be 0 or 1"
#endif

#endif
