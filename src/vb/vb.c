/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "vb/bus.h"

#include <stdlib.h>
#include <string.h>

#include "v810jit.h"
#if V810JIT_HERE && !defined(VB_TRACE)
#define VB_JIT 1
bool vbJitInit(struct Vb*);
void vbJitFree(struct Vb*);
bool vbJitRun(struct Vb*);
void vbJitStepped(struct Vb*, uint32_t from);
void vbJitWritten(struct Vb*, uint32_t address, unsigned size);
void vbJitStateLoaded(struct Vb*);
const uint8_t* vbJitMap(const struct Vb*);
#else
#define VB_JIT 0
#endif

// The memory map. The processor puts 27 bits of an address out, and the upper three of them pick an area:
// 0 the VIP, 1 the VSU, 2 the ports, 4 the expansion port, 5 the RAM, 6 the cartridge's RAM, 7 its ROM. Each
// repeats through its 16 MB. A place with nothing there reads 0 and keeps nothing. (What an unused one reads
// isn't known, but for area 3, which reads 0.)

// Where in the VIP's memory an address is, or -1 for its registers and what isn't there
static inline int32_t vipAt(uint32_t a) {
	a &= 0x7FFFF;
	if (a < VB_VIP) {
		return (int32_t) a;
	}
	// The four tables of characters, one after the other
	return a >= 0x78000 ? (int32_t) ((a & 0x6000) << 2 | 0x6000 | (a & 0x1FFF)) : -1;
}

// The memory at an address, or NULL. Aligned accesses never run past the end of it.
static inline uint8_t* at(struct Vb* vb, uint32_t a, bool write) {
	switch (a >> 24 & 7) {
	case 0: {
		int32_t const v = vipAt(a);
		return v < 0 ? NULL : vb->s.vip + v;
	}
	case 5: return vb->s.wram + (a & (VB_WRAM - 1));
	case 6: return vb->s.sram + (a & (VB_SRAM - 1));
	case 7: return write ? NULL : vb->rom + (a & (vb->romSize - 1));
	default: return NULL;
	}
}

// Ports are bytes four apart, and the VIP's registers are halfwords
static __attribute__((noinline)) uint32_t loadPort(struct Vb* vb, uint32_t a, unsigned size) {
	if ((a >> 24 & 7) == 2) {
		return a & 3 ? 0 : portsRead(vb, a);
	}
	if ((a >> 24 & 7) == 0) {
		uint32_t const v = vipRead(vb, a & ~1u);
		return size == 4 ? v | vipRead(vb, a + 2) << 16 : size == 2 ? v : v >> 8 * (a & 1) & 0xFF;
	}
	return 0;
}

static __attribute__((noinline)) void storePort(struct Vb* vb, uint32_t a, uint32_t v, unsigned size) {
	if ((a >> 24 & 7) == 2) {
		if (!(a & 3)) {
			portsWrite(vb, a, (uint8_t) v);
		}
	} else if ((a >> 24 & 7) == 1) {
		vsuWrite(vb, a, (uint8_t) v);
	} else if ((a >> 24 & 7) == 0) {
		// A byte goes in as a halfword, at an even address with what the processor's register has above it
		vipWrite(vb, a & ~1u, (uint16_t) (size == 1 && (a & 1) ? v << 8 : v));
		if (size == 4) {
			vipWrite(vb, a + 2, (uint16_t) (v >> 16));
		}
	}
}

static inline uint32_t load(struct Vb* vb, uint32_t a, unsigned size) {
	const uint8_t* const p = at(vb, a, false);
	if (__builtin_expect(!p, 0)) {
		return loadPort(vb, a, size);
	}
	uint32_t v = 0;
	for (unsigned i = 0; i < size; i++) {
		v |= (uint32_t) p[i] << 8 * i;
	}
	return v;
}

