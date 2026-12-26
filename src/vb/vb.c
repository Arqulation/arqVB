/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "vb/vb.h"

#include <stdlib.h>
#include <string.h>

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
	uint32_t const clocks = s->sampleClock + VB_FRAME;
	vb->samples = clocks / VB_SAMPLE;
	s->sampleClock = clocks % VB_SAMPLE;
	memset(vb->sound, 0, vb->samples * sizeof *vb->sound);
}

void vbLoaded(struct Vb* vb) {
	struct VbState* const s = &vb->s;
	s->sampleClock %= VB_SAMPLE;
	s->pad = (uint16_t) ((s->pad & ~VB_PAD_BATTERY) | VB_PAD_SIGNATURE);
	s->unused = 0;
}
