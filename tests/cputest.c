/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// Programs made at random, run by the instructions alone, by the recompiler and by its operations: after every slice of
// some thousand clocks the whole machine has to be the same. They run from the ROM and from the RAM, where they write
// over themselves, with the cache on or off, with timers, interrupts, exceptions and states loaded on the way. A slice
// starts somewhere in the program, often with other registers, as programs like these soon stop or go round in circles.
//
//     cputest [first seed [how many [slices]]]

#include "vb/vb.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { ROM = 1 << 20, CODE = 1600, WAYS = 3, ENTRIES = 24 };

static struct Vb vb[WAYS];
static const char* const ways[WAYS] = { "0", "1", "2" };
static uint8_t rom[ROM];
static uint8_t ram[VB_WRAM];
static uint32_t seed;

static uint32_t any(void) {
	seed ^= seed << 13;
	seed ^= seed >> 17;
	return seed ^= seed << 5;
}

static unsigned below(unsigned n) {
	return (any() >> 7) % n;
}

static uint8_t* out;

static void half(uint32_t v) {
	*out++ = (uint8_t) v;
	*out++ = (uint8_t) (v >> 8);
}

static void set(unsigned r, uint32_t v) { // MOVHI and MOVEA
	half(0x2F << 10 | r << 5);
	half((v + 0x8000) >> 16);
	half(0x28 << 10 | r << 5 | r);
	half(v);
}

// r20 to r25 point at memory and ports, r26 and r27 at programs
static unsigned to(void) {
	return below(40) ? below(20) : below(32);
}

static uint32_t number(void) {
	static const uint32_t some[] = { 0, 1, 2, 31, 32, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFF, 0x3F800000, 0xC0490FDB, 0x00800000, 0x7F7FFFFF };
	return below(3) ? any() : some[below(sizeof some / sizeof *some)];
}

static void instruction(void) {
	unsigned const kind = below(100), a = below(32), d = to();
	if (kind < 38) {
		static const uint8_t codes[] = { 0, 1, 1, 2, 3, 3, 4, 5, 7, 8, 10, 12, 13, 14, 15, 9, 11 };
		unsigned const n = codes[below(below(4) ? 15 : sizeof codes)];
		half(n << 10 | d << 5 | a);
	} else if (kind < 52) {
		static const uint8_t codes[] = { 0x10, 0x11, 0x11, 0x12, 0x13, 0x13, 0x14, 0x15, 0x17 };
		half((uint32_t) codes[below(sizeof codes)] << 10 | d << 5 | a);
	} else if (kind < 62) {
		static const uint8_t codes[] = { 0x28, 0x29, 0x2C, 0x2D, 0x2E, 0x2F };
		half((uint32_t) codes[below(sizeof codes)] << 10 | d << 5 | a);
		half(any());
	} else if (kind < 80) {
		static const uint8_t codes[] = { 0x30, 0x31, 0x33, 0x33, 0x34, 0x35, 0x37, 0x37, 0x38, 0x39, 0x3B, 0x3C, 0x3D, 0x3F, 0x3A };
		half((uint32_t) codes[below(below(4) ? 8 : sizeof codes)] << 10 | d << 5 | (below(50) ? 20 + below(6) : a));
		half(below(8) ? below(256) & (below(6) ? ~3u : ~0u) : any());
	} else if (kind < 92) {
		int const by = below(3) ? 2 + (int) below(40) : -(int) below(60);
		half(0x8000 | below(16) << 9 | ((uint32_t) by * 2 & 0x1FF));
	} else if (kind < 93) {
		int const by = 4 + (int) below(200);
		half((0x2A + below(2)) << 10);
		half((uint32_t) by & ~1u);
	} else if (kind < 95) {
		half(6 << 10 | (below(2) ? 26 + below(2) : 31));
	} else if (kind < 98) {
		// Floating point and the console's own
		static const uint8_t codes[] = { 0, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12 };
		half(0x3E << 10 | d << 5 | a);
		half((uint32_t) codes[below(sizeof codes)] << 10);
	} else if (kind < 99) {
		static const uint8_t codes[] = { 0x16, 0x1E, 0x1E, 0x1D, 0x1D, 0x18, 0x1F };
		unsigned const n = codes[below(sizeof codes)];
		half(n << 10 | d << 5 | (n == 0x1D ? below(8) : a));
	} else {
		unsigned const which = below(12);
		if (which < 4) {
			half(0x1C << 10 | a << 5 | (which < 1 ? 24 : which < 2 ? 25 : 5));
		} else if (which < 6) {
			half(any());
		} else {
			// The registers have something to work with again
			set(below(20), number());
		}
	}
}

