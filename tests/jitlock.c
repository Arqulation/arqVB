/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// Runs a game twice, with the recompiler and by the instructions alone, and compares the whole machine after every frame.
// jitlock game.vb [frames]

#include "vb/vb.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void vbJitFree(struct Vb*);

static struct Vb fast, exact;
static uint8_t rom[16 << 20];

int main(int argc, char** argv) {
	FILE* const f = argc > 1 ? fopen(argv[1], "rb") : NULL;
	if (!f) {
		printf("jitlock game.vb [frames]\n");
		return 2;
	}
	size_t const size = fread(rom, 1, sizeof rom, f);
	fclose(f);
	int const frames = argc > 2 ? atoi(argv[2]) : 1500;
	const char* why = "";
	// The exact one first: a program has one recompiler at a time, the last one made
	if (!vbLoad(&exact, rom, size, &why)) {
		printf("it didn't load: %s\n", why);
		return 2;
	}
	vbJitFree(&exact);
	if (!vbLoad(&fast, rom, size, &why)) {
		printf("it didn't load: %s\n", why);
		return 2;
	}
	if (!fast.jit) {
		printf("no recompiler here\n");
		return 2;
	}
	for (int i = 0; i < frames; i++) {
		uint16_t const pad = i < 200 || i % 50 > 6 ? 0 : i % 100 < 50 ? VB_PAD_START : VB_PAD_A;
		vbRun(&fast, pad);
		vbRun(&exact, pad);
		if (memcmp(&fast.s, &exact.s, sizeof fast.s) || memcmp(fast.picture, exact.picture, sizeof fast.picture) ||
			fast.samples != exact.samples || memcmp(fast.sound, exact.sound, sizeof fast.sound)) {
			printf("frame %d differs: at %08X, exactly %08X\n", i, fast.s.cpu.pc, exact.s.cpu.pc);
			return 1;
		}
	}
	printf("%d frames the same\n", frames);
	return 0;
}
