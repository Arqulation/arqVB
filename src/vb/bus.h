/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef VB_BUS_H
#define VB_BUS_H

#include "vb/parts.h"

// The clocks of the processor's 16-bit bus, which one thing at a time has: a refresh, a store from the buffer
// of two, a load, or a word of program fetched ahead when the cache is off, in that order when they want it
// together. NEC's manuals have no figures for a bus with waits, so these come from a console, measured by
// enthusi in 2021 (virtual-boy.com, "mem.vb"): tests/vbtiming.c has the loops and the figures. BUS_LOADED comes
// from the difference left with another test, Guy Perfect's "speedy" of 2013.
enum {
	BUS_REFRESH = 320, BUS_REFRESH_CLOCKS = 8,
	BUS_AFTER_LOAD = 1,     // from the bus's end to the next instruction, unless it's a load after a load
	BUS_LOADED = 1,         // more to use what the instruction before has loaded, but as what's to be stored
	BUS_STORE_WAIT = 2,     // from the store to when it may have the bus
	BUS_QUEUE = 6,          // bytes of program fetched ahead
	BUS_JUMP = 5,           // a branch taken, or a jump
	BUS_FLAGS = 2,          // more for a branch on flags right after what set them
	// More for the VIP's memory while it draws, for it has it first. "speedy" has it drawing all the while
	BUS_DRAWING_READ = 7, BUS_DRAWING_WRITE = 1,
};

// The clocks of a halfword
static inline int32_t busClocks(const struct Vb* vb, uint32_t a, bool write) {
	switch (a >> 24 & 7) {
	case 0:
		if ((a & 0x7E000) == 0x5E000) {
			return 4; // its registers have nothing to wait for
		}
		return write ? 4 + (vb->s.vipRegs.drawing ? BUS_DRAWING_WRITE : 0) : 8 + (vb->s.vipRegs.drawing ? BUS_DRAWING_READ : 0);
	case 4: return 4 - (vb->s.ports.wcr >> 1 & 1);
	case 7: return 4 - (vb->s.ports.wcr & 1);
	default: return 3;
	}
}

// Whatever has the bus next, if it starts before a time. Program fetched during a jump is thrown away.
static inline bool busNext(struct Vb* vb, int32_t before, bool ahead, bool wasted) {
	struct VbBus* const b = &vb->s.bus;
	int32_t const refresh = b->refresh > b->free ? b->refresh : b->free;
	int32_t const store = !b->stores ? INT32_MAX : b->stored[0] > b->free ? b->stored[0] : b->free;
	int32_t const fetch = !ahead || b->queue + 4 > BUS_QUEUE ? INT32_MAX : b->spaceAt > b->free ? b->spaceAt : b->free;
	if (refresh <= store && refresh <= fetch) {
		if (refresh >= before) {
			return false;
		}
		b->free = refresh + BUS_REFRESH_CLOCKS;
		b->refresh += BUS_REFRESH;
	} else if (store <= fetch) {
		if (store >= before) {
			return false;
		}
		b->free = b->storeEnd = store + b->storeClocks[0];
		b->stored[0] = b->stored[1];
		b->storeClocks[0] = b->storeClocks[1];
		b->stores--;
	} else {
		if (fetch >= before) {
			return false;
		}
		uint32_t const a = b->next + b->queue;
		b->free = fetch + 2 * busClocks(vb, a, false);
		if (!wasted) {
			b->readyAt = b->free;
			b->arriving = (uint8_t) (4 - (a & 2));
			b->queue += b->arriving;
		}
	}
	return true;
}

// All that starts before a time with the cache on: refreshes and stores
static inline void busCached(struct VbBus* b, int32_t now) {
	for (;;) {
		int32_t const store = !b->stores ? INT32_MAX : b->stored[0] > b->free ? b->stored[0] : b->free;
		if (b->refresh <= store) {
			int32_t const refresh = b->refresh > b->free ? b->refresh : b->free;
			if (refresh >= now) {
				return;
			}
			b->free = refresh + BUS_REFRESH_CLOCKS;
			b->refresh += BUS_REFRESH;
		} else if (store >= now) {
			return;
		} else {
			b->free = b->storeEnd = store + b->storeClocks[0];
			b->stored[0] = b->stored[1];
			b->storeClocks[0] = b->storeClocks[1];
			b->stores--;
		}
	}
}