static void program(uint8_t* at, unsigned size) {
	out = at;
	while (out < at + size - 16) {
		instruction();
	}
	while (out < at + size - 2) {
		half(0);
	}
	half(6 << 10 | (26 + below(2)));
}

static void make(void) {
	for (unsigned n = 0; n < ROM; n += 4) {
		uint32_t const v = any();
		memcpy(rom + n, &v, 4);
	}
	// Its registers, then the program
	out = rom;
	for (unsigned r = 1; r < 20; r++) {
		set(r, number());
	}
	static const uint32_t places[] = { 0x05000000, 0x05000400, 0x05008000, 0x05004000, 0x07010000, 0x00020000, 0x0005F800, 0x02000000 };
	for (unsigned r = 20; r < 26; r++) {
		set(r, places[r < 22 ? r - 20 : below(8)] + (below(3) ? below(64) * 4 : 0));
	}
	set(26, 0x07000200 + below(CODE / 2) * 2);
	set(27, 0x05000000 + below(CODE / 2) * 2);
	set(28, below(4) ? 2 : 0);
	half(0x1C << 10 | 28 << 5 | 24); // the cache
	set(28, 0x02000000);
	set(29, below(2) ? 0x1D : 0); // the timer, with its interrupt
	set(30, below(60));
	half(0x34 << 10 | 30 << 5 | 28);
	half(0x18);
	half(0x34 << 10 | 0 << 5 | 28);
	half(0x1C);
	half(0x34 << 10 | 29 << 5 | 28);
	half(0x20);
	half(0x10 << 10 | 28 << 5);
	half(0x1C << 10 | 28 << 5 | 5); // interrupts are taken
	half(6 << 10 | (26 + below(2)));
	program(rom + 0x200, CODE);
	program(ram, CODE);
	for (unsigned n = CODE; n < VB_WRAM; n += 4) {
		uint32_t const v = number();
		memcpy(ram + (n & ~3u), &v, 4);
	}
	// Interrupts and exceptions: on after the instruction it came to
	for (uint32_t a = ROM - 0x200; a < ROM; a += 16) {
		out = rom + a;
		half(0x1D << 10 | 28 << 5);
		half(0x11 << 10 | 28 << 5 | (a >= ROM - 0x80 && a != ROM - 0x60 ? 2 : 0));
		half(0x1C << 10 | 28 << 5);
		half(0x19 << 10);
	}
	out = rom + ROM - 16;
	set(28, 0x07000000);
	half(6 << 10 | 28);
}

static uint32_t entries[ENTRIES];

