/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "vb/parts.h"

#include <stdlib.h>
#include <string.h>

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

	MIRRORS_SETTLE = 203,           // display frames: 4 s

	STAGES = 6,
};

static const int32_t stageTimes[STAGES] = { 0, 3 * MS, 8 * MS, 10 * MS, 13 * MS, 18 * MS };

void vipReset(struct Vb* vb) {
	struct VbVip* const v = &vb->s.vipRegs;
	memset(v, 0, sizeof *v);
	v->blockAt = VB_NEVER;
	v->settling = vb->slowMirrors ? MIRRORS_SETTLE : 0;
	v->cta = CTA_MIDDLE << 8 | CTA_MIDDLE;
}

static inline uint32_t framebuffer(unsigned eye, unsigned which) {
	return eye << 16 | which << 15;
}

static inline int32_t extend(uint32_t v, unsigned bits) {
	return (int32_t) (v << (32 - bits)) >> (32 - bits);
}

// Drawing, 8 lines at a time

// 8 lines of 8 dots each, a line to a lane with its leftmost dot in the lowest bits: a character as it is in memory. The
// compiler makes this SSE2 or NEON.
typedef uint16_t Cell __attribute__((vector_size(16)));

enum { COLUMNS = VB_WIDTH / 8 };

struct Lines {
	Cell cells[COLUMNS + 2]; // one more on each side, for what sticks out
	int top; // the first line's place in the picture
};

#ifdef __clang__
#define LANES(v, a, b, c, d, e, f, g, h) __builtin_shufflevector(v, v, a, b, c, d, e, f, g, h)
#else
#define LANES(v, a, b, c, d, e, f, g, h) __builtin_shuffle(v, (Cell) { a, b, c, d, e, f, g, h })
#endif

static inline Cell cellOf(const void* p) {
	Cell c;
	memcpy(&c, p, sizeof c);
	return c;
}

static inline Cell all(unsigned v) {
	return (Cell) { 0 } + (uint16_t) v;
}

static inline bool blank(Cell c) {
	uint64_t v[2];
	memcpy(v, &c, sizeof v);
	return !(v[0] | v[1]);
}

// Lines for columns, which the frame buffers have: each lane is then a column, its uppermost dot in the lowest bits. The
// same again brings them back.
static inline Cell turned(Cell v) {
	static const Cell first4 = { 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF }, first2 = { 0xFFFF, 0xFFFF, 0, 0, 0xFFFF, 0xFFFF },
		first1 = { 0xFFFF, 0, 0xFFFF, 0, 0xFFFF, 0, 0xFFFF };
	Cell o = LANES(v, 4, 5, 6, 7, 0, 1, 2, 3);
	v = (((v & 0x00FF) | o << 8) & first4) | ((o >> 8 | (v & 0xFF00)) & ~first4);
	o = LANES(v, 2, 3, 0, 1, 6, 7, 4, 5);
	v = (((v & 0x0F0F) | (o & 0x0F0F) << 4) & first2) | (((o >> 4 & 0x0F0F) | (v & 0xF0F0)) & ~first2);
	o = LANES(v, 1, 0, 3, 2, 5, 4, 7, 6);
	return (((v & 0x3333) | (o & 0x3333) << 2) & first1) | (((o >> 2 & 0x3333) | (v & 0xCCCC)) & ~first1);
}

// A character's dots in a line, left to right from the lowest bits
static inline uint32_t character(const struct Vb* vb, uint32_t n, uint32_t line) {
	return half(vb->s.vip + (n >> 9 << 15 | 0x6000 | (n & 511) << 4 | line << 1));
}

// A palette's levels, each in all 8 of a line's dots. 0 is see-through.
struct Levels {
	uint16_t of[4];
};

static inline struct Levels levelsOf(uint16_t palette) {
	struct Levels l = { { 0 } };
	for (unsigned c = 1; c < 4; c++) {
		l.of[c] = (uint16_t) ((palette >> 2 * c & 3) * 0x5555);
	}
	return l;
}

// These are for a line in 16 bits or 8 of them in a Cell alike

// Both bits of each dot that isn't see-through
#define SEEN(v) ((((v) | (v) >> 1) & 0x5555) * 3)

// The line's colours through a palette
#define THROUGH(v, l) (((v) & ~((v) >> 1) & 0x5555) * 3 & (l)->of[1]) | (((v) >> 1 & ~(v) & 0x5555) * 3 & (l)->of[2]) | \
	(((v) & (v) >> 1 & 0x5555) * 3 & (l)->of[3])