static inline void busTo(struct Vb* vb, int32_t now, bool wasted) {
	if (vb->s.cpu.chcw & 2) {
		busCached(&vb->s.bus, now);
		return;
	}
	while (vb->s.bus.free < now && busNext(vb, now, true, wasted)) {
	}
}

// The bus for some clocks as soon as the stores are done: when it ends
static inline int32_t busTake(struct Vb* vb, int32_t now, int32_t clocks) {
	struct VbBus* const b = &vb->s.bus;
	if (!b->stores && b->refresh >= now && vb->s.cpu.chcw & 2) {
		// Nothing else wants it, as most times
		int32_t start = b->free > now ? b->free : now;
		if (__builtin_expect(start >= b->refresh, 0)) {
			start += BUS_REFRESH_CLOCKS;
			b->refresh += BUS_REFRESH;
		}
		return b->free = start + clocks;
	}
	busTo(vb, now, false);
	while (b->stores) {
		busNext(vb, INT32_MAX, false, false);
	}
	int32_t start = b->free > now ? b->free : now;
	if (start >= b->refresh) {
		start += BUS_REFRESH_CLOCKS;
		b->refresh += BUS_REFRESH;
	}
	return b->free = start + clocks;
}

static inline void busLoad(struct Vb* vb, struct V810* c, uint32_t a, unsigned size) {
	const struct VbBus* const b = &vb->s.bus;
	bool const row = b->op >= 0x30 && b->op <= 0x33 && b->before >= 0x30 && b->before <= 0x33;
	c->clock = busTake(vb, c->clock, busClocks(vb, a, false) << (size == 4)) + (row ? 0 : BUS_AFTER_LOAD);
}

static inline void busStore(struct Vb* vb, struct V810* c, uint32_t a, unsigned size) {
	struct VbBus* const b = &vb->s.bus;
	vb->wait.stored = true;
	if (b->stores || b->refresh < c->clock || !(c->chcw & 2)) {
		busTo(vb, c->clock, false);
	}
	while (b->stores + (b->storeEnd > c->clock) >= 2) {
		if (b->storeEnd > c->clock) {
			c->clock = b->storeEnd;
			busTo(vb, c->clock, false);
		} else {
			busNext(vb, INT32_MAX, !(c->chcw & 2), false);
		}
	}
	b->stored[b->stores] = c->clock + BUS_STORE_WAIT;
	b->storeClocks[b->stores++] = (uint8_t) (busClocks(vb, a, true) << (size == 4));
	c->clock++;
}

// A word of program that the cache hasn't: the clocks it takes
static inline int32_t busMiss(struct Vb* vb, const struct V810* c, uint32_t a) {
	return busTake(vb, c->clock, 2 * busClocks(vb, a, false)) - c->clock;
}

// The same for the recompiler, or -1 with nothing done if it's over so many
static inline int32_t busMissed(struct Vb* vb, uint32_t a, int32_t most) {
	struct VbBus const kept = vb->s.bus;
	int32_t const clocks = busMiss(vb, &vb->s.cpu, a);
	if (clocks > most) {
		vb->s.bus = kept;
		return -1;
	}
	return clocks;
}

// busTo with the cache off and no store waiting: only refreshes and program fetched ahead
static inline void busAhead(struct Vb* vb, int32_t now) {
	struct VbBus* const b = &vb->s.bus;
	while (b->free < now) {
		int32_t const refresh = b->refresh > b->free ? b->refresh : b->free;
		int32_t const fetch = b->queue + 4 > BUS_QUEUE ? INT32_MAX : b->spaceAt > b->free ? b->spaceAt : b->free;
		if ((refresh < fetch ? refresh : fetch) >= now) {
			return;
		}
		if (__builtin_expect(refresh <= fetch, 0)) {
			b->free = refresh + BUS_REFRESH_CLOCKS;
			b->refresh += BUS_REFRESH;
			continue;
		}
		uint32_t const a = b->next + b->queue;
		b->free = b->readyAt = fetch + 2 * busClocks(vb, a, false);
		b->arriving = (uint8_t) (4 - (a & 2));
		b->queue += b->arriving;
	}
}

