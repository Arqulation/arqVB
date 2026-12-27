/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "vb/parts.h"

// The VIP. A display frame is 20 ms, and is the emulator's frame too: at 0 the frame clock rises, at 3 to 8 ms
// the left picture is shown and at 13 to 18 the right one. Drawing starts with a game frame, every FRMCYC + 1
// display frames, and does 8 lines at a time into the frame buffer that isn't shown.

enum {
	INTPND = 0x00, INTENB = 0x02, INTCLR = 0x04, DPSTTS = 0x20, DPCTRL = 0x22, BRTA = 0x24, BRTC = 0x28, REST = 0x2A,
	FRMCYC = 0x2E, CTA = 0x30, XPSTTS = 0x40, XPCTRL = 0x42, VER = 0x44, SPT0 = 0x48, SPT3 = 0x4E,
	GPLT0 = 0x60, JPLT3 = 0x6E, BKCOL = 0x70,

	SCANERR = 0x0001, LFBEND = 0x0002, RFBEND = 0x0004, GAMESTART = 0x0008, FRAMESTART = 0x0010,
	SBHIT = 0x2000, XPEND = 0x4000, TIMEERR = 0x8000,
	INTERRUPTS = 0xE01F, DISPLAY_INTERRUPTS = 0x801F, DRAWING_INTERRUPTS = 0xE000,

	DP_RESET = 0x0001, DP_ON = 0x0002, DP_READY = 0x0040, DP_CLOCK = 0x0080, DP_SYNC = 0x0200, DP_LOCK = 0x0400,
	DP_KEPT = 0x0702,
	XP_RESET = 0x0001, XP_ON = 0x0002,

	MS = VB_HZ / 1000,
	BLOCKS = VB_HEIGHT / 8,
	BLOCK_MOST = 16000000,          // more than 8 lines can ever take
	SBOUT_CLOCKS = 56 * MS / 1000,
	// The servo picks where in the column table a picture starts: here, always the middle 96 entries
	CTA_MIDDLE = 0xAF,

	STAGES = 6,
};

static const int32_t stageTimes[STAGES] = { 0, 3 * MS, 8 * MS, 10 * MS, 13 * MS, 18 * MS };

void vipReset(struct Vb* vb) {
	struct VbVip* const v = &vb->s.vipRegs;
	memset(v, 0, sizeof *v);
	v->blockAt = VB_NEVER;
	v->cta = CTA_MIDDLE << 8 | CTA_MIDDLE;
}

static inline uint32_t framebuffer(unsigned eye, unsigned which) {
	return eye << 16 | which << 15;
}

static inline int32_t extend(uint32_t v, unsigned bits) {
	return (int32_t) (v << (32 - bits)) >> (32 - bits);
}

// Drawing, 8 lines at a time

struct Lines {
	uint8_t dots[8][VB_WIDTH + 8]; // 8 more, as dots go in by eights
	int top; // the first one's place in the picture
};

// A character's dots in a line, left to right from the lowest bits
static inline uint32_t character(const struct Vb* vb, uint32_t n, uint32_t line) {
	return half(vb->s.vip + (n >> 9 << 15 | 0x6000 | (n & 511) << 4 | line << 1));
}

static inline void dot(uint8_t* to, uint32_t cell, const uint16_t* palettes, uint32_t line, int x) {
	uint32_t const c = line >> 2 * (cell & 0x2000 ? 7 - x : x) & 3;
	if (c) {
		*to = palettes[cell >> 14] >> 2 * c & 3;
	}
}

// A palette's levels, each in all 8 bytes, for dots(): 0 is see-through
struct Levels {
	uint64_t of[4];
};

static inline struct Levels levelsOf(uint16_t palette) {
	struct Levels l = { { 0 } };
	for (unsigned c = 1; c < 4; c++) {
		l.of[c] = (palette >> 2 * c & 3) * UINT64_C(0x0101010101010101);
	}
	return l;
}

