/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "vb/parts.h"

#include <stdlib.h>
#include <string.h>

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

// The clocks an access of a halfword waits. The cartridge's ROM and expansion port have 2, or 1 when the wait
// controller says so. The VIP's reads were measured at 5 more than the RAM's; the RAM's own aren't known, and
// taken as none (docs/ROADMAP.md).
static inline int32_t waits(const struct Vb* vb, uint32_t a) {
	unsigned const area = a >> 24 & 7;
	return area == 7 ? 2 - (vb->s.ports.wcr & 1) : area == 4 ? 2 - (vb->s.ports.wcr >> 1 & 1) : 0;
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
	} else if ((a >> 24 & 7) == 0) {
		// A byte goes in as a halfword (at an even address with what the register has above it, which
		// isn't given here)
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
}

static inline uint32_t loadWaits(struct Vb* vb, struct V810* c, uint32_t a, unsigned size) {
	c->clock += ((a >> 24 & 7) ? waits(vb, a) : 5) << (size == 4);
	return load(vb, a, size);
}

static inline void storeWaits(struct Vb* vb, struct V810* c, uint32_t a, uint32_t v, unsigned size) {
	c->clock += waits(vb, a) << (size == 4);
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

// Ports and memory are one space here. A word of program is two halfwords, each a bus cycle of 2 clocks and
// its waits.
#define V810_NAME(x) cpu##x
#define V810_BUS struct Vb
#define V810_BUS16
#define V810_FETCH(m, c, a) load(m, a, 2)
#define V810_LD8(m, c, a) loadWaits(m, c, a, 1)
#define V810_LD16(m, c, a) loadWaits(m, c, a, 2)
#define V810_LD32(m, c, a) loadWaits(m, c, a, 4)
#define V810_ST8(m, c, a, v) storeWaits(m, c, a, v, 1)
#define V810_ST16(m, c, a, v) storeWaits(m, c, a, v, 2)
#define V810_ST32(m, c, a, v) storeWaits(m, c, a, v, 4)
#define V810_IN8 V810_LD8
#define V810_IN16 V810_LD16
#define V810_IN32 V810_LD32
#define V810_OUT8 V810_ST8
#define V810_OUT16 V810_ST16
#define V810_OUT32 V810_ST32
#define V810_MISS(m, c, a) (4 + 2 * waits(m, a))
#define V810_MORE(m, c, op, low) more(c, op, low)
#include "v810.inc"

uint8_t vbPeek(const struct Vb* vb, uint32_t address) {
	return (uint8_t) load((struct Vb*) vb, address, 1);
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

bool vbLoad(struct Vb* vb, const uint8_t* rom, size_t size, const char** why) {
	vbFree(vb);
	// The vectors are at the end of the 16 MB, so where a file of another size would sit isn't known
	if (size < VB_ROM_LEAST || size > VB_ROM_MOST || (size & (size - 1))) {
		*why = "its size isn't a cartridge's (a power of two, 16 MB at most)";
		return false;
	}
	vb->rom = malloc(size);
	if (!vb->rom) {
		*why = "there isn't enough memory";
		return false;
	}
	memcpy(vb->rom, rom, size);
	vb->romSize = (uint32_t) size;
	memset(vb->s.sram, 0, sizeof vb->s.sram);
	vbReset(vb);
	return true;
}

void vbFree(struct Vb* vb) {
	free(vb->rom);
	vb->rom = NULL;
	vb->romSize = 0;
}

void vbReset(struct Vb* vb) {
	struct VbState* const s = &vb->s;
	cpuReset(&s->cpu);
	s->cpu.clock = 0;
	portsReset(vb);
	vipReset(vb);
	s->sampleClock = 0;
	s->pad = VB_PAD_SIGNATURE;
	s->unused = 0;
	vbLines(vb);
	memset(s->wram, 0, sizeof s->wram);
	memset(s->vip, 0, sizeof s->vip);
	memset(vb->picture, 0, sizeof vb->picture);
	vb->samples = 0;
}

void vbRun(struct Vb* vb, uint16_t pad) {
	struct VbState* const s = &vb->s;
	s->pad = (uint16_t) ((pad & ~VB_PAD_BATTERY) | VB_PAD_SIGNATURE);
	struct V810* const c = &s->cpu;
	while (c->clock < VB_FRAME) {
		portsRun(vb, c->clock);
		vipRun(vb, c->clock);
		vbLines(vb);
		while (c->clock < vb->limit) {
			if (c->halted && (c->dead || !cpuWanted(c))) {
				c->clock = vb->limit; // nothing happens before then
				break;
			}
#ifdef VB_TRACE
			VB_TRACE(vb);
#endif
			cpuStep(vb, c);
		}
	}
	// What the last instruction ran past, so that every time left is after now
	portsRun(vb, c->clock);
	vipRun(vb, c->clock);
	c->clock -= VB_FRAME;
	portsFrame(vb);
	vipFrame(vb);
	vbLines(vb);
	uint32_t const clocks = s->sampleClock + VB_FRAME;
	vb->samples = clocks / VB_SAMPLE;
	s->sampleClock = clocks % VB_SAMPLE;
	memset(vb->sound, 0, vb->samples * sizeof *vb->sound);
}

void vbLoaded(struct Vb* vb) {
	struct VbState* const s = &vb->s;
	cpuLoaded(&s->cpu);
	if (s->cpu.clock < 0 || s->cpu.clock >= VB_FRAME) {
		s->cpu.clock = 0;
	}
	portsLoaded(vb);
	vipLoaded(vb);
	s->sampleClock %= VB_SAMPLE;
	s->pad = (uint16_t) ((s->pad & ~VB_PAD_BATTERY) | VB_PAD_SIGNATURE);
	s->unused = 0;
	vbLines(vb);
}