// Its dots the other way round
#define FLIPPED_4(v) (((v) >> 4 & 0x0F0F) | ((v) & 0x0F0F) << 4)
#define FLIPPED_2(v) (((v) >> 2 & 0x3333) | ((v) & 0x3333) << 2)

static inline Cell cellFlipped(Cell v) {
	v = v >> 8 | v << 8;
	v = FLIPPED_4(v);
	return FLIPPED_2(v);
}

static inline uint32_t lineFlipped(uint32_t v) {
	v = v >> 8 | (v & 0xFF) << 8;
	v = FLIPPED_4(v);
	return FLIPPED_2(v);
}

// The dots of a line from one on, so many
static inline unsigned dotsOf(int first, int count) {
	return ((1u << 2 * count) - 1) << 2 * first;
}

// 8 dots of each line over what's there, from a column on
static inline void put(struct Lines* to, int column, Cell v, const struct Levels* l) {
	unsigned const by = 2 * (column & 7);
	Cell* const at = to->cells + ((column + 8) >> 3);
	Cell const seen = SEEN(v), dots = THROUGH(v, l);
	at[0] = (at[0] & ~(seen << by)) | dots << by;
	if (by) {
		at[1] = (at[1] & ~(seen >> (16 - by))) | dots >> (16 - by);
	}
}

// ... or of one line
static inline void putLine(struct Lines* to, int i, int column, uint32_t seen, uint32_t dots) {
	unsigned const by = 2 * (column & 7);
	uint16_t* const at = (uint16_t*) (to->cells + ((column + 8) >> 3)) + i;
	seen <<= by;
	dots <<= by;
	at[0] = (uint16_t) ((at[0] & ~seen) | dots);
	at[8] = (uint16_t) ((at[8] & ~(seen >> 16)) | dots >> 16);
}

// A character's lines for the 8 being drawn, of which the first is its line at from (-7 to 7), with what's of its
// neighbours in memory in the lines it doesn't have
static inline Cell characterCell(const struct Vb* vb, uint32_t cell, int from) {
	uint32_t const n = cell & 0x7FF;
	const uint8_t* const p = vb->s.vip + (n >> 9 << 15 | 0x6000 | (n & 511) << 4);
	if (cell & 0x1000) {
		Cell const v = cellOf(p - 2 * from);
		return LANES(v, 7, 6, 5, 4, 3, 2, 1, 0);
	}
	return cellOf(p + 2 * from);
}

