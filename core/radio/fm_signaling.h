// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 jonmead
#ifndef RADIO_FM_SIGNALING_H
#define RADIO_FM_SIGNALING_H

#include <stdint.h>
#include <stdbool.h>

// One primary FM receiver. The radio task feeds continuous 8 kHz mono PCM, including while muted.
void fm_sig_reset(bool running, uint16_t ctcss_x10);
void fm_sig_feed(const int16_t *pcm, unsigned count);
bool fm_sig_mute(bool open, bool monitor, uint32_t now_ms);
// Single-word publication for the UI. High half is a sequence number, low half the last valid unit ID.
uint32_t fm_sig_event(void);
typedef struct {
	uint32_t blocks, syncs, valid, tails, gaps;
	bool active, muted;
} fm_sig_stats_t;
const fm_sig_stats_t *fm_sig_stats(void);
void fm_sig_gap(void);
#endif