// The next halfword of program with the cache off
static inline void busProgram(struct Vb* vb, struct V810* c, uint32_t a) {
	struct VbBus* const b = &vb->s.bus;
	int32_t const now = c->clock, soon = b->refresh - 2 * 8;
	if (__builtin_expect(!b->stores && a == b->next && soon > now && soon > b->free && (a & 0x07FFFFF0) >= 0x07000000 &&
		(a & 0x00FFFFF0) != 0x00FFFFF0, 1)) {
		// The next of a program in ROM, with no store or refresh in the way: the same as below, but for those
		int32_t const clocks = 2 * (4 - (vb->s.ports.wcr & 1));
		int32_t free = b->free, readyAt = b->readyAt;
		uint32_t queue = b->queue, arriving = b->arriving;
		while (queue + 4 <= BUS_QUEUE) {
			int32_t const fetch = b->spaceAt > free ? b->spaceAt : free;
			if (fetch >= now && queue) {
				break;
			}
			free = readyAt = fetch + clocks;
			arriving = 4 - ((a + queue) & 2);
			queue += arriving;
			if (fetch >= now) {
				break;
			}
		}
		int32_t clock = now;
		if (readyAt > now && queue - arriving < 2) {
			clock = c->clock = readyAt;
		}
		b->free = free;
		b->readyAt = readyAt;
		b->arriving = (uint8_t) (readyAt > clock ? arriving : 0);
		if (queue + 4 > BUS_QUEUE) {
			b->spaceAt = clock;
		}
		b->queue = (uint8_t) (queue - 2);
		b->next = a + 2;
		return;
	}
	if (b->stores) {
		busTo(vb, c->clock, false);
	} else {
		busAhead(vb, c->clock);
	}
	if (a != b->next) {
		b->next = a;
		b->queue = b->arriving = 0;
		b->spaceAt = c->clock;
	}
	while (!b->queue) {
		busNext(vb, INT32_MAX, true, false);
	}
	if (b->readyAt > c->clock && b->queue - b->arriving < 2) {
		c->clock = b->readyAt;
	}
	b->arriving = b->readyAt > c->clock ? b->arriving : 0;
	if (b->queue + 4 > BUS_QUEUE) {
		b->spaceAt = c->clock;
	}
	b->queue -= 2;
	b->next += 2;
}

// Whether an instruction uses the register that the one before it loaded
static inline bool busUses(uint32_t op, unsigned loaded) {
	// The opcodes that read their first register, and their second
	static const uint64_t first = UINT64_C(0xFFBBF3000000FFFF), second = UINT64_C(0x4400000010BA7FBE);
	unsigned const n = op >> 10 & 63;
	return loaded && ((first >> n & 1 && (op & 31) == loaded) || (second >> n & 1 && (op >> 5 & 31) == loaded));
}

// The register it loads, or 0
static inline uint8_t busLoads(uint32_t op) {
	unsigned const n = op >> 10 & 63;
	return n >= 0x30 && (n & 3) != 2 && !(n & 4) ? op >> 5 & 31 : 0;
}

// Whether it's a branch that waits for the flags of the one before it. BR and the branch that's never taken ask nothing
// of them, so they don't.
static inline bool busFlags(uint32_t op, unsigned before) {
	// What sets the flags: the arithmetic, logic and shifts, and the last kind's floating point
	static const uint64_t flags = UINT64_C(0x4400720000BAFFBE);
	unsigned const n = op >> 10 & 63;
	return n >= 0x20 && n < 0x28 && (op >> 9 & 7) != 5 && (flags >> before & 1);
}

static inline void busBegin(struct Vb* vb, struct V810* c, uint32_t op) {
	struct VbBus* const b = &vb->s.bus;
	if (b->loaded && busUses(op, b->loaded)) {
		c->clock += BUS_LOADED;
	}
	b->loaded = busLoads(op);
	b->before = b->op;
	b->op = (uint8_t) (op >> 10);
	if (busFlags(op, b->before)) {
		c->clock += BUS_FLAGS;
	}
}

// What an instruction leaves for the next one, for the recompiler: its opcode, and above it the register it loaded.
// Only these differences come of it.
enum { BUS_ALIKE, BUS_ROW, BUS_USES_ROW, BUS_WAITS_FLAGS, BUS_USES };

static inline uint32_t busAfter(uint32_t op) {
	return (op >> 10 & 63) | (uint32_t) busLoads(op) << 8;
}

static inline unsigned busVariant(uint32_t before, uint32_t op) {
	unsigned const was = before & 63, n = op >> 10 & 63;
	bool const row = was >= 0x30 && was <= 0x33;
	return busUses(op, before >> 8) ? row ? BUS_USES_ROW : BUS_USES : busFlags(op, was) ? BUS_WAITS_FLAGS :
		row && n >= 0x30 && n <= 0x33 ? BUS_ROW : BUS_ALIKE;
}