// A character's line from its dot at first on, at most count of them: the leftmost in the lowest byte, as every
// machine this is built for has it in memory. All 8 bytes there are written.
static inline void dots(uint8_t* to, uint32_t cell, const struct Levels* levels, uint32_t line, int first, int count) {
	if (!line) {
		return;
	}
	// The line's bits apart, 2 to a byte
	uint64_t v = (line | (uint64_t) line << 24) & UINT64_C(0x000000FF000000FF);
	v = (v | v << 12) & UINT64_C(0x000F000F000F000F);
	v = (v | v << 6) & UINT64_C(0x0303030303030303);
	if (cell & 0x2000) {
		v = __builtin_bswap64(v);
	}
	v >>= 8 * first;
	if (count < 8) {
		v &= (UINT64_C(1) << 8 * count) - 1;
	}
	uint64_t const low = (v & UINT64_C(0x0101010101010101)) * 0xFF, high = (v >> 1 & UINT64_C(0x0101010101010101)) * 0xFF;
	const uint64_t* const of = levels[cell >> 14].of;
	uint64_t old;
	memcpy(&old, to, 8);
	old = (old & ~(low | high)) | (low & ~high & of[1]) | (high & ~low & of[2]) | (low & high & of[3]);
	memcpy(to, &old, 8);
}

struct Background {
	const uint8_t* maps;            // from 20000
	uint32_t base, wide, high, across; // in maps; across is how many side by side before they repeat
	uint32_t beyond;                // the cell past the edges, if bounded
	bool bounded;
};

static inline uint32_t cellAt(const struct Background* b, int32_t x, int32_t y) {
	if (b->bounded && ((uint32_t) x >= b->wide << 9 || (uint32_t) y >= b->high << 9)) {
		return b->beyond;
	}
	uint32_t const mx = (uint32_t) x >> 9 & (b->wide - 1) & (b->across - 1), my = (uint32_t) y >> 9 & (b->high - 1);
	uint32_t const map = b->base + my * b->across + mx;
	return half(b->maps + (map << 13 | ((uint32_t) y >> 3 & 63) << 7 | ((uint32_t) x >> 3 & 63) << 1));
}

static inline uint32_t cellLine(const struct Vb* vb, uint32_t cell, int32_t y) {
	return character(vb, cell & 0x7FF, cell & 0x1000 ? 7 - (y & 7) : y & 7);
}