static inline void store(struct Vb* vb, uint32_t a, uint32_t v, unsigned size) {
	uint8_t* const p = at(vb, a, true);
	if (__builtin_expect(!p, 0)) {
		storePort(vb, a, v, size);
		return;
	}
	for (unsigned i = 0; i < size; i++) {
		p[i] = (uint8_t) (v >> 8 * i);
	}
	if (vb->scenes && !(a >> 24 & 7)) {
		vb->scenes->written = true;
	}
#if VB_JIT
	a &= 0x07FFFFFF;
	if (a >> 24 == 5 && vb->jit && vbJitMap(vb)[(a & (VB_WRAM - 1)) >> V810JIT_PAGE]) {
		vbJitWritten(vb, 0x05000000 | (a & (VB_WRAM - 1)), size);
	}
#endif
}

static inline uint32_t loadClocks(struct Vb* vb, struct V810* c, uint32_t a, unsigned size) {
	busLoad(vb, c, a, size);
	return load(vb, a, size);
}

static inline void storeClocks(struct Vb* vb, struct V810* c, uint32_t a, uint32_t v, unsigned size) {
	busStore(vb, c, a, size);
	store(vb, a, v, size);
}

// The Virtual Boy's own instructions: CLI, SEI, MPYHW, REV, XB and XH
static inline bool more(struct V810* c, uint32_t op, uint32_t low) {
	uint32_t* const reg2 = &c->r[op >> 5 & 31];
	uint32_t const reg1 = c->r[op & 31];
	uint32_t v = *reg2;
	switch (op >> 10) {
	case 0x16:
	case 0x1E:
		c->psw = (c->psw & ~(uint32_t) V810_ID) | (op >> 10 == 0x1E ? V810_ID : 0);
		c->pc += 2;
		c->clock += 12;
		return true;
	case 0x3E:
		break;
	default:
		return false;
	}
	switch (low >> 10) {
	case 0x08:
		v = (v & 0xFFFF0000) | (v << 8 & 0xFF00) | (v >> 8 & 0xFF);
		c->clock += 6;
		break;
	case 0x09:
		v = v >> 16 | v << 16;
		c->clock += 1;
		break;
	case 0x0A:
		v = reg1;
		v = (v >> 1 & 0x55555555) | (v & 0x55555555) << 1;
		v = (v >> 2 & 0x33333333) | (v & 0x33333333) << 2;
		v = (v >> 4 & 0x0F0F0F0F) | (v & 0x0F0F0F0F) << 4;
		v = __builtin_bswap32(v);
		c->clock += 22;
		break;
	case 0x0C:
		v *= (uint32_t) ((int32_t) (reg1 << 15) >> 15);
		c->clock += 9;
		break;
	default:
		return false;
	}
	*reg2 = v;
	c->r[0] = 0;
	c->pc += 4;
	return true;
}

#ifndef VB_TRACE // which is to see every instruction
// Whether the bus is as it was a round ago, seen from the clock. A time that the round left alone is as good if it was
// over by then: it's the same time in every round to come. True too if the round never used the bus.
static inline bool busAgain(const struct VbBus* was, const struct VbBus* b, int32_t clock, int32_t round) {
	if (!memcmp(was, b, sizeof *b)) {
		return true;
	}
	return b->free - was->free == round && b->refresh - was->refresh == round && !b->stores && !was->stores &&
		(b->readyAt - was->readyAt == round || (b->readyAt == was->readyAt && b->readyAt <= clock)) &&
		(b->spaceAt - was->spaceAt == round || (b->spaceAt == was->spaceAt && b->spaceAt <= was->free)) &&
		b->next == was->next && b->queue == was->queue && b->arriving == was->arriving && b->op == was->op &&
		b->before == was->before && b->loaded == was->loaded;
}

