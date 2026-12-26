/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "vb/vb.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// vbtest: the machine's parts against what they should do, with no game needed. Exits 1 when one fails.

static unsigned failed;

static void check(bool ok, const char* what) {
	if (!ok) {
		printf("FAIL %s\n", what);
		failed++;
	}
}

static struct Vb vb;

static void cartridge(void) {
	static uint8_t rom[0x20000];
	const char* why = NULL;
	check(!vbLoad(&vb, rom, 0, &why) && why, "an empty file is refused");
	check(!vbLoad(&vb, rom, 0x18000, &why), "a size that isn't a power of two is refused");
	check(!vbLoad(&vb, rom, VB_ROM_LEAST / 2, &why), "too small is refused");
	check(!vbLoad(&vb, rom, (size_t) VB_ROM_MOST * 2, &why), "too large is refused");
	rom[0x1FFFF] = 0x5A;
	check(vbLoad(&vb, rom, sizeof rom, &why) && vb.romSize == sizeof rom && vb.rom[0x1FFFF] == 0x5A, "a cartridge loads");
}

// A program from the reset vector: it stores through the map and halts
static void program(void) {
	enum { MOVHI = 0x2F, MOVEA = 0x28, STB = 0x34, STH = 0x35, STW = 0x37 };
#define TWO(op, r1, r2, low) (op) << 10 | (r2) << 5 | (r1), (uint16_t) (low)
	static const uint16_t code[] = {
		TWO(MOVHI, 0, 2, 0x0500), TWO(MOVEA, 0, 3, 0x1234),
		TWO(STW, 2, 3, 0x10),
		TWO(MOVHI, 0, 4, 0x0D01), TWO(STH, 4, 3, 0x20),  // the RAM again, past 27 bits and 64 KB
		TWO(MOVHI, 0, 5, 0x0600), TWO(STB, 5, 3, 1),
		TWO(MOVHI, 0, 6, 0x0008), TWO(STH, 6, 3, -0x6000), // 7A000: the second table of characters
		TWO(MOVHI, 0, 7, 0x0700), TWO(STW, 7, 3, 0),     // the ROM keeps nothing
		0x1A << 10,
	};
	static const uint16_t reset[] = { TWO(MOVHI, 0, 1, 0x0700), 0x06 << 10 | 1 };
	static uint8_t rom[0x400];
	for (size_t i = 0; i < sizeof code; i++) {
		rom[i] = (uint8_t) (code[i / 2] >> 8 * (i & 1));
	}
	for (size_t i = 0; i < sizeof reset; i++) {
		rom[0x3F0 + i] = (uint8_t) (reset[i / 2] >> 8 * (i & 1));
	}
	const char* why;
	check(vbLoad(&vb, rom, sizeof rom, &why), "the program loads");
	vbRun(&vb, 0);
	check(vb.s.cpu.halted && !vb.s.cpu.dead, "the program gets to its end");
	check(vb.s.wram[0x10] == 0x34 && vb.s.wram[0x11] == 0x12 && !vb.s.wram[0x12], "a word in the RAM");
	check(vb.s.wram[0x20] == 0x34 && vb.s.wram[0x21] == 0x12, "the RAM repeats");
	check(vb.s.sram[1] == 0x34 && !vb.s.sram[2], "a byte in the cartridge's RAM");
	check(vb.s.vip[0xE000] == 0x34 && vbPeek(&vb, 0x7A001) == 0x12, "the characters' second place");
	check(!memcmp(vb.rom, rom, sizeof rom), "the ROM isn't written");
	check(vbPeek(&vb, 0xFFFFFFF0) == rom[0x3F0], "the ROM repeats to the top");
}

static void sound(void) {
	unsigned samples = 0;
	vbReset(&vb);
	for (int i = 0; i < 3; i++) {
		vbRun(&vb, 0);
		check(vb.samples <= VB_SAMPLES_MOST, "a frame's sound fits");
		samples += vb.samples;
	}
	check(samples == 3 * VB_FRAME / VB_SAMPLE && !vb.s.sampleClock, "no sample is lost between frames");
}

static void states(void) {
	vb.s.sampleClock = UINT32_MAX;
	vb.s.pad = 0xFFFF;
	vb.s.cpu.clock = INT32_MIN;
	vbLoaded(&vb);
	check(vb.s.sampleClock < VB_SAMPLE && !vb.s.cpu.clock && !(vb.s.pad & VB_PAD_BATTERY), "a crafted state is brought into range");
	vb.s.sram[5] = 7;
	vb.s.wram[5] = 7;
	vbReset(&vb);
	check(vb.s.sram[5] == 7 && !vb.s.wram[5], "a reset keeps the battery's RAM only");
}

int main(void) {
	cartridge();
	program();
	sound();
	states();
	vbFree(&vb);
	printf(failed ? "%u failed\n" : "all passed\n", failed);
	return failed != 0;
}