static void drawWorld(const struct Vb* vb, const uint8_t* w, unsigned eye, const struct Levels* levels, struct Lines* to) {
	const uint8_t* const high = vb->s.vip + 0x20000;
	const uint16_t* const palettes = vb->s.vipRegs.palettes;
	uint32_t const head = half(w);
	unsigned const kind = head >> 12 & 3;
	int const gp = extend(half(w + 4), 10);
	int const gx = extend(half(w + 2), 10) + (eye ? gp : -gp);
	int const gy = (int16_t) half(w + 6);
	int const mp = extend(half(w + 10), 15);
	int const mx = extend(half(w + 8), 13) + (eye ? mp : -mp);
	int const my = extend(half(w + 12), 13);
	int const width = (kind == 2 ? (int) (half(w + 14) & 0x3FF) : extend(half(w + 14), 13)) + 1;
	int height = (int16_t) half(w + 16) + 1;
	// But for affine ones, a world always fills the 8 lines it starts in, from there on
	if (kind != 2 && gy >= to->top && gy < to->top + 8 && height < to->top + 8 - gy) {
		height = to->top + 8 - gy;
	}
	uint32_t const param = half(w + 18) << 1;

	struct Background b = { .maps = high, .wide = 1u << (head >> 10 & 3), .high = 1u << (head >> 8 & 3), .bounded = head & 0x80 };
	b.across = b.wide * b.high > 8 ? 8 / b.high : b.wide;
	b.base = (head & 15) & ~(b.across * b.high - 1);
	b.beyond = half(high + (half(w + 20) << 1));

	int const left = gx < 0 ? 0 : gx, right = gx + width > VB_WIDTH ? VB_WIDTH : gx + width;
	for (int i = 0; i < 8; i++) {
		int const line = to->top + i - gy;
		if (line < 0 || line >= height || left >= right) {
			continue;
		}
		uint8_t* const out = to->dots[i];
		if (kind == 2) {
			const uint8_t* const p = high + ((param + (uint32_t) line * 16) & 0x1FFFE);
			// The fields' places are OR'd in, so parameters that aren't aligned read others
			uint32_t const at = (uint32_t) (p - high);
			int const dp = (int16_t) half(high + (at | 2));
			uint32_t const dx = (uint32_t) (int16_t) half(high + (at | 6)), dy = (uint32_t) (int16_t) half(high + (at | 8));
			int const from = left - gx + (dp < 0 ? (eye ? 0 : -dp) : eye ? dp : 0);
			uint32_t x = ((uint32_t) (int16_t) half(high + at) << 6) + dx * (uint32_t) from;
			uint32_t y = ((uint32_t) (int16_t) half(high + (at | 4)) << 6) + dy * (uint32_t) from;
			for (int column = left; column < right; column++, x += dx, y += dy) {
				int32_t const sx = (int32_t) x >> 9, sy = (int32_t) y >> 9;
				uint32_t const cell = cellAt(&b, sx, sy);
				dot(out + column, cell, palettes, cellLine(vb, cell, sy), sx & 7);
			}
			continue;
		}
		int32_t x = mx + left - gx;
		int32_t const y = my + line;
		if (kind == 1) {
			uint32_t const at = ((param + (uint32_t) line * 4) & 0x1FFFE) | (eye ? 2 : 0);
			x += extend(half(high + at), 13);
		}
		for (int column = left; column < right;) {
			uint32_t const cell = cellAt(&b, x, y);
			int const count = 8 - (x & 7) < right - column ? 8 - (x & 7) : right - column;
			dots(out + column, cell, levels, cellLine(vb, cell, y), x & 7, count);
			column += count;
			x += count;
		}
	}
}

// How long drawing takes, as measured on a console (skyfloogle.github.io/vip-timing). It's worked out for the 8
// lines about to be drawn, from what's in the memory then. A cost given for a whole world is spread over
// the picture's 28 blocks.

static inline int32_t share(int32_t clocks, int32_t block) {
	return clocks * (block + 1) / BLOCKS - clocks * block / BLOCKS;
}

// Characters from the left picture's first to the right one's last, or the other way round
static inline int32_t charactersAcross(int32_t left, int32_t right, int32_t width) {
	int32_t const from = left < right ? left : right, to = (left < right ? right : left) + width - 1;
	return (to >> 3) - (from >> 3) + 1;
}