// After a branch back. What a program can read only changes when something is due or by its own stores (but
// for the timer and a bit of XPSTTS, and their reads say so as a store does). So if it's back
// with all the processor and the bus has as they were at an earlier branch, and stored nothing between, it does the same
// again until something is due: those rounds are passed over, as many as end before then. A refresh shifts the clocks of
// a round, so it can take many until one is the same; the round kept to compare with is a later one after 64 of
// them, and then after twice as many each time.
static __attribute__((noinline)) void again(struct Vb* vb, struct V810* c, uint32_t from) {
	struct VbWait* const w = &vb->wait;
	struct VbBus* const b = &vb->s.bus;
	if (from != w->from) {
		if (++w->others < 16) {
			return;
		}
		w->from = from;
		w->stored = true;
	}
	w->others = 0;
	if (w->stored || !w->on) {
		w->stored = w->kept = false;
		w->rounds = 0;
		w->most = 12; // short loops that do something else end before they cost a copy
		return;
	}
	// The refresh first, as it's seldom at the same place and quickly looked at
	if (w->kept && (b->refresh - w->bus.refresh == c->clock - w->cpu.clock || b->refresh == w->bus.refresh) &&
		!memcmp(w->cpu.r, c->r, sizeof c->r)) {
		int32_t const was = w->cpu.clock, round = c->clock - was;
		w->cpu.clock = c->clock;
		bool const same = busAgain(&w->bus, b, was, round) && !memcmp(&w->cpu, c, sizeof *c);
		w->cpu.clock = was;
		if (same) {
			int32_t const past = c->clock < vb->limit ? (vb->limit - 1 - c->clock) / round * round : 0;
			c->clock += past;
			if (b->free != w->bus.free) {
				b->free += past;
				b->refresh += past;
				b->readyAt += b->readyAt != w->bus.readyAt ? past : 0;
				b->spaceAt += b->spaceAt != w->bus.spaceAt ? past : 0;
			}
			w->stored = true; // less than a round is left
			return;
		}
	}
	if (++w->rounds >= w->most) {
		w->cpu = *c;
		w->bus = *b;
		w->kept = true;
		w->rounds = 0;
		w->most = w->most < 64 ? 64 : w->most * 2;
	}
}

#define V810_AGAIN again
#endif

// The bus, apart from the instructions' loop. The recompiler takes steps in that too, and copies of the bus in it, which
// the compiler makes or doesn't by how much else is in the file, made it slower
#define APART static __attribute__((noinline))
APART uint32_t loadApart(struct Vb* vb, struct V810* c, uint32_t a, unsigned size) {
	return loadClocks(vb, c, a, size);
}

APART void storeApart(struct Vb* vb, struct V810* c, uint32_t a, uint32_t v, unsigned size) {
	storeClocks(vb, c, a, v, size);
}

APART int32_t jumpApart(struct Vb* vb, const struct V810* c) {
	return busJump(vb, c);
}

// Ports and memory are one space here
#define V810_NAME(x) cpu##x
#define V810_BUS struct Vb
#define V810_OWN_BUS
#define V810_BEGIN busBegin
#define V810_UNCACHED busProgram
#define V810_JUMP_CLOCKS jumpApart
#define V810_SYSTEM_CLOCKS 8 // the scroll's; NEC's tables leave the two out
#define V810_PIR 0x5346      // the scroll's too
#define V810_FETCH(m, c, a) load(m, a, 2)
#define V810_LD8(m, c, a) loadApart(m, c, a, 1)
#define V810_LD16(m, c, a) loadApart(m, c, a, 2)
#define V810_LD32(m, c, a) loadApart(m, c, a, 4)
#define V810_ST8(m, c, a, v) storeApart(m, c, a, v, 1)
#define V810_ST16(m, c, a, v) storeApart(m, c, a, v, 2)
#define V810_ST32(m, c, a, v) storeApart(m, c, a, v, 4)
#define V810_IN8 V810_LD8
#define V810_IN16 V810_LD16
#define V810_IN32 V810_LD32
#define V810_OUT8 V810_ST8
#define V810_OUT16 V810_ST16
#define V810_OUT32 V810_ST32
#define V810_MISS busMiss
#define V810_MORE(m, c, op, low) more(c, op, low)
#define V810_TOLD(m, code, at) busSetBefore(&(m)->s.bus, 0)
#include "v810.inc"

