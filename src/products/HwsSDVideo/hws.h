/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef HWS_SD_VIDEO_H
#define HWS_SD_VIDEO_H

#include <linux/completion.h>
#include <linux/delay.h>
#include <linux/dma-mapping.h>
#include <linux/interrupt.h>
#include <linux/kthread.h>
#include <linux/math64.h>
#include <linux/module.h>
#include <linux/pci.h>
#include <linux/slab.h>
#include <linux/uio_driver.h>
#include <linux/vmalloc.h>
#include <media/v4l2-device.h>
#include <media/v4l2-ctrls.h>
#include <media/v4l2-ioctl.h>
#include <media/videobuf2-v4l2.h>
#include <media/videobuf2-vmalloc.h>
#include <sound/core.h>
#include <sound/pcm.h>
#include <sound/pcm_params.h>
#include "../../classic.h"
#include "../../hws_compat.h"

/* HwsSDVideo DefineBase.h. Both variants have four DMA address windows. */
#define MAX_VID_CHANNELS 4
#define CLASSIC_VIDEO_TASKLETS 4
#define CLASSIC_AUDIO_TASKLETS 1
#define CLASSIC_AUDIO_CHANNELS(dev) ((dev)->audio_channels)
#define CVBS_IN_BASE 0x4000
#define PCIE_BARADDROFSIZE 4
#define SD_DMA_BYTES 0x500000
#define SD_AUDIO_OFFSET (SD_DMA_BYTES - 2 * 20 * 1024)
#define SD_AUDIO_PACKET 4096
#define SD_WINDOW 0x20000000U
#define SD_FRAME_BYTES (1024 * 768 * 2)
#define SD_SLOTS 4
#define BrightnessDefault 128
#define ContrastDefault 128
#define SaturationDefault 128
#define HueDefault 128

struct hws_pcie_dev;

struct hwsvideo_buffer {
	struct vb2_v4l2_buffer vb;
	struct list_head queue;
	void *mem;
};

#include "../../classic_rate_types.h"
struct hws_vfh_ctx {
	struct v4l2_fh fh;
	struct classic_clock cadence;
	bool first_frame_pending;
	struct vb2_queue vbq;
	struct list_head buf_queue;
	spinlock_t qlock;
	bool streaming;
	struct hws_video *video;
	struct list_head node;
};

struct sd_layout {
	unsigned int width, lines, upper, total;
	bool interlaced;
};

struct hws_video {
	struct hws_pcie_dev *dev;
	struct classic_cache cache;
	struct v4l2_device v4l2_dev;
	struct v4l2_ctrl_handler controls;
	u32 csc;
	bool controls_initialized;
	struct video_device vdev;
	struct vb2_queue vq;
	struct list_head queue, consumers;
	struct mutex video_lock, queue_lock, ioctl_lock, delivery;
	spinlock_t consumers_lock, slock;
	atomic_t engine_users;
	v4l2_std_id std;
	int index, fileindex;
	u32 seqnr, pixfmt;
	int m_Curr_Brightness, m_Curr_Contrast, m_Curr_Saturation, m_Curr_Hue;
	int current_out_width, curren_out_height, current_out_framerate;
	struct work_struct videowork;

	/* delivery serializes format/source changes, frame delivery and streamoff.
	 * videoslock protects the IRQ event and ring cursors. */
	struct sd_layout input;
	u8 *raw[SD_SLOTS], *decoded;
	unsigned int head, tail, ready, epoch, event_epoch;
	u32 event;
	u16 upper_id;
	bool pending, upper_valid, signal, running;
	u64 event_ns, captured_ns[SD_SLOTS];
};

struct hws_audio {
	struct snd_card *card;
	void *resampled_buf;
	struct snd_pcm_substream *stream;
	spinlock_t lock;
	unsigned int position, period_used;
	bool running;
	u8 half;
};

struct hws_pcie_dev {
	bool removing;
	bool mmio_dead;
	struct pci_dev *pdev;
	struct uio_info info;
	u32 *map_bar0_addr;
	struct task_struct *mMain_tsk;
	struct workqueue_struct *wq, *auwq;
	int irq_line, irq_vectors_allocated, msi_enabled;
	u32 dwDeviceID, dwVendorID, m_Device_Version, m_Device_SubVersion;
	int m_nMaxChl, m_nCurreMaxVideoChl;
	unsigned int audio_channels, port, packing;
	bool m_bStartRun;
	spinlock_t reg_lock, videoslock[MAX_VID_CHANNELS];
	struct hws_video video[MAX_VID_CHANNELS];
	struct hws_audio audio[1];
	struct tasklet_struct dpc_video_tasklet[MAX_VID_CHANNELS];
	struct tasklet_struct dpc_audio_tasklet[1];
	void *dma[MAX_VID_CHANNELS];
	dma_addr_t bus[MAX_VID_CHANNELS];
};

#endif