static int32_t worldClocks(const struct Vb* vb, const uint8_t* w, int32_t block) {
	unsigned const kind = half(w) >> 12 & 3;
	bool const affine = kind == 2;
	int32_t const top = block * 8;
	int32_t const gy = (int16_t) half(w + 6);
	int32_t const width = (affine ? (int32_t) (half(w + 14) & 0x3FF) : extend(half(w + 14), 13)) + 1;
	int32_t height = (int16_t) half(w + 16) + 1;
	if (!affine && gy >= 0 && height < 8 - (gy & 7)) {
		height = 8 - (gy & 7);
	}
	int32_t clocks = share(affine ? 908 : 880, block);
	if (gy >= VB_HEIGHT - 8 && block == BLOCKS - 1) {
		clocks -= affine ? 12 : 9;
		clocks += gy < VB_HEIGHT ? 0 : affine ? 2 : -1;
	}
	if (gy >= top + 8) {
		return clocks + 5;
	}
	int32_t const end = gy + height; // the line after the last
	if (end <= top || height <= 0) {
		return clocks;
	}
	int32_t const first = gy > top ? gy : top, last = (end < top + 8 ? end : top + 8) - 1;
	int32_t const lines = last - first + 1;
	if (gy >= top) {
		clocks -= affine ? 1 : 4;
	} else if (!affine && end <= top + 8) {
		clocks -= 3;
	}
	if (gy < 0 && !block) {
		clocks += affine ? 5 : end <= 8 ? 6 : 4;
	}
	if (affine) {
		clocks += end > VB_HEIGHT && block == BLOCKS - 1 ? 3 : 0;
		return clocks + 14 + lines * (80 + 4 * width);
	}
	clocks += 16;
	if (width <= 0) {
		return clocks;
	}
	int32_t const mx = extend(half(w + 8), 13), mp = extend(half(w + 10), 15);
	if (kind == 1) {
		const uint8_t* const high = vb->s.vip + 0x20000;
		uint32_t const param = half(w + 18) << 1;
		for (int32_t line = first - gy; line <= last - gy; line++) {
			uint32_t const at = (param + (uint32_t) line * 4) & 0x1FFFE;
			clocks += 98 + 4 * charactersAcross(mx - mp + extend(half(high + at), 13), mx + mp + extend(half(high + (at | 2)), 13), width);
		}
		return clocks;
	}
	int32_t const from = extend(half(w + 12), 13) + first - gy;
	int32_t const rows = ((from + lines - 1) >> 3) - (from >> 3) + 1;
	return clocks + rows * 91 + charactersAcross(mx - mp, mx + mp, width) * 2 * (rows + lines);
}

static inline int objectLine(const uint8_t* o) {
	// Lines from 225 on are above the picture: how far isn't known, and nothing shows until -7
	int const y = half(o + 4) & 0xFF;
	return y > VB_HEIGHT ? y - 256 : y;
}

static inline uint32_t groupFirst(const struct VbVip* v, unsigned group) {
	return group ? (v->objects[group - 1] + 1u) & 1023 : 0;
}

static int32_t objectClocks(const struct Vb* vb, unsigned group, int32_t block) {
	const struct VbVip* const v = &vb->s.vipRegs;
	uint32_t const first = groupFirst(v, group);
	int32_t const top = block * 8;
	int32_t clocks = 0;
	for (uint32_t n = v->objects[group];; n = (n - 1) & 1023) {
		int32_t const y = objectLine(vb->s.vip + 0x3E000 + n * 8) - top;
		clocks += 1;
		if (y > -8 && y < 8) {
			clocks += 42 + (y < 0 ? 5 + 2 * (8 + y) : 2 * (8 - y));
		}
		if (n == first) {
			return clocks;
		}
	}
}

static int32_t blockClocks(const struct Vb* vb, int32_t block) {
	int32_t clocks = share(54688, block);
	unsigned groups = 0;
	for (int n = 31; n >= 0; n--) {
		const uint8_t* const w = vb->s.vip + 0x3D800 + n * 32;
		uint32_t const head = half(w);
		if (head & 0x40) {
			return clocks + 11;
		}
		if (!(head & 0xC000)) {
			clocks += share(561, block);
		} else if ((head >> 12 & 3) == 3) {
			clocks += share(757, block) + objectClocks(vb, 3 - (groups & 3), block);
			clocks += groups && !(groups & 3) ? 1032 : 0;
			groups++;
		} else {
			clocks += worldClocks(vb, w, block);
		}
	}
	return clocks;
}