#if VB_JIT
// Programs are where they're found with an address's top five bits all 0 or, for the ROM, all 1. Anywhere else they run
// without the recompiler.
static inline uint32_t programPc(uint32_t key) {
	return key & 0x08000000 ? key | 0xF0000000 : key & 0x0FFFFFFF;
}

static inline const uint8_t* program(const struct Vb* vb, uint32_t a) {
	unsigned const area = a >> 24;
	return area == 7 || area == 0xFF ? vb->rom + (a & (vb->romSize - 1)) :
		area == 5 && a - 0x05000000 < VB_WRAM ? vb->s.wram + (a - 0x05000000) : NULL;
}

static inline uint32_t programSpace(const struct Vb* vb, uint32_t a) {
	return !program(vb, a) ? 0 : a >> 24 == 5 ? VB_WRAM - (a & (VB_WRAM - 1)) : vb->romSize - (a & (vb->romSize - 1));
}

static uint32_t jitLoad(struct Vb* vb, unsigned kind, uint32_t a) {
	struct V810* const c = &vb->s.cpu;
	switch (kind) {
	case V810JIT_S8: return (uint32_t) (int32_t) (int8_t) loadClocks(vb, c, a, 1);
	case V810JIT_S16: return (uint32_t) (int32_t) (int16_t) loadClocks(vb, c, a & ~1u, 2);
	case V810JIT_IN8: return loadClocks(vb, c, a, 1);
	case V810JIT_IN16: return loadClocks(vb, c, a & ~1u, 2);
	default: return loadClocks(vb, c, a & ~3u, 4);
	}
}

static void jitStore(struct Vb* vb, unsigned kind, uint32_t a, uint32_t v) {
	struct V810* const c = &vb->s.cpu;
	switch (kind) {
	case V810JIT_8: case V810JIT_IN8: storeClocks(vb, c, a, v, 1); break;
	case V810JIT_16: case V810JIT_IN16: storeClocks(vb, c, a & ~1u, (uint16_t) v, 2); break;
	default: storeClocks(vb, c, a & ~3u, v, 4); break;
	}
}

// For busLoad, which asks what this instruction is and what the last one was
static inline void jitAccess(struct Vb* vb, unsigned kind, unsigned variant) {
	vb->s.bus.op = kind >= V810JIT_IN8 ? 0x38 : 0x30;
	vb->s.bus.before = variant == BUS_ROW || variant == BUS_USES_ROW ? 0x30 : 0;
}

#define V810JIT_NAME(x) vbJit##x
#define V810JIT_BUS struct Vb
#define V810JIT_ENV "ARQ_VB_JIT"
#define V810JIT_CPU(m) (&(m)->s.cpu)
#define V810JIT_SLOT(m) ((m)->jit)
#define V810JIT_LIMIT(m) ((m)->limit)
#define V810JIT_RAM(m) ((m)->s.wram)
#define V810JIT_RAM_AT 0x05000000u
#define V810JIT_RAM_SIZE VB_WRAM
#define V810JIT_SOURCE program
#define V810JIT_SPACE programSpace
#define V810JIT_PC_OF programPc
#define V810JIT_LOAD jitLoad
#define V810JIT_STORE jitStore
#define V810JIT_STEP(m) cpuStep(m, &(m)->s.cpu)
#define V810JIT_WANTED(m) cpuWanted(&(m)->s.cpu)
#define V810JIT_AGAIN(m, from) again(m, &(m)->s.cpu, from)
#define V810JIT_BEFORE(m) ((m)->s.bus.op | (uint32_t) (m)->s.bus.loaded << 8)
#define V810JIT_SET_BEFORE(m, b) busSetBefore(&(m)->s.bus, b)
#define V810JIT_AFTER busAfter
#define V810JIT_WAITS busWaits
#define V810JIT_VARIANT busVariant
#define V810JIT_LIKE busLike
#define V810JIT_ACCESS jitAccess
#define V810JIT_MISSED busMissed
#define V810JIT_JUMP_CLOCKS BUS_JUMP
#define V810JIT_PROGRAM busRun
#define V810JIT_JUMPED(m) ((void) jumpApart(m, &(m)->s.cpu))
// What busTake does when nothing else wants the bus
#define V810JIT_BUS_AT(field) ((uint32_t) (offsetof(struct VbState, bus.field) - offsetof(struct VbState, cpu)))
#define V810JIT_FREE_AT V810JIT_BUS_AT(free)
#define V810JIT_REFRESH_AT V810JIT_BUS_AT(refresh)
#define V810JIT_STORES_AT V810JIT_BUS_AT(stores)
#define V810JIT_RAM_CLOCKS(size) ((size) == 4 ? 6 : 3)
#define V810JIT_IN_ROW(variant) ((variant) == BUS_ROW || (variant) == BUS_USES_ROW)
#define V810JIT_ROW BUS_ROW
#define V810JIT_AFTER_LOAD(row) ((row) ? 0 : BUS_AFTER_LOAD)
#define half jitHalf // (it has one too)
#include "v810jit.inc"
#undef half
#endif

