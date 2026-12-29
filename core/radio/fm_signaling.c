// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 jonmead
// FM receive signaling. No sample buffer or floating point. See radio-features.md 3.5.
#include "config.h"
#if CONFIG_FM_SIGNALING
#include "fm_signaling.h"
#include <string.h>

#ifndef FM_DOS_HOLDOFF_MS
#define FM_DOS_HOLDOFF_MS 90u
#endif
#define SYNC_XOR 0x048dbf6658ULL  // differences of successive bits in 07 09 2A 44 6F
#define MASK40 0xffffffffffULL
#define LANES 5u

typedef struct {
	uint64_t history;
	uint8_t data[14];
	uint8_t used, bit;
	bool invert;
} lane_t;

typedef struct {
	int32_t i, q;
} vector_t;

static struct {
	lane_t lane[LANES];
	int16_t prev, older;
	int32_t scores[5], sum;
	uint8_t pos, phase;
	uint16_t hold, suppress, pl_hold;
	uint16_t tone;
	uint32_t angle, step, opened, last_block, last_pcm_ms;
	int32_t low, x, y;
	uint32_t energy;
	vector_t last, reference;
	uint8_t count, pending;
	bool open;
} rx;
static fm_sig_stats_t stats;
static volatile uint32_t event;

uint32_t fm_sig_event(void) { return event; }
const fm_sig_stats_t *fm_sig_stats(void) { return &stats; }

void fm_sig_reset(bool running, uint16_t ctcss_x10)
{
	memset(&rx, 0, sizeof rx);
	stats.active = running;
	stats.muted = false;
	rx.tone = ctcss_x10;
	// One winding per tone cycle, sampled after summing groups of eight samples.
	rx.step = (uint32_t)(((uint64_t)ctcss_x10 << 32) / 10000u);
}

void fm_sig_gap(void)
{
	stats.gaps++;
	// Discard partial frames and phase history. Don't restart the opening delay mid-speech.
	bool open = rx.open;
	uint32_t opened = rx.opened;
	fm_sig_reset(stats.active, rx.tone);
	rx.open = open;
	rx.opened = opened;
}

static unsigned weight(uint64_t v)
{
	unsigned n = 0;
	for (; v; v &= v - 1)
		n++;
	return n;
}

static bool valid(const uint8_t *p)
{
	uint16_t crc = 0;
	for (int i = 0; i < 4; i++) {
		crc ^= p[i];
		for (int b = 0; b < 8; b++)
			crc = (crc >> 1) ^ ((crc & 1) ? 0x8408u : 0);
	}
	return (unsigned)(crc ^ 0xffffu) == ((unsigned)p[5] << 8 | p[4]);
}

static bool correct(uint8_t *p)
{
	// Each bad information bit flips parity at offsets 0, 2, 5 and 6. Carry history across bytes.
	uint64_t errors = 0;
	uint8_t reg = 0;
	for (int i = 0; i < 56; i++) {
		reg = (reg << 1) | ((p[i / 8] >> (i % 8)) & 1);
		unsigned check = reg ^ (reg >> 2) ^ (reg >> 5) ^ (reg >> 6) ^ (p[7 + i / 8] >> (i % 8));
		errors |= (uint64_t)(check & 1) << i;
	}
	if (valid(p))
		return weight(errors) <= 10;
	for (int i = 0; i < 48; i++) {
		uint64_t mask = 0x65ULL << i;
		if (weight(errors & mask) >= 3) {
			p[i / 8] ^= 1u << (i % 8);
			errors ^= mask;
		}
	}
	return weight(errors) <= 6 && valid(p);
}

static void symbol(lane_t *l, bool space)
{
	if (l->used == 0) {
		l->history = (l->history << 1 | space) & MASK40;
		uint64_t diff = l->history ^ SYNC_XOR;
		// Try either convention for the two frequencies. Reject random speech before muting.
		unsigned errors = weight(diff);
		if (errors > 3 && errors < 37)
			return;
		l->invert = errors >= 37;
		if (!rx.hold)
			stats.syncs++;
		rx.hold = 1200;	// 150 ms after sync, covering the 93 ms payload and trailer
		l->bit = 1;	// low bit of the sync word
		l->used = 1;
		memset(l->data, 0, sizeof l->data);
		return;
	}
	unsigned n = l->used - 1u;
	unsigned k = (n % 16) * 7 + n / 16;
	l->bit ^= space ^ l->invert;
	l->data[k / 8] |= l->bit << (k % 8);
	if (++l->used != 113)
		return;
	l->used = 0;
	l->history = 0;
	if (!rx.suppress && correct(l->data) && l->data[0] <= 1) {
		uint16_t id = (uint16_t)l->data[2] << 8 | l->data[3];
		stats.valid++;
		event = (stats.valid << 16) | id;
		rx.suppress = 160;	// adjacent clock phases report the same packet
	}
}