static void drawObjects(const struct Vb* vb, unsigned group, const struct Levels* levels, struct Lines* to) {
	const struct VbVip* const v = &vb->s.vipRegs;
	uint32_t const first = groupFirst(v, group);
	for (uint32_t n = v->objects[group];; n = (n - 1) & 1023) {
		const uint8_t* const o = vb->s.vip + 0x3E000 + n * 8;
		int const y = objectLine(o);
		uint32_t const eyes = half(o + 2);
		if ((eyes & 0xC000) && y < to->top + 8 && y + 8 > to->top) {
			uint32_t const cell = half(o + 6);
			int const jp = extend(eyes, 10), jx = extend(half(o), 10);
			for (unsigned eye = 0; eye < VB_EYES; eye++) {
				if (!(eyes & 0x8000 >> eye)) {
					continue;
				}
				int const x = jx + (eye ? jp : -jp);
				int const skipped = x < 0 ? -x : 0, end = x + 8 > VB_WIDTH ? VB_WIDTH - x : 8;
				if (skipped >= end) {
					continue;
				}
				for (int i = 0; i < 8; i++) {
					int const line = to[eye].top + i - y;
					if (line < 0 || line > 7) {
						continue;
					}
					dots(to[eye].dots[i] + x + skipped, cell, levels, cellLine(vb, cell, line), skipped, end - skipped);
				}
			}
		}
		if (n == first) {
			return;
		}
	}
}

static void drawBlock(struct Vb* vb) {
	struct VbVip* const v = &vb->s.vipRegs;
	struct Lines lines[VB_EYES];
	for (unsigned eye = 0; eye < VB_EYES; eye++) {
		memset(lines[eye].dots, v->backgroundNow, sizeof lines[eye].dots);
		lines[eye].top = v->block * 8;
	}
	struct Levels levels[8];
	for (int i = 0; i < 8; i++) {
		levels[i] = levelsOf(v->palettes[i]);
	}
	unsigned group = 3;
	for (int n = 31; n >= 0; n--) {
		const uint8_t* const w = vb->s.vip + 0x3D800 + n * 32;
		uint32_t const head = half(w);
		if (head & 0x40) {
			break;
		}
		if (!(head & 0xC000)) {
			continue;
		}
		if ((head >> 12 & 3) == 3) {
			drawObjects(vb, group, levels + 4, lines);
			group = (group - 1) & 3;
			continue;
		}
		for (unsigned eye = 0; eye < VB_EYES; eye++) {
			if (head & 0x8000 >> eye) {
				drawWorld(vb, w, eye, levels, &lines[eye]);
			}
		}
	}
	for (unsigned eye = 0; eye < VB_EYES; eye++) {
		uint8_t* const out = vb->s.vip + framebuffer(eye, !v->shown) + v->block * 2;
		uint16_t columns[VB_WIDTH] = { 0 };
		for (int i = 0; i < 8; i++) {
			for (int x = 0; x < VB_WIDTH; x++) {
				columns[x] |= (uint16_t) (lines[eye].dots[i][x] << 2 * i);
			}
		}
		for (int x = 0; x < VB_WIDTH; x++) {
			memcpy(out + x * 64, columns + x, 2);
		}
	}
	// A new background colour is used after the first 8 lines
	v->backgroundNow = v->background;
}

static void blockStart(struct Vb* vb, int32_t at) {
	struct VbVip* const v = &vb->s.vipRegs;
	v->blockFrom = at;
	v->blockAt = at + blockClocks(vb, v->block);
	if (v->block == v->compare) {
		v->pending |= SBHIT;
	}
}

static void drawingStop(struct VbVip* v) {
	v->drawing = false;
	v->blockAt = VB_NEVER;
}

static void gameFrame(struct Vb* vb, int32_t at) {
	struct VbVip* const v = &vb->s.vipRegs;
	v->pending |= GAMESTART;
	if (v->drawing) {
		v->overtime = true;
		v->pending |= TIMEERR;
		return;
	}
	// The buffers swap as a drawing starts, so with drawing off the last one drawn is never shown: some golf
	// games wait to have buffer 1 drawn, turn drawing off, and from then on wait for buffer 0 to be shown
	if (v->xpen) {
		v->shown ^= 1;
		v->drawing = true;
		v->overtime = false;
		v->block = 0;
		blockStart(vb, at);
	}
}

// Showing a picture