// The lanes from one up to another, of those there are
static inline Cell lanes(int from, int to) {
	static const uint16_t edge[24] = { [8] = 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF };
	from = from < 0 ? 0 : from > 8 ? 8 : from;
	to = to < 0 ? 0 : to > 8 ? 8 : to;
	return cellOf(edge + 8 - from) & cellOf(edge + 16 - to);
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
	if (left >= right) {
		return;
	}
	if (kind == 0) {
		// Whole cells, from two rows of the map unless they're level with the picture's
		int32_t const y = my + to->top - gy;
		int const in = y & 7;
		Cell const upper = lanes(gy - to->top, gy - to->top + height), rows[2] = { upper & lanes(0, 8 - in), upper & lanes(8 - in, 8) };
		int32_t const from = mx - gx;
		for (int row = 0; row < 2; row++) {
			if (blank(rows[row])) {
				continue;
			}
			for (int column = left; column < right;) {
				int32_t const x = from + column;
				int const first = x & 7, count = 8 - first < right - column ? 8 - first : right - column;
				uint32_t const cell = cellAt(&b, x, y + 8 * row);
				Cell v = characterCell(vb, cell, in - 8 * row) & rows[row];
				if (!blank(v)) {
					v = cell & 0x2000 ? cellFlipped(v) : v;
					put(to, column - first, count < 8 ? v & all(dotsOf(first, count)) : v, &levels[cell >> 14]);
				}
				column += count;
			}
		}
		return;
	}
	for (int i = 0; i < 8; i++) {
		int const line = to->top + i - gy;
		if (line < 0 || line >= height) {
			continue;
		}
		if (kind == 2) {
			const uint8_t* const p = high + ((param + (uint32_t) line * 16) & 0x1FFFE);
			// The fields' places are OR'd in, so parameters that aren't aligned read others
			uint32_t const at = (uint32_t) (p - high);
			int const dp = (int16_t) half(high + (at | 2));
			uint32_t const dx = (uint32_t) (int16_t) half(high + (at | 6)), dy = (uint32_t) (int16_t) half(high + (at | 8));
			int const from = left - gx + (dp < 0 ? (eye ? 0 : -dp) : eye ? dp : 0);
			uint32_t x = ((uint32_t) (int16_t) half(high + at) << 6) + dx * (uint32_t) from;
			uint32_t y = ((uint32_t) (int16_t) half(high + (at | 4)) << 6) + dy * (uint32_t) from;
			// The character's line that the last dot was in, turned and through its palette: the next is often there too
			int32_t lastX = INT32_MIN, lastY = 0;
			uint32_t seen = 0, colours = 0;
			for (int column = left; column < right;) {
				int const start = column & ~7, end = start + 8 < right ? start + 8 : right;
				uint32_t some = 0, dots = 0;
				for (; column < end; column++, x += dx, y += dy) {
					int32_t const sx = (int32_t) x >> 9, sy = (int32_t) y >> 9;
					if (sx >> 3 != lastX || sy != lastY) {
						lastX = sx >> 3;
						lastY = sy;
						uint32_t const cell = cellAt(&b, sx, sy);
						uint32_t v = cellLine(vb, cell, sy);
						v = cell & 0x2000 ? lineFlipped(v) : v;
						seen = SEEN(v);
						colours = THROUGH(v, &levels[cell >> 14]);
					}
					some |= (seen >> 2 * (sx & 7) & 3) << 2 * (column & 7);
					dots |= (colours >> 2 * (sx & 7) & 3) << 2 * (column & 7);
				}
				if (some) {
					putLine(to, i, start, some, dots);
				}
			}
			continue;
		}
		int32_t const y = my + line;
		uint32_t const at = ((param + (uint32_t) line * 4) & 0x1FFFE) | (eye ? 2 : 0);
		int32_t const from = mx - gx + extend(half(high + at), 13);
		for (int column = left; column < right;) {
			int32_t const x = from + column;
			int const first = x & 7, count = 8 - first < right - column ? 8 - first : right - column;
			uint32_t const cell = cellAt(&b, x, y);
			uint32_t v = cellLine(vb, cell, y);
			if (v) {
				v = (cell & 0x2000 ? lineFlipped(v) : v) & dotsOf(first, count);
				uint32_t const seen = SEEN(v), dots = THROUGH(v, &levels[cell >> 14]);
				putLine(to, i, column - first, seen, dots);
			}
			column += count;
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
	return group ? (v->objectsNow[group - 1] + 1u) & 1023 : 0;
}

static int32_t objectClocks(const struct Vb* vb, unsigned group, int32_t block) {
	const struct VbVip* const v = &vb->s.vipRegs;
	uint32_t const first = groupFirst(v, group);
	int32_t const top = block * 8;
	int32_t clocks = 0;
	for (uint32_t n = v->objectsNow[group];; n = (n - 1) & 1023) {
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
	for (uint32_t n = v->objectsNow[group];; n = (n - 1) & 1023) {
		const uint8_t* const o = vb->s.vip + 0x3E000 + n * 8;
		int const y = objectLine(o);
		uint32_t const eyes = half(o + 2);
		if ((eyes & 0xC000) && y < to->top + 8 && y + 8 > to->top) {
			uint32_t const cell = half(o + 6);
			int const jp = extend(eyes, 10), jx = extend(half(o), 10);
			int const from = to->top - y;
			Cell v = characterCell(vb, cell, from) & lanes(-from, 8 - from);
			if (!blank(v)) {
				v = cell & 0x2000 ? cellFlipped(v) : v;
				for (unsigned eye = 0; eye < VB_EYES; eye++) {
					int const x = jx + (eye ? jp : -jp);
					if (eyes & 0x8000 >> eye && x > -8 && x < VB_WIDTH) {
						put(&to[eye], x, v, &levels[cell >> 14]);
					}
				}
			}
		}
		if (n == first) {
			return;
		}
	}
}

static void keepScene(struct Vb* vb) {
	struct VbScenes* const k = vb->scenes;
	const struct VbVip* const v = &vb->s.vipRegs;
	if (!v->block) {
		k->now = (k->now + 1) % VB_SCENES;
		k->scene[k->now].serial = ++k->serial;
		k->scene[k->now].memories = 0;
		k->scene[k->now].whole = false;
	}
	struct VbScene* const s = &k->scene[k->now];
	if (v->block && !s->memories) {
		return; // its beginning is missing
	}
	const struct VbSceneMemory* const last = s->memories ? s->memory[s->memories - 1] : NULL;
	if (!last || k->written || memcmp(last->palettes, v->palettes, sizeof last->palettes) || memcmp(last->objects, v->objectsNow, sizeof last->objects)) {
		struct VbSceneMemory** const m = &s->memory[s->memories];
		*m = *m ? *m : malloc(sizeof **m);
		if (!*m) {
			s->memories = 0;
			return;
		}
		memcpy((*m)->memory, vb->s.vip + 0x20000, 0x20000);
		for (int i = 0; i < 4; i++) {
			memcpy((*m)->memory + 0x20000 + i * 0x2000, vb->s.vip + i * 0x8000 + 0x6000, 0x2000);
		}
		memcpy((*m)->palettes, v->palettes, sizeof (*m)->palettes);
		memcpy((*m)->objects, v->objectsNow, sizeof (*m)->objects);
		(*m)->block = v->block;
		s->memories++;
	}
	k->written = false;
	s->background[v->block] = v->backgroundNow;
}

static void drawBlock(struct Vb* vb) {
	struct VbVip* const v = &vb->s.vipRegs;
	if (vb->scenes) {
		keepScene(vb);
	}
	struct Lines lines[VB_EYES];
	for (unsigned eye = 0; eye < VB_EYES; eye++) {
		for (int n = 0; n < COLUMNS + 2; n++) {
			lines[eye].cells[n] = all(v->backgroundNow * 0x5555u);
		}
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
		for (int n = 0; n < COLUMNS; n++) {
			uint16_t columns[8];
			Cell const c = turned(lines[eye].cells[n + 1]);
			memcpy(columns, &c, sizeof columns);
			for (int x = 0; x < 8; x++) {
				memcpy(out + (n * 8 + x) * 64, columns + x, 2);
			}
		}
	}
	if (vb->scenes) {
		struct VbScene* const s = &vb->scenes->scene[vb->scenes->now];
		for (unsigned eye = 0; eye < VB_EYES; eye++) {
			const uint8_t* const out = vb->s.vip + framebuffer(eye, !v->shown) + v->block * 2;
			for (int x = 0; x < VB_WIDTH; x++) {
				memcpy(&s->drawn[eye][x][v->block * 2], out + x * 64, 2);
			}
		}
		s->whole = v->block == BLOCKS - 1 && s->memories;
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
	// The buffers swap as a drawing starts, if the last one was finished. So with drawing off the last one drawn is never
	// shown: some golf games wait to have buffer 1 drawn, turn drawing off, and from then on wait for buffer 0 to be shown
	if (v->xpen) {
		v->shown = v->next ? v->next - 1 : v->shown;
		v->next = 0;
		memcpy(v->objectsNow, v->objects, sizeof v->objectsNow);
		v->drawing = true;
		v->overtime = false;
		v->block = 0;
		blockStart(vb, at);
	}
}

// Showing a picture

// The scene a picture was drawn from: the one that comes nearest, for a program may have drawn in the picture too. That's
// surer than following what becomes of each, since a state may bring back other pictures.
static void findScene(struct Vb* vb, unsigned eye, const uint8_t* picture) {
	struct VbScenes* const k = vb->scenes;
	int least = VB_OVER + 1;
	k->shown[eye].scene = NULL;
	k->shown[eye].overs = 0;
	for (int i = 0; i < VB_SCENES && least; i++) {
		const struct VbScene* const s = &k->scene[(k->now + VB_SCENES - i) % VB_SCENES];
		int differ = 0;
		for (int x = 0; s->whole && x < VB_WIDTH && differ < least; x++) {
			if (memcmp(s->drawn[eye][x], picture + x * 64, VB_HEIGHT / 4)) {
				for (int y = 0; y < VB_HEIGHT / 4; y++) {
					differ += s->drawn[eye][x][y] != picture[x * 64 + y];
				}
			}
		}
		if (s->whole && differ < least) {
			least = differ;
			k->shown[eye].scene = s;
		}
	}
	const struct VbScene* const s = k->shown[eye].scene;
	for (int x = 0; least && s && x < VB_WIDTH; x++) {
		for (int y = 0; y < VB_HEIGHT / 4; y++) {
			if (s->drawn[eye][x][y] != picture[x * 64 + y]) {
				k->shown[eye].over[k->shown[eye].overs].x = (uint16_t) x;
				k->shown[eye].over[k->shown[eye].overs++].y = (uint16_t) (y * 4);
			}
		}
	}
}

// A dot's light is how long the LED is on, times how often it's pulsed for the column. About 128 of the
// brightness registers' units is as bright as an eye can see.
static void show(struct Vb* vb, unsigned eye) {
	struct VbVip* const v = &vb->s.vipRegs;
	unsigned const a = v->brightness[0], b = v->brightness[1], c = v->brightness[2];
	unsigned const levels[4] = { 0, a, b, a + b + c };
	const uint8_t* const in = vb->s.vip + framebuffer(eye, v->shown);
	const uint8_t* const table = vb->s.vip + 0x3DC00 + eye * 0x200;
	unsigned entry = v->cta >> 8 * eye & 0xFF;
	if (vb->scenes) {
		findScene(vb, eye, in);
	}
	for (int x = 0; x < VB_WIDTH; x += 8) {
		// The light of each of 8 columns, by level
		uint64_t light[4] = { 0 };
		for (int part = 0; part < 64; part += 32) {
			unsigned const repeat = (half(table + entry * 2) >> 8) + 1;
			for (int i = 1; i < 4; i++) {
				unsigned const n = levels[i] * repeat;
				unsigned const bright = (n > 128 ? 128 : n) * 255 / 128;
				light[i] |= (uint64_t) (bright * 0x01010101u) << part;
				if (vb->scenes) {
					vb->scenes->shown[eye].light[x / 4 + part / 32][i] = (uint8_t) bright;
				}
			}
			entry = v->dpctrl & DP_LOCK ? entry : (entry - 1) & 0xFF;
		}
		for (int y = 0; y < VB_HEIGHT; y += 8) {
			uint16_t lines[8];
			for (int i = 0; i < 8; i++) {
				memcpy(lines + i, in + (x + i) * 64 + y / 4, 2);
			}
			if (blank(cellOf(lines))) {
				for (int i = 0; i < 8; i++) {
					memset(&vb->picture[eye][y + i][x], 0, 8);
				}
				continue;
			}
			Cell const c = turned(cellOf(lines));
			memcpy(lines, &c, sizeof lines);
			for (int i = 0; i < 8; i++) {
				// A line's bits apart, 2 to a byte, and then each of them all over its byte
				uint64_t const ones = UINT64_C(0x0101010101010101);
				uint64_t d = (lines[i] | (uint64_t) lines[i] << 24) & UINT64_C(0x000000FF000000FF);
				d = (d | d << 12) & UINT64_C(0x000F000F000F000F);
				d = (d | d << 6) & UINT64_C(0x0303030303030303);
				uint64_t const low = (d & ones) * 0xFF, high = (d >> 1 & ones) * 0xFF;
				d = (low & ~high & light[1]) | (high & ~low & light[2]) | (low & high & light[3]);
				memcpy(&vb->picture[eye][y + i][x], &d, 8);
			}
		}
	}
}

static void displayStage(struct Vb* vb, unsigned stage) {
	struct VbVip* const v = &vb->s.vipRegs;
	unsigned const eye = stage >= 4;
	switch (stage) {
	case 0:
		v->displays = v->dpctrl & (DP_ON | DP_SYNC);
		v->settling -= v->settling > 0;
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
		if (v->displays == (DP_ON | DP_SYNC) && !v->settling) {
			v->busy = (uint8_t) (1 << (eye + 2 * v->shown));
			if (!(vb->unseen >> eye & 1)) {
				show(vb, eye);
			}
		} else {
			memset(vb->picture[eye], 0, sizeof vb->picture[eye]);
			if (vb->scenes) {
				vb->scenes->shown[eye].scene = NULL;
			}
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
				v->next = 2 - v->shown;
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
		return (v->dpctrl & ~(DP_ON | DP_SYNC)) | (v->displays & (DP_ON | DP_SYNC)) | (v->settling ? 0 : DP_READY) | (v->stage >= 1 && v->stage < 4 ? DP_CLOCK : 0) | (uint32_t) v->busy << 2;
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
		if (n & DP_RESET) {
			// Nothing more is shown until the next display frame, and that begins a game frame
			v->displays |= DP_RESET;
			v->busy = 0;
			v->frameCount = 0;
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
			v->next = 1; // so the next drawing goes to buffer 1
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
	v->next = v->next > 2 ? 0 : v->next;
	v->displays &= DP_ON | DP_SYNC | DP_RESET;
	v->backgroundNow &= 3;
	v->background &= 3;
	v->frameCycle &= 15;
	v->frameCount &= 15;
	for (int i = 0; i < 4; i++) {
		v->objects[i] &= 1023;
		v->objectsNow[i] &= 1023;
	}
	for (int i = 0; i < 3; i++) {
		v->brightness[i] &= 0xFF;
	}
	memset(v->unused, 0, sizeof v->unused);
}