uint8_t vbPeek(const struct Vb* vb, uint32_t address) {
	return (uint8_t) load((struct Vb*) vb, address, 1);
}

void vbPoke(struct Vb* vb, uint32_t address, uint32_t value, unsigned size) {
	address &= ~(size - 1);
	if (at(vb, address, true)) {
		store(vb, address, value, size);
	}
}

void vbLines(struct Vb* vb) {
	const struct VbPorts* const p = &vb->s.ports;
	const struct VbVip* const v = &vb->s.vipRegs;
	vb->s.cpu.level = v->pending & v->enabled ? LEVEL_VIP : p->linkLine || p->signalLine ? LEVEL_LINK :
		p->timerLine ? LEVEL_TIMER : p->padLine ? LEVEL_PAD : -1;
	int32_t const ports = portsNext(vb), vip = vipNext(vb);
	int32_t const next = ports < vip ? ports : vip;
	vb->limit = next < VB_FRAME ? next : VB_FRAME;
}

bool vbKeepScenes(struct Vb* vb, bool on) {
	if (vb->scenes && !on) {
		for (int i = 0; i < VB_SCENES; i++) {
			for (int n = 0; n < VB_BLOCKS; n++) {
				free(vb->scenes->scene[i].memory[n]);
			}
		}
		free(vb->scenes);
		vb->scenes = NULL;
	} else if (!vb->scenes && on) {
		vb->scenes = calloc(1, sizeof *vb->scenes);
	}
	return !on || vb->scenes;
}

bool vbLoad(struct Vb* vb, const uint8_t* rom, size_t size, const char** why) {
	vbFree(vb);
	if (size < VB_ROM_LEAST || size > VB_ROM_MOST) {
		*why = "its size isn't a cartridge's (16 MB at most)";
		return false;
	}
	size_t whole = VB_ROM_LEAST;
	while (whole < size) {
		whole *= 2;
	}
	vb->rom = malloc(whole);
	if (!vb->rom) {
		*why = "there isn't enough memory";
		return false;
	}
	memcpy(vb->rom, rom, size);
	if (size < whole) {
		// A file cut short: the program is at its start, and the vectors at its end belong at the cartridge's
		enum { VECTORS = 0x220 };
		memset(vb->rom + size, 0xFF, whole - size);
		memcpy(vb->rom + whole - VECTORS, rom + size - VECTORS, VECTORS);
	}
	vb->romSize = (uint32_t) whole;
	memset(vb->s.sram, 0, sizeof vb->s.sram);
	vbReset(vb);
#if VB_JIT
	vbJitInit(vb);
#endif
	return true;
}

void vbFree(struct Vb* vb) {
#if VB_JIT
	vbJitFree(vb);
#endif
	vbKeepScenes(vb, false);
	free(vb->rom);
	vb->rom = NULL;
	vb->romSize = 0;
}