// A dot's light is how long the LED is on, times how often it's pulsed for the column. About 128 of the
// brightness registers' units is as bright as an eye can see.
static void show(struct Vb* vb, unsigned eye) {
	struct VbVip* const v = &vb->s.vipRegs;
	unsigned const a = v->brightness[0], b = v->brightness[1], c = v->brightness[2];
	unsigned const levels[4] = { 0, a, b, a + b + c };
	const uint8_t* const in = vb->s.vip + framebuffer(eye, v->shown);
	const uint8_t* const table = vb->s.vip + 0x3DC00 + eye * 0x200;
	unsigned entry = v->cta >> 8 * eye & 0xFF;
	uint8_t light[4] = { 0 };
	for (int x = 0; x < VB_WIDTH; x++) {
		if (!(x & 3)) {
			unsigned const repeat = (half(table + entry * 2) >> 8) + 1;
			for (int i = 1; i < 4; i++) {
				unsigned const n = levels[i] * repeat;
				light[i] = (uint8_t) ((n > 128 ? 128 : n) * 255 / 128);
			}
			entry = v->dpctrl & DP_LOCK ? entry : (entry - 1) & 0xFF;
		}
		for (int y = 0; y < VB_HEIGHT; y += 8) {
			uint32_t const column = half(in + x * 64 + y / 4);
			for (int i = 0; i < 8; i++) {
				vb->picture[eye][y + i][x] = light[column >> 2 * i & 3];
			}
		}
	}
}

static void displayStage(struct Vb* vb, unsigned stage) {
	struct VbVip* const v = &vb->s.vipRegs;
	bool const on = (v->dpctrl & (DP_ON | DP_SYNC)) == (DP_ON | DP_SYNC);
	unsigned const eye = stage >= 4;
	switch (stage) {
	case 0:
		v->pending |= FRAMESTART;
		if (v->frameCount) {
			v->frameCount--;
		} else {
			v->frameCount = v->frameCycle;
			gameFrame(vb, 0);
		}
		break;
	case 1:
	case 4:
		if (on) {
			v->busy = (uint8_t) (1 << (eye + 2 * v->shown));
			show(vb, eye);
		} else {
			memset(vb->picture[eye], 0, sizeof vb->picture[eye]);
		}
		break;
	case 2:
	case 5:
		if (v->busy) {
			v->busy = 0;
			v->pending |= eye ? RFBEND : LFBEND;
		}
		break;
	}
}

void vipRun(struct Vb* vb, int32_t now) {
	struct VbVip* const v = &vb->s.vipRegs;
	for (;;) {
		int32_t const stage = v->stage < STAGES ? stageTimes[v->stage] : VB_NEVER;
		if (v->blockAt <= now && v->blockAt <= stage) {
			drawBlock(vb);
			if (++v->block < BLOCKS) {
				blockStart(vb, v->blockAt);
			} else {
				v->block = BLOCKS - 1;
				v->overtime = false;
				drawingStop(v);
				v->pending |= XPEND;
			}
		} else if (stage <= now) {
			displayStage(vb, v->stage++);
		} else {
			return;
		}
	}
}

int32_t vipNext(const struct Vb* vb) {
	const struct VbVip* const v = &vb->s.vipRegs;
	int32_t const stage = v->stage < STAGES ? stageTimes[v->stage] : VB_NEVER;
	return v->blockAt < stage ? v->blockAt : stage;
}

void vipFrame(struct Vb* vb) {
	struct VbVip* const v = &vb->s.vipRegs;
	v->stage = 0;
	v->blockFrom -= v->drawing ? VB_FRAME : 0;
	lessFrame(&v->blockAt);
}

