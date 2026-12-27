/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "vb/parts.h"

#include <string.h>

// The Rumble Pack, a homebrew accessory on the link port: a haptic driver chip (TI's DRV2605L) and a motor. It takes bytes
// from the program: 00 stops, 01 to 7B play one of the chip's effects, 7C the last again, 80 to 84 a chain of
// effects, 90 to 93 set how fast the motor turns, and B0 or B1 with a chain's number and up to 8 bytes, ended by FF, write its
// effects or how often each is played.

enum {
	PLAY_AGAIN = 0x7C, CHAIN = 0x80, SPEED = 0x90, WRITE_EFFECTS = 0xB0, WRITE_TIMES = 0xB1, END = 0xFF,
	EFFECTS = 0x7B,
	IDLE = 0, NUMBER_NEXT = 1, BYTES = 2, // what's being written: with 4 for times instead of effects
	WRITES_TIMES = 4,
};

// The chip's effects by its data sheet's names, a run of numbers to a line: how strong the first is and the rest are, in
// percent, and roughly how long they feel, in display frames of 20 ms
static const struct { uint8_t to, frames, percent[7]; } effects[] = {
	{ 3, 2, { 100, 60, 30 } }, { 6, 2, { 100, 60, 30 } }, { 9, 2, { 100, 60, 30 } },   // strong and sharp clicks, soft bumps
	{ 11, 8, { 100, 60 } }, { 12, 12, { 100 } }, { 13, 6, { 60 } },                    // double, triple click, soft fuzz
	{ 14, 25, { 100 } }, { 15, 38, { 100 } }, { 16, 50, { 100 } },                     // strong buzz, alerts of 750 and 1000 ms
	{ 20, 2, { 100, 80, 60, 30 } }, { 23, 2, { 100, 80, 60 } }, { 26, 1, { 100, 80, 60 } }, // clicks, ticks
	{ 30, 6, { 100, 80, 60, 30 } }, { 33, 6, { 100, 80, 60 } }, { 36, 6, { 100, 80, 60 } }, // short doubles
	{ 40, 10, { 100, 80, 60, 30 } }, { 43, 10, { 100, 80, 60 } }, { 46, 10, { 100, 80, 60 } }, // long doubles
	{ 51, 10, { 100, 80, 60, 40, 20 } }, { 53, 10, { 100, 60 } }, { 55, 10, { 100, 60 } }, { 57, 10, { 100, 60 } }, // buzzes, pulses
	{ 63, 4, { 100, 80, 60, 40, 20, 10 } }, { 69, 10, { 100, 80, 60, 40, 20, 10 } },   // clicks and hums that lead on
	{ 93, 15, { 100, 100, 100, 100, 100, 100, 100 } }, { 117, 15, { 50, 50, 50, 50, 50, 50, 50 } }, // ramps, from or to those
	{ 118, 250, { 100 } }, { 123, 25, { 50, 40, 30, 20, 10 } },                        // one until it's stopped, smooth hums
};

static void play(struct VbRumble* r, uint8_t effect) {
	unsigned from = 1, n = 0;
	while (effect > effects[n].to) {
		from = effects[n++].to + 1;
	}
	unsigned const i = effect - from;
	r->percent = effects[n].percent[i < 7 ? i : 6];
	r->left = effects[n].frames;
}

// The next of a chain that isn't empty, or its end
static void chainNext(struct VbRumble* r) {
	while (r->chain && r->at < VB_CHAIN) {
		uint8_t const effect = r->effects[r->chain - 1][r->at], times = r->times[r->chain - 1][r->at];
		if (!effect) {
			break;
		}
		if (r->played < times) {
			r->played++;
			play(r, effect);
			return;
		}
		r->at++;
		r->played = 0;
	}
	r->chain = r->left = 0;
}

static void start(struct VbRumble* r, uint8_t what) {
	r->chain = r->left = r->at = r->played = 0;
	r->last = what;
	if (what >= CHAIN) {
		r->chain = (uint8_t) (what - CHAIN + 1);
		chainNext(r);
	} else if (what) {
		play(r, what);
	}
}

void rumbleByte(struct VbRumble* r, uint8_t v) {
	unsigned const times = r->writing & WRITES_TIMES;
	if ((r->writing & 3) == NUMBER_NEXT) {
		r->writing = v < VB_CHAINS ? (uint8_t) (BYTES | times) : IDLE;
		r->written = 0;
		if (r->writing) {
			r->number = v;
			memset(times ? r->times[v] : r->effects[v], times ? 1 : 0, VB_CHAIN);
		}
	} else if ((r->writing & 3) == BYTES) {
		if (v == END) {
			r->writing = IDLE;
		} else if (r->written < VB_CHAIN && v <= (times ? 4 : EFFECTS)) {
			(times ? r->times : r->effects)[r->number][r->written++] = v;
		}
	} else if (v == WRITE_EFFECTS || v == WRITE_TIMES) {
		r->writing = (uint8_t) (NUMBER_NEXT | (v == WRITE_TIMES ? WRITES_TIMES : 0));
	} else if (v == PLAY_AGAIN) {
		start(r, r->last);
	} else if (v <= EFFECTS || (v >= CHAIN && v < CHAIN + VB_CHAINS)) {
		uint8_t const last = r->last;
		start(r, v);
		r->last = v ? v : last;
	} else if (v >= SPEED && v < SPEED + 4) {
		r->speed = v - SPEED;
	}
}

void rumbleFrame(struct VbRumble* r) {
	if (r->left && !--r->left) {
		chainNext(r);
	}
}

void rumbleReset(struct VbRumble* r) {
	memset(r, 0, sizeof *r);
	memset(r->times, 1, sizeof r->times);
}

void rumbleLoaded(struct VbRumble* r) {
	for (int i = 0; i < VB_CHAINS; i++) {
		for (int n = 0; n < VB_CHAIN; n++) {
			r->effects[i][n] = r->effects[i][n] > EFFECTS ? 0 : r->effects[i][n];
			r->times[i][n] = r->times[i][n] > 4 ? 1 : r->times[i][n];
		}
	}
	r->chain = r->chain > VB_CHAINS ? 0 : r->chain;
	r->at = r->at > VB_CHAIN ? VB_CHAIN : r->at;
	r->number = r->number >= VB_CHAINS ? 0 : r->number;
	r->last = r->last > EFFECTS && (r->last < CHAIN || r->last >= CHAIN + VB_CHAINS) ? 0 : r->last;
	r->percent = r->percent > 100 ? 100 : r->percent;
	r->speed &= 3;
}

unsigned vbRumble(const struct Vb* vb, unsigned* fast) {
	const struct VbRumble* const r = &vb->s.rumble;
	unsigned const strength = r->left ? r->percent * 0xFFFFu / 100 : 0;
	*fast = r->speed == 0 ? 0 : r->speed == 1 ? strength / 2 : strength;
	return strength;
}