static int32_t dot(vector_t a, vector_t b)
{
	return a.i * b.i + a.q * b.q;
}

static void pl(int sample)
{
	// Coherent projection on the channel's programmed receive PL in 32 ms blocks.
	static const int8_t sine[32] = {
		0, 25, 49, 71, 90, 106, 117, 125, 127, 125, 117, 106, 90, 71, 49, 25,
		0, -25, -49, -71, -90, -106, -117, -125, -127, -125, -117, -106, -90, -71, -49, -25
	};
	rx.low += sample;
	if (++rx.count % 8)
		return;
	int v = rx.low / 128;
	rx.low = 0;
	unsigned a = rx.angle >> 27;
	rx.angle += rx.step;
	rx.x += v * sine[a];
	rx.y += v * sine[(a + 8) % 32];
	rx.energy += (uint32_t)(v * v);
	if (rx.count != 0)
		return;
	vector_t z = { rx.x / 1024, rx.y / 1024 };
	rx.x = rx.y = 0;
	int32_t power = dot(z, z);
	bool strong = power > 16 && (unsigned)power * 32u > rx.energy;
	rx.energy = 0;
	if (!strong) {
		rx.last = (vector_t){0};
		if (rx.pending)
			rx.pending--;
		return;
	}
	// Require two coherent blocks before and after a phase step. A block straddling
	// the step can be weak. A disappearing tone alone must never mute speech.
	int32_t prior = dot(rx.last, rx.last);
	bool steady = dot(z, rx.last) * 5 > (power + prior) * 2;
	if (rx.pending && steady && dot(z, rx.reference) * 10 < -(power + dot(rx.reference, rx.reference))) {
		stats.tails++;
		rx.pl_hold = 2160;	// 270 ms, bounded even if carrier sense sticks
		rx.pending = 0;
	} else if (rx.pending) {
		rx.pending--;
	}
	if (steady && !rx.pl_hold) {
		rx.reference = z;
		rx.pending = 3;
	}
	rx.last = z;
}

void fm_sig_feed(const int16_t *pcm, unsigned count)
{
	if (!stats.active)
		return;
	stats.blocks++;
	while (count--) {
		if (rx.hold)
			rx.hold--;
		if (rx.suppress)
			rx.suppress--;
		if (rx.pl_hold)
			rx.pl_hold--;
		int sample = *pcm++;
		if (rx.tone)
			pl(sample);
		// For a sinusoid x[n] + x[n-2] = 2*cos(w)*x[n-1]. Compare against the
		// midpoint of the two coefficients over five samples, scaling to avoid overflow.
		int x = sample / 16;
		int score = rx.prev * (4 * (x + rx.older) - 3 * rx.prev);
		rx.older = rx.prev;
		rx.prev = x;
		rx.sum += score - rx.scores[rx.pos];
		rx.scores[rx.pos] = score;
		rx.pos = (rx.pos + 1) % 5;
		// 8 kHz / 1200 baud is 20/3 samples. Five candidate symbol clocks.
		if ((rx.phase % 4) < 3)
			symbol(&rx.lane[rx.phase / 4], rx.sum < 0);
		rx.phase = (rx.phase + 3) % 20;
	}
}

bool fm_sig_mute(bool open, bool monitor, uint32_t now_ms)
{
	// A stalled sample clock must not leave the speaker muted indefinitely.
	if (rx.last_block != stats.blocks) {
		rx.last_block = stats.blocks;
		rx.last_pcm_ms = now_ms;
	} else if ((rx.hold || rx.pl_hold) && now_ms - rx.last_pcm_ms >= 150u) {
		fm_sig_gap();
	}
	if (open && !rx.open)
		rx.opened = now_ms;
	rx.open = open;
	stats.muted = stats.active && open && !monitor &&
		(now_ms - rx.opened < FM_DOS_HOLDOFF_MS || rx.hold || rx.pl_hold);
	return stats.muted;
}
#endif
