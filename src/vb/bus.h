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
};

// The clocks of a halfword
static inline int32_t busClocks(const struct Vb* vb, uint32_t a, bool write) {
	switch (a >> 24 & 7) {
	case 0: return write ? 4 : 8;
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

static inline void busTo(struct Vb* vb, int32_t now, bool wasted) {
	bool const ahead = !(vb->s.cpu.chcw & 2);
	while (vb->s.bus.free < now && busNext(vb, now, ahead, wasted)) {
	}
}

// The bus for some clocks as soon as the stores are done: when it ends
static inline int32_t busTake(struct Vb* vb, int32_t now, int32_t clocks) {
	struct VbBus* const b = &vb->s.bus;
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
	busTo(vb, c->clock, false);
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

// The next halfword of program with the cache off
static inline void busProgram(struct Vb* vb, struct V810* c, uint32_t a) {
	struct VbBus* const b = &vb->s.bus;
	busTo(vb, c->clock, false);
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

static inline void busBegin(struct Vb* vb, struct V810* c, uint32_t op) {
	// What sets the flags: the arithmetic, logic and shifts, and the last kind's floating point
	static const uint64_t flags = UINT64_C(0x4400720000BAFFBE);
	struct VbBus* const b = &vb->s.bus;
	// The opcodes that read their first register, and their second
	static const uint64_t first = UINT64_C(0xFFBBF3000000FFFF), second = UINT64_C(0x4400000010BA7FBE);
	if (b->loaded) {
		unsigned const n = op >> 10 & 63;
		if ((first >> n & 1 && (op & 31) == b->loaded) || (second >> n & 1 && (op >> 5 & 31) == b->loaded)) {
			c->clock += BUS_LOADED;
		}
		b->loaded = 0;
	}
	if ((op >> 10 & 63) >= 0x30 && (op >> 10 & 3) != 2 && !(op >> 10 & 4)) {
		b->loaded = op >> 5 & 31;
	}
	b->before = b->op;
	b->op = (uint8_t) (op >> 10);
	// BR and the branch that's never taken ask nothing of the flags, so they don't wait
	if (b->op >= 0x20 && b->op < 0x28 && (op >> 9 & 7) != 5 && (flags >> b->before & 1)) {
		c->clock += BUS_FLAGS;
	}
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
