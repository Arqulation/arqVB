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

static void sound(void) {
	unsigned samples = 0;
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
	vbLoaded(&vb);
	check(vb.s.sampleClock < VB_SAMPLE && !(vb.s.pad & VB_PAD_BATTERY), "a crafted state is brought into range");
	vb.s.sram[5] = 7;
	vb.s.wram[5] = 7;
	vbReset(&vb);
	check(vb.s.sram[5] == 7 && !vb.s.wram[5], "a reset keeps the battery's RAM only");
}

int main(void) {
	cartridge();
	sound();
	states();
	vbFree(&vb);
	printf(failed ? "%u failed\n" : "all passed\n", failed);
	return failed != 0;
}