static inline unsigned busWaits(uint32_t before, uint32_t op) {
	return (busUses(op, before >> 8) ? BUS_LOADED : 0) + (busFlags(op, before & 63) ? BUS_FLAGS : 0);
}

// Something to have come before that makes that difference to the instruction, always the same
static inline uint32_t busLike(unsigned variant, uint32_t op) {
	uint32_t const used = op & 31 && busUses(op, op & 31) ? op & 31 : op >> 5 & 31;
	return variant == BUS_ROW ? 0x30 : variant == BUS_USES_ROW ? 0x30 | used << 8 : variant == BUS_USES ? 0x38 | used << 8 :
		variant == BUS_WAITS_FLAGS ? 0x01 : 0;
}

static inline void busSetBefore(struct VbBus* b, uint32_t before) {
	b->op = before & 63;
	b->loaded = (uint8_t) (before >> 8);
	b->before = 0;
}

static inline int32_t busJump(struct Vb* vb, const struct V810* c) {
	struct VbBus* const b = &vb->s.bus;
	if (!(c->chcw & 2)) {
		busTo(vb, c->clock, false);
		b->queue = b->arriving = 0;
		busTo(vb, c->clock + BUS_JUMP, true);
		b->next = 1; // no instruction's address
		b->spaceAt = c->clock;
	}
	return BUS_JUMP;
}

// For the recompiler: a run of program with the cache off, from a on, whose fetches have so many clocks between them, less
// one, in four bits each; bit 60 is for a jump at its end. The clocks it waits, or -1 with nothing done if they're over
// so many.
static inline int32_t busRun(struct Vb* vb, uint32_t a, uint64_t run, int32_t most) {
	enum { SURELY = 480 }; // more than 15 halfwords wait, with two refreshes and two stores before them
	struct VbBus* const b = &vb->s.bus;
	struct V810* const c = &vb->s.cpu;
	int32_t const start = c->clock;
	unsigned const stores = b->stores;
	bool const goesOn = a == b->next, rom = (goesOn || b->free >= start) && (a & 0x07FFFFC0) - 0x07000000 < 0x00FFFFC0;
	// The same run from the same state of the bus, seen from the clock, goes the same way unless a refresh comes: it's kept
	int32_t const free0 = b->free - start, ready0 = b->readyAt - start, space0 = goesOn ? b->spaceAt - start : 0;
	int32_t const store0 = stores ? b->stored[0] - start : 0, store1 = stores > 1 ? b->stored[1] - start : 0;
	bool const keeps = rom && (int8_t) store0 == store0 && (int8_t) store1 == store1 && (int8_t) free0 == free0 && (int8_t) ready0 == ready0 && (int8_t) space0 == space0;
	uint32_t const waiting = !stores ? 0 : stores | (uint32_t) (uint8_t) store0 << 8 | (uint32_t) (uint8_t) store1 << 16 |
		(uint32_t) b->storeClocks[0] << 2 | (stores > 1 ? (uint32_t) b->storeClocks[1] << 24 : 0);
	uint32_t const key = (uint32_t) (uint8_t) free0 | (uint32_t) (uint8_t) ready0 << 8 | (uint32_t) (uint8_t) space0 << 16 |
		(goesOn ? (uint32_t) b->queue << 24 | (uint32_t) b->arriving << 27 : 0) | (a & 2) << 29 | (uint32_t) (vb->s.ports.wcr & 1) << 31;
	struct VbRunKept* const k = &vb->runs[((uint32_t) (run ^ run >> 29) * 0x9E3779B1u ^ (key + waiting * 0xC2B2AE35u) * 0x85EBCA6Bu) >> 22];
	_Static_assert(sizeof vb->runs / sizeof *vb->runs == 1 << 10, "10 bits");
	if (keeps && k->run == run && k->key == key && k->waiting == waiting && b->refresh - start > k->reach) {
		if (k->waited > most) {
			return -1;
		}
		b->free = start + k->free;
		b->readyAt = start + k->readyAt;
		b->spaceAt = start + k->spaceAt;
		b->queue = k->queue;
		b->arriving = k->arriving;
		b->next = run >> 60 & 1 ? 1 : a + k->bytes;
		if (stores > k->stores) {
			b->storeEnd = start + k->storeEnd;
			b->stored[0] = b->stored[1];
			b->storeClocks[0] = b->storeClocks[1];
			b->stores = k->stores;
		}
		return k->waited;
	}
	uint64_t const whole = run;
	uint32_t const from = a;
	int32_t const refreshes = b->refresh;
	bool const jump = run >> 60 & 1;
	run &= (UINT64_C(1) << 60) - 1;
	int32_t clock = start, own = 0;
	struct VbBus kept;
	if (most < SURELY) {
		kept = *b;
	}
	int32_t free = b->free;
	if (rom && !stores) {
		// From ROM, with no store waiting, as busProgram does it until a refresh is near
		int32_t const clocks = 2 * (4 - (vb->s.ports.wcr & 1)), refresh = b->refresh - 2 * 8;
		int32_t readyAt = b->readyAt, spaceAt = goesOn ? b->spaceAt : clock;
		uint32_t queue = goesOn ? b->queue : 0, arriving = goesOn ? b->arriving : 0;
		while (run && refresh > clock && refresh > free) {
			while (queue + 4 <= BUS_QUEUE) {
				int32_t const fetch = spaceAt > free ? spaceAt : free;
				if (fetch >= clock && queue) {
					break;
				}
				free = readyAt = fetch + clocks;
				arriving = 4 - ((a + queue) & 2);
				queue += arriving;
			}
			if (readyAt > clock && queue - arriving < 2) {
				clock = readyAt;
			}
			arriving = readyAt > clock ? arriving : 0;
			spaceAt = queue + 4 > BUS_QUEUE ? clock : spaceAt;
			queue -= 2;
			a += 2;
			int32_t const between = (int32_t) (run & 15) - 1;
			clock += between;
			own += between;
			run >>= 4;
		}
		b->free = free;
		b->readyAt = readyAt;
		b->spaceAt = spaceAt;
		b->queue = (uint8_t) queue;
		b->arriving = (uint8_t) arriving;
		b->next = a;
	}
	c->clock = clock;
	for (; run; run >>= 4, a += 2) {
		busProgram(vb, c, a);
		int32_t const between = (int32_t) (run & 15) - 1;
		c->clock += between;
		own += between;
	}
	int32_t const waited = c->clock - start - own;
	if (waited > most) {
		*b = kept;
		c->clock = start;
		return -1;
	}
	int32_t reach = c->clock;
	if (jump) {
		busJump(vb, c);
		reach += BUS_JUMP;
	}
	reach = b->free > reach ? b->free : reach; // nothing asked for the bus later than that
	if (keeps && b->refresh == refreshes && b->refresh > reach) {
		*k = (struct VbRunKept) { .run = whole, .key = key, .waiting = waiting, .stores = b->stores, .storeEnd = (int16_t) (b->storeEnd - start), .waited = (int16_t) waited, .reach = (int16_t) (reach - start),
			.free = (int16_t) (b->free - start), .readyAt = (int16_t) (b->readyAt - start), .spaceAt = (int16_t) (b->spaceAt - start),
			.queue = b->queue, .arriving = b->arriving, .bytes = (uint8_t) (a - from) };
	}
	c->clock = start;
	return waited;
}

