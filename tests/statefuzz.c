// arqVB - (c) 2026 Magnominus
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Damaged states: a game's states with some of the machine's bytes changed at random, loaded and run on. Built with
// the sanitizers (docs/ROADMAP.md), any read or write out of bounds stops it. And the undamaged ones, which have to
// run on exactly as the machine they were taken from did.
//
//     statefuzz game.vb [rounds [seed]]

#include "vb/vb.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct Vb vb;
static struct VbState kept, after;

static uint32_t seed = 1;

static uint32_t any(uint32_t below) {
	seed ^= seed << 13;
	seed ^= seed >> 17;
	seed ^= seed << 5;
	return seed % below;
}

// Of everything that came out, to compare one machine with another
static uint64_t sum = UINT64_C(0xCBF29CE484222325);

static void add(const void* data, size_t size) {
	for (size_t i = 0; i < size; i++) {
		sum = (sum ^ ((const uint8_t*) data)[i]) * UINT64_C(0x100000001B3);
	}
}

static void addAll(void) {
	add(&vb.s, sizeof vb.s);
	add(vb.picture, sizeof vb.picture);
	add(vb.sound, vb.samples * sizeof *vb.sound);
}

static uint16_t someButtons(void) {
	return (uint16_t) (any(3) ? 0 : 1u << (2 + any(14)));
}

int main(int argc, char** argv) {
	FILE* const f = argc > 1 ? fopen(argv[1], "rb") : NULL;
	if (!f) {
		printf("statefuzz game.vb [rounds [seed]]\n");
		return 1;
	}
	static uint8_t rom[16 << 20];
	size_t const size = fread(rom, 1, sizeof rom, f);
	fclose(f);
	const char* why = NULL;
	if (!vbLoad(&vb, rom, size, &why)) {
		printf("it didn't load: %s\n", why);
		return 1;
	}
	int const rounds = argc > 2 ? atoi(argv[2]) : 200;
	seed = argc > 3 ? (uint32_t) strtoul(argv[3], NULL, 0) | 1 : 1;
	int differ = 0;
	for (int round = 0; round < rounds; round++) {
		for (int i = 0; i < 5; i++) {
			vbRun(&vb, someButtons());
		}
		kept = vb.s;
		uint16_t const buttons = someButtons();
		vbRun(&vb, buttons);
		vbRun(&vb, 0);
		after = vb.s;
		addAll();
		// As run-ahead and rewind do it
		vb.s = kept;
		vbLoaded(&vb);
		vbRun(&vb, buttons);
		vbRun(&vb, 0);
		if (memcmp(&after, &vb.s, sizeof after)) {
			for (size_t i = 0; i < sizeof after && differ < 3; i++) {
				if (((const uint8_t*) &after)[i] != ((const uint8_t*) &vb.s)[i]) {
					printf("round %d: byte %zu is %02X, not %02X\n", round, i, ((const uint8_t*) &vb.s)[i], ((const uint8_t*) &after)[i]);
				}
			}
			differ++;
		}
		// The registers of every part, now and then the memories
		vb.s = kept;
		size_t const most = any(4) ? offsetof(struct VbState, wram) : sizeof vb.s;
		for (uint32_t n = 1 + any(40); n; n--) {
			((uint8_t*) &vb.s)[any((uint32_t) most)] = (uint8_t) any(256);
		}
		vbLoaded(&vb);
		vbRun(&vb, someButtons());
		vbRun(&vb, someButtons());
		addAll();
		vb.s = after;
		vbLoaded(&vb);
	}
	printf("%d rounds, %d states that didn't run on the same, sum %016llX\n", rounds, differ, (unsigned long long) sum);
	return differ != 0;
}
