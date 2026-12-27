/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// Two consoles on one link cable, each on a thread of its own: one has the clock and the other waits for it, and each
// byte has to get to the other, the same way every time. Then the Rumble Pack.

#include "vb/parts.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>

enum { FRAMES = 60, WAITING = 256, ROLE = 0x7000 };

static int failed;

static void check(bool good, const char* what) {
	if (!good) {
		printf("FAIL %s\n", what);
		failed++;
	}
}

// The cable: what's on its way to each side, and how far each has got
static struct Side {
	struct ArqCableEvent waiting[WAITING];
	unsigned from, to;
	uint64_t at;
} sides[2];
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t moved = PTHREAD_COND_INITIALIZER;
static bool early; // something was to arrive sooner than it can

static void cableSend(void* context, uint64_t tick, const struct ArqCableEvent* event) {
	struct Side* const other = context == &sides[0] ? &sides[1] : &sides[0];
	pthread_mutex_lock(&lock);
	early |= event->arrive < tick + VB_CABLE_AHEAD;
	other->waiting[other->to++ % WAITING] = *event;
	pthread_mutex_unlock(&lock);
}

static void cableProgress(void* context, uint64_t tick) {
	pthread_mutex_lock(&lock);
	((struct Side*) context)->at = tick;
	pthread_cond_broadcast(&moved);
	pthread_mutex_unlock(&lock);
}

static bool cableReceive(void* context, uint64_t tick, bool listening, struct ArqCableEvent* event) {
	struct Side* const side = context;
	const struct Side* const other = side == &sides[0] ? &sides[1] : &sides[0];
	(void) listening;
	pthread_mutex_lock(&lock);
	while (other->at + VB_CABLE_AHEAD <= tick) {
		pthread_cond_wait(&moved, &lock);
	}
	bool const here = side->from != side->to && side->waiting[side->from % WAITING].arrive <= tick;
	if (here) {
		*event = side->waiting[side->from++ % WAITING];
	}
	pthread_mutex_unlock(&lock);
	return here;
}

static const struct ArqCable cables[2] = {
	{ &sides[0], NULL, cableSend, cableReceive, cableProgress, NULL }, { &sides[1], NULL, cableSend, cableReceive, cableProgress, NULL },
};
static struct Vb consoles[2];

static void* run(void* which) {
	struct Vb* const vb = which;
	for (int i = 0; i < FRAMES; i++) {
		vbRun(vb, 0);
	}
	cableProgress((void*) vb->cable->context, UINT64_MAX / 2);
	return NULL;
}

static uint8_t rom[VB_ROM_LEAST > 0x1000 ? VB_ROM_LEAST : 0x1000];
static uint32_t here;

static void op(uint32_t v) {
	rom[here++] = (uint8_t) v;
	rom[here++] = (uint8_t) (v >> 8);
}

static void op3(unsigned code, unsigned reg1, unsigned reg2, uint32_t immediate) {
	op(code << 10 | reg2 << 5 | reg1);
	op(immediate & 0xFFFF);
}

static void branch(unsigned condition, uint32_t to) {
	op(0x8000 | condition << 9 | ((to - here) & 0x1FF));
}

// Sends 1 byte after another, 3 apart, and keeps what comes back
static void program(void) {
	enum { MOVEA = 0x28, ANDI = 0x2D, MOVHI = 0x2F, LDB = 0x30, STB = 0x34, ADD = 0x11, CMP = 0x13, NOT = 0xA, SAME = 0x2, ALWAYS = 5 };
	op3(MOVHI, 0, 10, 0x0200);
	op3(MOVHI, 0, 11, 0x0500);
	op3(LDB, 11, 13, ROLE);
	op3(LDB, 11, 14, ROLE + 1);
	uint32_t const loop = here;
	op3(STB, 10, 14, 8);            // the byte to send
	op(CMP << 10 | 13 << 5);        // which one is this?
	branch(SAME, here + 18);
	op3(MOVEA, 0, 15, 1000);        // the one with the clock gives the other time to be ready
	op(ADD << 10 | 15 << 5 | 31);
	branch(NOT, here - 2);
	op3(MOVEA, 0, 16, 0x84);
	branch(ALWAYS, here + 6);
	op(0);                          // (never run)
	op3(MOVEA, 0, 16, 0x94);
	op3(STB, 10, 16, 0);            // go
	uint32_t const wait = here;
	op3(LDB, 10, 17, 0);
	op3(ANDI, 17, 17, 2);
	branch(NOT, wait);
	op3(LDB, 10, 18, 12);           // what came
	op3(STB, 11, 18, 0);
	op(ADD << 10 | 11 << 5 | 1);
	op(ADD << 10 | 14 << 5 | 3);
	branch(ALWAYS, loop);
	here = sizeof rom - 16;
	op3(MOVHI, 0, 1, 0x0700);
	op(0x06 << 10 | 1);             // JMP
}

