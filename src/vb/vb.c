/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "vb/vb.h"

#include <stdlib.h>
#include <string.h>

// The memory map. The processor puts 27 bits of an address out, and the upper three of them pick an area:
// 0 the VIP, 1 the VSU, 2 the ports, 4 the expansion port, 5 the RAM, 6 the cartridge's RAM, 7 its ROM. Each
// repeats through its 16 MB. A place with nothing there reads 0 and keeps nothing.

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

static inline uint32_t load(struct Vb* vb, uint32_t a, unsigned size) {
	const uint8_t* const p = at(vb, a, false);
	uint32_t v = 0;
	for (unsigned i = 0; p && i < size; i++) {
		v |= (uint32_t) p[i] << 8 * i;
	}
	return v;
}

static inline void store(struct Vb* vb, uint32_t a, uint32_t v, unsigned size) {
	uint8_t* const p = at(vb, a, true);
	for (unsigned i = 0; p && i < size; i++) {
		p[i] = (uint8_t) (v >> 8 * i);
	}
}

// Ports and memory are one space here. No waits yet, for the bus or for programs, and none of the
// Virtual Boy's own instructions (V810_MORE): docs/ROADMAP.md
#define V810_NAME(x) cpu##x
#define V810_BUS struct Vb
#define V810_FETCH(m, c, a) load(m, a, 2)
#define V810_LD8(m, c, a) load(m, a, 1)
#define V810_LD16(m, c, a) load(m, a, 2)
#define V810_LD32(m, c, a) load(m, a, 4)
#define V810_ST8(m, c, a, v) store(m, a, v, 1)
#define V810_ST16(m, c, a, v) store(m, a, v, 2)
#define V810_ST32(m, c, a, v) store(m, a, v, 4)
#define V810_IN8 V810_LD8
#define V810_IN16 V810_LD16
#define V810_IN32 V810_LD32
#define V810_OUT8 V810_ST8
#define V810_OUT16 V810_ST16
#define V810_OUT32 V810_ST32
#define V810_MISS(m, c, a) 0
#include "v810.inc"

uint8_t vbPeek(const struct Vb* vb, uint32_t address) {
	return (uint8_t) load((struct Vb*) vb, address, 1);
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
	s->sampleClock = 0;
	s->pad = VB_PAD_SIGNATURE;
	s->unused = 0;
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
		// Nothing makes an interrupt yet, so a halt lasts
		if (c->halted) {
			c->clock = VB_FRAME;
			break;
		}
		cpuStep(vb, c);
	}
	c->clock -= VB_FRAME;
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
	s->sampleClock %= VB_SAMPLE;
	s->pad = (uint16_t) ((s->pad & ~VB_PAD_BATTERY) | VB_PAD_SIGNATURE);
	s->unused = 0;
}