void vbReset(struct Vb* vb) {
	struct VbState* const s = &vb->s;
	cpuReset(&s->cpu);
	s->cpu.clock = 0;
	memset(&s->bus, 0, sizeof s->bus);
	s->bus.refresh = BUS_REFRESH;
	portsReset(vb);
	vipReset(vb);
	vsuReset(vb);
	s->pad = VB_PAD_SIGNATURE;
	rumbleReset(&s->rumble);
	vbLines(vb);
	memset(s->wram, 0, sizeof s->wram);
	memset(s->vip, 0, sizeof s->vip);
	memset(vb->picture, 0, sizeof vb->picture);
	vb->samples = 0;
#if VB_JIT
	vbJitStateLoaded(vb);
#endif
}

void vbRun(struct Vb* vb, uint16_t pad) {
	struct VbState* const s = &vb->s;
	s->pad = (uint16_t) ((pad & ~VB_PAD_BATTERY) | VB_PAD_SIGNATURE);
	struct V810* const c = &s->cpu;
	vb->samples = 0;
	while (c->clock < VB_FRAME) {
		portsRun(vb, c->clock);
		vipRun(vb, c->clock);
		vbLines(vb);
		vb->wait.stored = vb->wait.on = true;
		while (c->clock < vb->limit) {
			if (c->halted && (c->dead || !cpuWanted(c))) {
				c->clock = vb->limit; // nothing happens before then
				break;
			}
#ifdef VB_TRACE
			VB_TRACE(vb);
#endif
#if VB_JIT
			if (vb->jit && vbJitRun(vb)) {
				continue;
			}
#endif
			if (c->level >= 0 && cpuWanted(c)) {
				busSetBefore(&s->bus, 0); // an interrupt's first instruction waits for nothing before it
			}
			uint32_t const from = c->pc;
			cpuStep(vb, c);
			(void) from;
#if VB_JIT
			if (vb->jit) {
				vbJitStepped(vb, from);
			}
#endif
		}
	}
	vb->wait.on = false;
	// What the last instruction ran past, so that every time left is after now
	portsRun(vb, c->clock);
	vipRun(vb, c->clock);
	vsuRun(vb, VB_FRAME);
	busTo(vb, c->clock, false);
	c->clock -= VB_FRAME;
	busFrame(&s->bus);
	// Of what the last instruction left only the difference it makes to the next is kept, so that a state doesn't show
	// whether it was run by the recompiler
	const uint8_t* const next = at(vb, c->pc, false);
	uint32_t const op = next ? half(next) : 0;
	busSetBefore(&s->bus, busLike(busVariant(s->bus.op | (uint32_t) s->bus.loaded << 8, op), op));
	portsFrame(vb);
	vipFrame(vb);
	vsuFrame(vb);
	vbLines(vb);
}

void vbStep(struct Vb* vb) {
	cpuStep(vb, &vb->s.cpu);
}

void vbLoaded(struct Vb* vb) {
	struct VbState* const s = &vb->s;
	cpuLoaded(&s->cpu);
	boolLoaded(&s->cpu.nmi);
	boolLoaded(&s->cpu.halted);
	boolLoaded(&s->cpu.dead);
	boolLoaded(&s->cpu.loaded);
	busLoaded(&s->bus);
	if (s->cpu.clock < 0 || s->cpu.clock >= VB_FRAME) {
		s->cpu.clock = 0;
	}
	portsLoaded(vb);
	vipLoaded(vb);
	vsuLoaded(vb);
	s->pad = (uint16_t) ((s->pad & ~VB_PAD_BATTERY) | VB_PAD_SIGNATURE);
	vbLines(vb);
	if (vb->scenes) {
		// The drawing under way goes on from memory it wasn't begun with
		vb->scenes->written = true;
		vb->scenes->scene[vb->scenes->now].whole = false;
		vb->scenes->scene[vb->scenes->now].memories = 0;
	}
#if VB_JIT
	vbJitStateLoaded(vb);
#endif
}