// A time in a new frame. One long gone does nothing more, so it stops at a frame ago: it would come round otherwise.
static inline int32_t busPast(int32_t time) {
	return time < -VB_FRAME ? -VB_FRAME : time;
}

static inline void busFrame(struct VbBus* b) {
	b->free = busPast(b->free - VB_FRAME);
	b->refresh = busPast(b->refresh - VB_FRAME);
	b->stored[0] = busPast(b->stored[0] - VB_FRAME);
	b->stored[1] = busPast(b->stored[1] - VB_FRAME);
	b->storeEnd = busPast(b->storeEnd - VB_FRAME);
	b->readyAt = busPast(b->readyAt - VB_FRAME);
	b->spaceAt = busPast(b->spaceAt - VB_FRAME);
}

static inline void busLoaded(struct VbBus* b) {
	int32_t* const times[] = { &b->free, &b->refresh, &b->stored[0], &b->stored[1], &b->storeEnd, &b->readyAt, &b->spaceAt };
	for (unsigned i = 0; i < sizeof times / sizeof *times; i++) {
		*times[i] = busPast(*times[i] > VB_FRAME ? VB_FRAME : *times[i]);
	}
	b->stores = b->stores > 2 ? 2 : b->stores;
	b->queue = b->queue > BUS_QUEUE ? BUS_QUEUE : b->queue & ~1;
	b->arriving = b->arriving > b->queue ? b->queue : b->arriving;
	b->op &= 63;
	b->loaded &= 31;
	b->before &= 63;
}

#endif
