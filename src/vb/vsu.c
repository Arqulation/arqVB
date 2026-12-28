/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "vb/parts.h"

#include <string.h>

// The VSU: five channels that play waves of 32 samples, the fifth with a sweep or a modulation of its pitch, and
// one of noise. All its times are whole samples of 480 clocks, but the pitches, which count single clocks.
// From the Sacred Tech Scroll, down to the order in which things round.

enum {
	WAVE_CLOCKS = 4, NOISE_CLOCKS = 40,     // of the pitches
	INTERVAL = 160, ENVELOPE = 640,         // samples: 3.84 and 15.36 ms
	SWEEP_FAST = 40, SWEEP_SLOW = 320,      // 0.96 and 7.68 ms
	ON = 0x80, AUTO = 0x20,                 // SxINT
	LOUDER = 8,                             // SxEV0
	ENVELOPE_ON = 1, ENVELOPE_REPEATS = 2,  // SxEV1
	SWEEP_ON = 0x40, SWEEP_REPEATS = 0x20, MODULATES = 0x10,
	UP = 8,                                 // S5SWP
	PITCHES = 2048,
};

static inline bool playing(const struct VbVsu* v) {
	uint8_t on = 0;
	for (int i = 0; i < 6; i++) {
		on |= v->channels[i].interval;
	}
	return on & ON;
}

static inline uint32_t sweepSamples(const struct VbVsu* v) {
	return (v->sweep >> 4 & 7) * (v->sweep & 0x80 ? SWEEP_SLOW : SWEEP_FAST);
}

// The start of a stretch of the fifth channel's pitch: the next one is worked out now. A sweep past the top
// stops the channel, even when it's turned off.
static void sweepStart(struct VbVsu* v) {
	struct VbChannel* const c = &v->channels[4];
	v->sweepCount = 0;
	v->sweepLength = (uint16_t) sweepSamples(v);
	if (c->envelope1 & MODULATES) {
		v->nextPitch = (uint16_t) ((c->written + (uint32_t) (int32_t) (int8_t) v->modulation[v->modulationAt & 31]) & (PITCHES - 1));
		return;
	}
	uint32_t const by = c->pitch >> (v->sweep & 7);
	uint32_t const next = v->sweep & UP ? c->pitch + by : c->pitch - by;
	if (next >= PITCHES) {
		c->interval &= (uint8_t) ~ON;
	}
	v->nextPitch = (uint16_t) (next & (PITCHES - 1));
}

static void sweepSample(struct VbVsu* v) {
	struct VbChannel* const c = &v->channels[4];
	if (!v->sweepLength || ++v->sweepCount < v->sweepLength) {
		return;
	}
	if ((c->envelope1 & SWEEP_ON) && !v->modulationDone) {
		c->pitch = v->nextPitch;
		if (c->envelope1 & MODULATES) {
			v->modulationAt = (v->modulationAt + 1) & 31;
			v->modulationDone = !v->modulationAt && !(c->envelope1 & SWEEP_REPEATS);
		}
	}
	sweepStart(v);
}

static void envelopeSample(struct VbChannel* c) {
	if (++c->envelopeCount < ((c->envelope0 & 7) + 1u) * ENVELOPE) {
		return;
	}
	c->envelopeCount = 0;
	if (!(c->envelope1 & ENVELOPE_ON)) {
		return;
	}
	if (c->level != (c->envelope0 & LOUDER ? 15 : 0)) {
		c->level = (uint8_t) (c->envelope0 & LOUDER ? c->level + 1 : c->level - 1);
	} else if (c->envelope1 & ENVELOPE_REPEATS) {
		c->level = c->envelope0 >> 4;
	}
}

static uint32_t noise(struct VbVsu* v, uint32_t steps) {
	static const uint8_t taps[8] = { 14, 10, 13, 4, 8, 6, 9, 11 };
	unsigned const tap = taps[v->channels[5].envelope1 >> 4 & 7];
	uint32_t r = v->noise;
	while (steps--) {
		r = (r << 1 | (~(r >> 7 ^ r >> tap) & 1)) & 0x7FFF;
	}
	v->noise = (uint16_t) r;
	return r & 1 ? 63 : 0;
}

static void sample(struct VbVsu* v, int16_t* out) {
	uint32_t sums[2] = { 0, 0 };
	for (int i = 0; i < 6; i++) {
		struct VbChannel* const c = &v->channels[i];
		if (!(c->interval & ON)) {
			continue;
		}
		c->clocks += VB_SAMPLE;
		uint32_t const each = (PITCHES - c->pitch) * (i == 5 ? NOISE_CLOCKS : WAVE_CLOCKS);
		uint32_t const steps = c->clocks / each;
		c->clocks -= steps * each;
		uint32_t in;
		if (i == 5) {
			in = noise(v, steps);
		} else {
			c->at = (uint8_t) ((c->at + steps) & 31);
			in = c->wave < 5 ? v->waves[c->wave][c->at] : 0;
		}
		for (int side = 0; side < 2; side++) {
			uint32_t const level = side ? c->levels & 15 : c->levels >> 4;
			sums[side] += level && c->level ? in * ((level * c->level >> 3) + 1) : 0;
		}
		envelopeSample(c);
		if (i == 4) {
			sweepSample(v);
		}
		if ((c->interval & AUTO) && ++c->intervalCount >= ((c->interval & 31) + 1u) * INTERVAL) {
			c->interval &= (uint8_t) ~ON;
		}
	}
	// The way out is a high-pass at 7.2 Hz: 100 ohms and 220 uF, so each sample keeps 0.022 / (0.022 + 24 us)
	// of the last, here in 30 bits. The loudest is 685 in, and twice that peak to peak.
	// Games stay far below that: the loudest of 106 gets to 27,320 here, so what's past 16 bits is only cut.
	for (int side = 0; side < 2; side++) {
		int32_t const in = (int32_t) (sums[side] >> 4);
		int64_t const y = (v->out[side] + (int64_t) (in - v->in[side]) * (1 << 16)) * 1072571746 >> 30;
		v->in[side] = (int16_t) in;
		v->out[side] = (int32_t) y;
		int32_t const loud = (int32_t) (y * 80 >> 16);
		out[side] = (int16_t) (loud > 32767 ? 32767 : loud < -32768 ? -32768 : loud);
	}
}