static int swap(uint8_t kept[2][VB_WRAM]) {
	memset(sides, 0, sizeof sides);
	pthread_t threads[2];
	for (int i = 0; i < 2; i++) {
		const char* why;
		check(vbLoad(&consoles[i], rom, sizeof rom, &why), "the program loads");
		vbSetCable(&consoles[i], &cables[i]);
		vbPoke(&consoles[i], 0x05000000 + ROLE, i == 0, 1);
		vbPoke(&consoles[i], 0x05000000 + ROLE + 1, i ? 0x40 : 0x11, 1);
	}
	for (int i = 0; i < 2; i++) {
		pthread_create(&threads[i], NULL, run, &consoles[i]);
	}
	for (int i = 0; i < 2; i++) {
		pthread_join(threads[i], NULL);
		memcpy(kept[i], consoles[i].s.wram, VB_WRAM);
	}
	int n = 0;
	while (n < ROLE && kept[0][n] == (uint8_t) (0x40 + n * 3) && kept[1][n] == (uint8_t) (0x11 + n * 3)) {
		n++;
	}
	return n;
}

static void rumble(void) {
	struct VbRumble* const r = &consoles[0].s.rumble;
	unsigned fast;
	rumbleReset(r);
	rumbleByte(r, 14);
	check(vbRumble(&consoles[0], &fast) == 0xFFFF && !fast, "a strong buzz");
	int frames = 0;
	for (; r->left; frames++) {
		rumbleFrame(r);
	}
	check(frames == 25, "how long it is");
	// A chain of two, the second twice, at a higher speed
	static const uint8_t chain[] = { 0xB0, 2, 1, 49, 0xFF, 0xB1, 2, 1, 2, 0xFF, 0x92, 0x82 };
	for (unsigned i = 0; i < sizeof chain; i++) {
		rumbleByte(r, chain[i]);
	}
	for (frames = 0; r->left; frames++) {
		unsigned const strong = vbRumble(&consoles[0], &fast);
		check(strong == (frames < 2 ? 0xFFFF : 60 * 0xFFFF / 100) && fast == strong, "a chain's strength");
		rumbleFrame(r);
	}
	check(frames == 22, "how long a chain is");
	rumbleByte(r, 0x7C);
	check(r->left && r->chain == 3, "the last again");
	rumbleByte(r, 0);
	check(!r->left && !r->chain, "stopped");
	srand(1);
	for (int i = 0; i < 1000000; i++) {
		rumbleByte(r, (uint8_t) (rand() >> 8));
		if (!(i & 7)) {
			rumbleFrame(r);
		}
		if (!(i & 1023)) {
			for (unsigned k = 0; k < sizeof *r; k++) {
				((uint8_t*) r)[k] = (uint8_t) (rand() >> 8);
			}
			rumbleLoaded(r);
		}
	}
}

int main(void) {
	setenv("ARQ_VB_JIT", "0", 1); // there's one recompiler to a process
	static uint8_t first[2][VB_WRAM], second[2][VB_WRAM];
	program();
	int const n = swap(first), again = swap(second);
	printf("%d bytes each way\n", n);
	check(n > 1000, "bytes get across");
	check(!early, "nothing is sent to arrive too soon");
	check(n == again && !memcmp(first, second, sizeof first), "the same every time");
	rumble();
	printf(failed ? "%d failed\n" : "all passed\n", failed);
	return failed != 0;
}
