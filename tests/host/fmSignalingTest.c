// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 jonmead
// Synthetic 8 kHz receive waveforms. Never touches a device.
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdint.h>
#include "radio/fm_signaling.h"

#define TAU 6.283185307179586
static uint32_t rng = 1;

static int noise(void)
{
	rng = rng * 1664525u + 1013904223u;
	return (int)(rng >> 16) - 32768;
}

// Independently assemble the published 01801234 information and parity bytes,
// column first. Emit a continuous phase tone, including fractional bit boundaries.
static void packet(int offset, int flip, bool swapped, bool broken, bool gap)
{
	static const uint8_t sync[] = { 7, 9, 42, 68, 111 };
	static const uint8_t code[] = { 1, 128, 18, 52, 46, 62, 0, 101, 128, 168, 98, 221, 136, 8 };
	uint8_t bits[192] = {0};
	for (unsigned n = 0; n < 40; n++)
		bits[24 + n] = (sync[n / 8] >> (7 - n % 8)) & 1;
	for (unsigned n = 0; n < 112; n++) {
		unsigned pos = 64 + n / 7 + 16 * (n % 7);
		bits[pos] = ((code[n / 8] >> (n % 8)) & 1) ^ ((int)n == flip);
		if (broken && n < 32)
			bits[pos] ^= 1;
	}
	double phase = offset * 0.45;
	for (int i = -offset; i < 1280; i++) {
		int b = i < 0 ? 0 : i * 3 / 20;
		bool change = b && bits[b] != bits[b - 1];
		int16_t sample = (int16_t)(10000 * sin(phase) + noise() / 64);
		phase += TAU * ((change ^ swapped) ? 1800 : 1200) / 8000;
		if (gap && i == 680)
			fm_sig_gap();
		fm_sig_feed(&sample, 1);
		if (i == 640) {
			assert(fm_sig_mute(true, false, 110));
			assert(!fm_sig_mute(true, true, 110));
		}
	}
}

static void pl_test(unsigned tone, double shift, bool fade, bool tail)
{
	fm_sig_reset(true, tone);
	unsigned before = fm_sig_stats()->tails;
	fm_sig_mute(true, false, 0);
	int16_t buf[32];
	for (unsigned n = 0; n < 3200; n++) {
		double phase = TAU * tone * n / 80000.0 + (n >= 1653 ? shift : 0);
		int level = fade && n > 1450 && n < 1920 ? 0 : 4000;
		buf[n % 32] = (int16_t)(level * sin(phase) + 2900 * sin(TAU * 790 * n / 8000) + noise() / 32);
		if (n % 32 == 31)
			fm_sig_feed(buf, 32);
		if (n == 2559)
			assert(fm_sig_mute(true, false, 320) == tail);
	}
	assert(fm_sig_stats()->tails == before + tail);
}

int main(void)
{
	fm_sig_reset(false, 0);
	assert(!fm_sig_mute(true, false, 100));
	for (int i = 0; i < 20; i++) {
		fm_sig_reset(true, 0);
		assert(fm_sig_mute(true, false, 0));
		assert(!fm_sig_mute(true, false, 90));
		unsigned before = fm_sig_stats()->valid;
		packet(i, i % 2 ? 24 : -1, (i & 2) != 0, false, false);
		assert(fm_sig_stats()->valid == before + 1);
		assert((fm_sig_event() & 0xffff) == 0x1234);
		int16_t silence[1024] = {0};
		fm_sig_feed(silence, 1024);
		assert(!fm_sig_mute(true, false, 300));
	}
	unsigned before = fm_sig_stats()->valid;
	fm_sig_reset(true, 0);
	fm_sig_mute(true, false, 0);
	packet(3, -1, false, true, false);
	fm_sig_reset(true, 0);
	fm_sig_mute(true, false, 0);
	packet(1, -1, false, false, true);
	assert(fm_sig_stats()->valid == before);
	fm_sig_reset(true, 0);
	fm_sig_mute(true, false, 0);
	packet(0, -1, false, false, false);
	assert(fm_sig_mute(true, false, 160));
	assert(!fm_sig_mute(true, false, 320));
	fm_sig_reset(true, 0);
	assert(fm_sig_mute(true, false, UINT32_MAX - 40));
	assert(!fm_sig_mute(true, false, 50));
	for (int i = 0; i < 3; i++) {
		unsigned hz10 = (unsigned[]){670, 1000, 2503}[i];
		pl_test(hz10, 0, false, false);
		pl_test(hz10, 0, true, false);
		pl_test(hz10, TAU / 3, false, true);
		pl_test(hz10, -TAU / 3, false, true);
		pl_test(hz10, TAU / 2, false, true);
	}
	fm_sig_reset(true, 1000);
	unsigned syncs = fm_sig_stats()->syncs, tails = fm_sig_stats()->tails;
	for (int i = 0; i < 80000; i++) {
		int16_t x = (int16_t)noise();
		fm_sig_feed(&x, 1);
	}
	assert(syncs == fm_sig_stats()->syncs && tails == fm_sig_stats()->tails);
	puts("FM signaling OK");
	return 0;
}