void vsuRun(struct Vb* vb, int32_t now) {
	struct VbVsu* const v = &vb->s.vsu;
	now = now < VB_FRAME ? now : VB_FRAME;
	while (v->sampleAt <= now && vb->samples < VB_SAMPLES_MOST) {
		sample(v, vb->sound[vb->samples++]);
		v->sampleAt += VB_SAMPLE;
	}
}

void vsuFrame(struct Vb* vb) {
	vb->s.vsu.sampleAt -= VB_FRAME;
}

static void channelWrite(struct VbVsu* v, unsigned i, unsigned reg, uint8_t x) {
	struct VbChannel* const c = &v->channels[i];
	switch (reg) {
	case 0:
		c->interval = x;
		c->clocks = 0;
		c->at = 0;
		c->intervalCount = c->envelopeCount = 0;
		if (i == 4) {
			v->modulationAt = 0;
			v->modulationDone = false;
			sweepStart(v);
		} else if (i == 5) {
			v->noise = 0;
		}
		break;
	case 1: c->levels = x; break;
	case 2:
		c->written = (uint16_t) ((c->written & 0x700) | x);
		c->pitch = (uint16_t) ((c->pitch & 0x700) | x);
		break;
	case 3:
		c->written = (uint16_t) ((c->written & 0xFF) | (x & 7) << 8);
		c->pitch = (uint16_t) ((c->pitch & 0xFF) | (x & 7) << 8);
		break;
	case 4:
		c->envelope0 = x;
		c->level = x >> 4;
		break;
	case 5:
		c->envelope1 = x;
		if (i == 5) {
			v->noise = 0;
		}
		break;
	case 6: c->wave = x & 7; break;
	default:
		if (i == 4) {
			v->sweep = x;
			// A new length counts at once, unless this stretch is past it already
			uint32_t const samples = sweepSamples(v);
			if (samples > v->sweepCount || !samples || !v->sweepLength) {
				v->sweepLength = (uint16_t) samples;
			}
		}
		break;
	}
}

// Bytes four apart. It's only ever written. It has the lower half of the bus, and a byte for an odd address goes
// out on the upper one (NEC's figure 3-5), so that never gets here: a game that fills its waves so is silent.
// It doesn't have the address's bit 1.
void vsuWrite(struct Vb* vb, uint32_t a, uint8_t x) {
	struct VbVsu* const v = &vb->s.vsu;
	vsuRun(vb, vb->s.cpu.clock);
	if (a & 1) {
		return;
	}
	a &= 0x7FC;
	unsigned const at = a >> 2 & 31;
	if (a < 0x280) {
		if (!playing(v)) {
			v->waves[a >> 7][at] = x & 63;
		}
	} else if (a < 0x300) {
		if (!(v->channels[4].interval & ON)) {
			v->modulation[at] = x;
		}
	} else if (a == 0x580) {
		for (int i = 0; (x & 1) && i < 6; i++) {
			v->channels[i].interval &= (uint8_t) ~ON;
		}
	} else if (a >= 0x400 && a < 0x580 && !(a & 0x20)) {
		channelWrite(v, (a - 0x400) >> 6, a >> 2 & 7, x);
	}
}

void vsuReset(struct Vb* vb) {
	memset(&vb->s.vsu, 0, sizeof vb->s.vsu);
	vb->s.vsu.sampleAt = VB_SAMPLE;
}

void vsuLoaded(struct Vb* vb) {
	struct VbVsu* const v = &vb->s.vsu;
	if (v->sampleAt <= 0 || v->sampleAt > VB_SAMPLE) {
		v->sampleAt = VB_SAMPLE;
	}
	for (int i = 0; i < 6; i++) {
		struct VbChannel* const c = &v->channels[i];
		c->pitch &= PITCHES - 1;
		c->written &= PITCHES - 1;
		c->clocks %= PITCHES * NOISE_CLOCKS;
		c->at &= 31;
		c->wave &= 7;
		c->level &= 15;
	}
	for (int i = 0; i < 5; i++) {
		for (int k = 0; k < 32; k++) {
			v->waves[i][k] &= 63;
		}
	}
	for (int side = 0; side < 2; side++) {
		v->in[side] = v->in[side] < 0 || v->in[side] > 685 ? 0 : v->in[side];
		v->out[side] = v->out[side] > 1370 << 16 || v->out[side] < -(1370 << 16) ? 0 : v->out[side];
	}
	v->noise &= 0x7FFF;
	v->nextPitch &= PITCHES - 1;
	v->modulationAt &= 31;
	boolLoaded(&v->modulationDone);
}
