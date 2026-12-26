// arqVB - (c) 2026 Magnominus
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Clocks a loop takes here, next to what a console was measured to take. The loops and figures are those of
// a test by enthusi (virtual-boy.com, September 2021): 65536 times round, displays off, and ROM on its slower setting:
// the test means to set the faster one, but writes 0.

#include "vb/vb.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

enum { WRAM, VIP, ROM, AREAS };

static const struct {
	const char* name;
	const char* body; // l a read, s a write, a the count's add
	int size;         // 0 a byte, 1 a halfword, 3 a word
	unsigned ticks[2][AREAS]; // of 400 clocks, cache off and on
} loops[] = {
	{ "l b", "la", 0, { { 0x16C1, 0x1998, 0x17A0 }, { 0x7B9, 0xAEB, 0x85C } } },
	{ "l w", "la", 3, { { 0x18E8, 0x1F81, 0x1999 }, { 0x9C0, 0x102A, 0xAF0 } } },
	{ "s b", "sa", 0, { { 0x16C1, 0x17A1, 0x17A1 }, { 0x5C2, 0x5C2, 0x5C2 } } },
	{ "s w", "sa", 3, { { 0x13B0, 0x152F, 0x152F }, { 0x5C2, 0x5C2, 0x5C2 } } },
	{ "lsls b", "lslsa", 0, { { 0x2C85, 0x3333, 0x2F43 }, { 0xE49, 0x158E, 0x1040 } } },
	{ "lsls w", "lslsa", 3, { { 0x2F43, 0x3F04, 0x3483 }, { 0x144B, 0x234E, 0x18D2 } } },
	{ "llss b", "llssa", 0, { { 0x2D36, 0x3501, 0x2FB1 }, { 0xC68, 0x12EE, 0xDA7 } } },
	{ "llss w", "llssa", 3, { { 0x34F6, 0x4444, 0x3A56 }, { 0x1256, 0x2221, 0x17A0 } } },
	{ "llass b", "llass", 0, { { 0x28F6, 0x3030, 0x2AAA }, { 0xB11, 0x12E7, 0xDA7 } } },
	{ "llass w", "llass", 3, { { 0x34F6, 0x4444, 0x3A56 }, { 0x12F6, 0x229D, 0x182F } } },
	{ "lllsss b", "lllsssa", 0, { { 0x3BBB, 0x4759, 0x3F6E }, { 0x1110, 0x1B6D, 0x139B } } },
	{ "lllsss w", "lllsssa", 3, { { 0x428E, 0x5A1C, 0x4A44 }, { 0x1AE1, 0x3275, 0x22B6 } } },
};

static struct Vb vb;
static uint8_t rom[1024];

static void half(unsigned at, unsigned v) {
	rom[at] = (uint8_t) v;
	rom[at + 1] = (uint8_t) (v >> 8);
}

static double clocks(const char* body, int size, uint32_t area, bool cached) {
	enum { TIMES = 1024, FROM = 0x46 }; // where the test's first loop begins in its 8 bytes
	memset(rom, 0, sizeof rom);
	unsigned at = FROM;
	for (const char* p = body; *p; p++) {
		if (*p == 'a') {
			half(at, 0x11u << 10 | 11 << 5 | 31);
			at += 2;
		} else {
			half(at, (*p == 'l' ? 0x38u + (unsigned) size : 0x34u + (unsigned) size) << 10 | 12 << 5 | 10);
			half(at + 2, 0);
			at += 4;
		}
	}
	half(at, 0x20u << 10 | 10 << 9 | ((unsigned) (FROM - (int) at) & 0x1FF));
	at += 2;
	const char* why;
	if (!vbLoad(&vb, rom, sizeof rom, &why)) {
		return 0;
	}
	vb.s.ports.wcr = 0;
	vb.s.cpu.psw = 0x1000; // interrupts off
	vb.s.cpu.pc = 0x07000000 + FROM;
	vb.s.cpu.r[10] = area;
	vb.s.cpu.r[11] = TIMES;
	vb.s.cpu.chcw = cached ? 2 : 0;
	while (vb.s.cpu.pc != 0x07000000 + at) {
		vbStep(&vb);
	}
	return (double) vb.s.cpu.clock / TIMES;
}

int main(void) {
	static const uint32_t areas[AREAS] = { 0x05000000, 0, 0x07000000 };
	printf("ours/console  %20s%16s%16s%19s%16s%16s\n", "cache off: WRAM", "VIP", "ROM", "on: WRAM", "VIP", "ROM");
	double off = 0;
	int n = 0;
	for (size_t i = 0; i < sizeof loops / sizeof *loops; i++) {
		printf("%-14s", loops[i].name);
		for (int cached = 0; cached < 2; cached++) {
			for (int a = 0; a < AREAS; a++) {
				double const ours = clocks(loops[i].body, loops[i].size, areas[a], cached);
				double const real = loops[i].ticks[cached][a] * 400 / 65536.;
				printf("  %6.2f/%6.2f%s", ours, real, a == ROM ? "   " : "");
				off += fabs(ours / real - 1);
				n++;
			}
		}
		printf("\n");
	}
	printf("off by %.1f%% on average\n", 100 * off / n);
}