uint32_t vipRead(struct Vb* vb, uint32_t a) {
	const struct VbVip* const v = &vb->s.vipRegs;
	a &= 0x7FFFF;
	if (a < 0x5E000 || a > 0x5FFFF) {
		return 0;
	}
	a -= 0x5F800;
	switch (a) {
	case INTPND: return v->pending;
	case INTENB: return v->enabled;
	case DPSTTS:
		return v->dpctrl | DP_READY | (v->stage >= 1 && v->stage < 4 ? DP_CLOCK : 0) | (uint32_t) v->busy << 2;
	case BRTA: case BRTA + 2: case BRTC: return v->brightness[(a - BRTA) / 2];
	case REST: return v->rest;
	case FRMCYC: return v->frameCycle;
	case CTA: return v->cta;
	case XPSTTS: {
		bool const out = v->drawing && vb->s.cpu.clock - v->blockFrom < SBOUT_CLOCKS;
		// The one thing read that changes with nothing due: a loop that saw it can't be passed over
		vb->wait.stored |= out;
		return (out ? 0x8000 : 0) | (uint32_t) v->block << 8 | (v->overtime ? 0x10 : 0) |
			(v->drawing ? v->shown ? 4 : 8 : 0) | (v->xpen ? XP_ON : 0);
	}
	case VER: return 2;
	case BKCOL: return v->background;
	default:
		return a >= SPT0 && a <= SPT3 ? v->objects[(a - SPT0) / 2] :
			a >= GPLT0 && a <= JPLT3 ? v->palettes[(a - GPLT0) / 2] : 0;
	}
}

void vipWrite(struct Vb* vb, uint32_t a, uint16_t n) {
	struct VbVip* const v = &vb->s.vipRegs;
	a &= 0x7FFFF;
	if (a < 0x5F800 || a > 0x5FFFF) {
		return;
	}
	a -= 0x5F800;
	switch (a) {
	case INTENB: v->enabled = n & INTERRUPTS; break;
	case INTCLR: v->pending &= ~n; break;
	case DPCTRL:
		v->dpctrl = n & DP_KEPT;
		if ((n & (DP_ON | DP_SYNC)) != (DP_ON | DP_SYNC)) {
			v->busy = 0;
		}
		if (n & DP_RESET) {
			v->busy = 0;
			v->pending &= ~DISPLAY_INTERRUPTS;
			v->enabled &= ~DISPLAY_INTERRUPTS;
		}
		break;
	case BRTA: case BRTA + 2: case BRTC: v->brightness[(a - BRTA) / 2] = n & 0xFF; break;
	case REST: v->rest = n & 0xFF; break;
	case FRMCYC: v->frameCycle = n & 15; break;
	case XPCTRL:
		// A write with both resets first and then has drawing on: programs do it and wait for its end
		v->xpen = n & XP_ON;
		v->compare = n >> 8 & 31;
		if (n & XP_RESET) {
			drawingStop(v);
			v->overtime = false;
			v->pending &= ~DRAWING_INTERRUPTS;
			v->enabled &= ~DRAWING_INTERRUPTS;
		}
		break;
	case BKCOL: v->background = n & 3; break;
	default:
		if (a >= SPT0 && a <= SPT3) {
			v->objects[(a - SPT0) / 2] = n & 1023;
		} else if (a >= GPLT0 && a <= JPLT3) {
			v->palettes[(a - GPLT0) / 2] = n & 0xFC;
		}
		break;
	}
	vbLines(vb);
}

void vipLoaded(struct Vb* vb) {
	struct VbVip* const v = &vb->s.vipRegs;
	boolLoaded(&v->drawing);
	boolLoaded(&v->xpen);
	boolLoaded(&v->overtime);
	timeLoaded(&v->blockAt, BLOCK_MOST);
	if (!v->drawing || v->blockAt == VB_NEVER) {
		drawingStop(v);
	}
	if (v->blockFrom < -BLOCK_MOST || v->blockFrom > VB_FRAME) {
		v->blockFrom = 0;
	}
	v->stage = v->stage > STAGES ? STAGES : v->stage;
	v->block %= BLOCKS;
	v->shown &= 1;
	v->backgroundNow &= 3;
	v->background &= 3;
	v->frameCycle &= 15;
	v->frameCount &= 15;
	for (int i = 0; i < 4; i++) {
		v->objects[i] &= 1023;
	}
	for (int i = 0; i < 3; i++) {
		v->brightness[i] &= 0xFF;
	}
	memset(v->unused, 0, sizeof v->unused);
}