// Somewhere to go on from, the same for all
static void restart(void) {
	struct V810 c = vb[0].s.cpu;
	bool const all = below(4);
	for (unsigned r = 1; r < 32 && all; r++) {
		static const uint32_t places[] = { 0x05000000, 0x05000400, 0x05000200, 0x05004000, 0x07000400, 0x00020000, 0x0005F800, 0x02000000 };
		c.r[r] = r < 20 || r > 27 ? number() : r < 26 ? places[r < 23 ? r - 20 : below(8)] + below(64) * 4 : r == 26 ? 0x07000200 + below(CODE / 2) * 2 : 0x05000000 + below(CODE / 2) * 2;
	}
	// Where a JMP may go: to a program, sometimes by an address with other top bits, or nowhere
	static const uint32_t odd[] = { 0, 0x80000000, 0x90000000, 0x10000000, 0x20000000, 0xA0000000, 0x08000000 };
	c.r[31] = below(12) ? entries[below(ENTRIES)] ^ (below(4) ? 0 : odd[below(7)]) : odd[below(7)];
	c.r[26] = below(6) ? c.r[26] : entries[below(ENTRIES)] ^ odd[below(7)];
	c.pc = entries[below(ENTRIES)];
	c.psw = below(16) | (below(3) ? 0 : V810_ID) | (below(12) ? 0 : V810_EP) | below(4) << 16;
	c.chcw = below(6) ? 2 : 0;
	c.adtre = below(8) ? 0 : entries[below(ENTRIES)] + 4;
	c.psw |= below(20) ? 0 : V810_AE;
	c.halted = c.dead = c.nmi = false;
	if (!below(3)) {
		// Words that the cache hasn't, which are a block's ways out too
		for (unsigned n = 0; n < 128; n++) {
			c.tag[n] = below(3) ? 0 : c.tag[n];
		}
	}
	c.clock = VB_FRAME - (below(2) ? 1000 + (int32_t) below(6000) : 40 + (int32_t) below(400)); // (short ones end near a block's ways out)
	for (int w = 0; w < WAYS; w++) {
		vb[w].s.cpu = c;
	}
}

int main(int argc, char** argv) {
	uint32_t const first = argc > 1 ? (uint32_t) atoi(argv[1]) : 1;
	int const many = argc > 2 ? atoi(argv[2]) : 100, slices = argc > 3 ? atoi(argv[3]) : 300;
	int bad = 0;
	static struct VbState kept;
	for (uint32_t s = first; s < first + (uint32_t) many; s++) {
		seed = s * 2654435761u + 1;
		make();
		for (int w = 0; w < WAYS; w++) {
			const char* why = "";
			setenv("ARQ_VB_JIT", ways[w], 1);
			if (!vbLoad(&vb[w], rom, ROM, &why)) {
				printf("it didn't load: %s\n", why);
				return 2;
			}
			if (w && !vb[w].jit) {
				printf("no blocks here\n");
				return 2;
			}
			memcpy(vb[w].s.wram, ram, VB_WRAM);
		}
		for (int n = 0; n < ENTRIES; n++) {
			entries[n] = (n & 1 ? 0x05000000 : 0x07000200) + below(CODE / 2) * 2;
		}
		for (int i = 0; i < slices; i++) {
			uint16_t const pad = (uint16_t) any();
			if (i) {
				restart();
			}
			if (i % 40 == 20) {
				kept = vb[0].s;
			} else if (i % 40 == 39) {
				for (int w = 0; w < WAYS; w++) {
					vb[w].s = kept;
					vbLoaded(&vb[w]);
				}
			}
			bool same = true;
			uint32_t const from = vb[0].s.cpu.pc;
			for (int w = 0; w < WAYS; w++) {
				vbRun(&vb[w], pad);
				if (w && memcmp(&vb[0].s, &vb[w].s, sizeof kept)) {
					printf("seed %u slice %d from %08X, %s: at %08X, exactly %08X; psw %X and %X, clock %d and %d;", s, i, from, w == 1 ? "recompiler" : "operations",
						vb[w].s.cpu.pc, vb[0].s.cpu.pc, vb[w].s.cpu.psw, vb[0].s.cpu.psw, vb[w].s.cpu.clock, vb[0].s.cpu.clock);
					for (int r = 0; r < 32; r++) {
						if (vb[w].s.cpu.r[r] != vb[0].s.cpu.r[r]) {
							printf(" r%d %X and %X", r, vb[w].s.cpu.r[r], vb[0].s.cpu.r[r]);
						}
					}
					printf("\n");
					same = false;
				}
			}
			if (!same) {
				bad++;
				break;
			}
		}
	}
	for (int w = 0; w < WAYS; w++) {
		vbFree(&vb[w]);
	}
	printf("%d programs, %d differ\n", many, bad);
	return bad != 0;
}
