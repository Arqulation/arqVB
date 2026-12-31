/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "vb/bus.h"
#include "vb/parts.h"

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
	rom[0x17FF0] = 0x77;
	check(vbLoad(&vb, rom, 0x18000, &why) && vb.romSize == 0x20000 && vbPeek(&vb, 0xFFFFFFF0) == 0x77 && vbPeek(&vb, 0x07017FF0) == 0x77,
		"a file cut short has its end at the cartridge's end too");
	rom[0x17FF0] = 0;
	check(!vbLoad(&vb, rom, VB_ROM_LEAST / 2, &why), "too small is refused");
	check(!vbLoad(&vb, rom, (size_t) VB_ROM_MOST * 2, &why), "too large is refused");
	rom[0x1FFFF] = 0x5A;
	check(vbLoad(&vb, rom, sizeof rom, &why) && vb.romSize == sizeof rom && vb.rom[0x1FFFF] == 0x5A, "a cartridge loads");
}

// Runs one instruction, put in the RAM
static void instruction(uint32_t first, uint32_t second) {
	uint16_t const code[3] = { (uint16_t) first, (uint16_t) second, 0x1A << 10 };
	memcpy(vb.s.wram, code, sizeof code);
	vb.s.cpu.pc = 0x05000000;
	vb.s.cpu.clock = 0;
	vb.s.cpu.halted = false;
	vbRun(&vb, 0);
}

static void extras(void) {
	uint32_t* const r = vb.s.cpu.r;
	vbReset(&vb);
	vb.s.cpu.psw = V810_CY | V810_ID;
	r[1] = 0x1FFFF; // -1 in 17 bits
	r[2] = 7;
	instruction(0x3E << 10 | 2 << 5 | 1, 0x0C << 10);
	check(r[2] == (uint32_t) -7, "MPYHW takes 17 bits with their sign");
	r[1] = 0x80000006;
	instruction(0x3E << 10 | 2 << 5 | 1, 0x0A << 10);
	check(r[2] == 0x60000001, "REV");
	r[2] = 0x11223344;
	instruction(0x3E << 10 | 2 << 5, 0x08 << 10);
	check(r[2] == 0x11224433, "XB");
	instruction(0x3E << 10 | 2 << 5, 0x09 << 10);
	check(r[2] == 0x44331122, "XH");
	check(vb.s.cpu.psw == (V810_CY | V810_ID), "they leave the flags");
	instruction(0x16 << 10, 0x1A << 10);
	check(!(vb.s.cpu.psw & V810_ID), "CLI");
	instruction(0x1E << 10, 0x1A << 10);
	check(vb.s.cpu.psw & V810_ID, "SEI");
	instruction(0x1D << 10 | 2 << 5 | 6, 0x1A << 10);
	check(r[2] == 0x5346, "the processor's number (PIR) is the Virtual Boy's");
}

static uint32_t port(uint32_t a) {
	return portsRead(&vb, 0x02000000 | a);
}

static void setPort(uint32_t a, uint8_t v) {
	portsWrite(&vb, 0x02000000 | a, v);
}

static void timer(void) {
	vbReset(&vb);
	check(port(0x18) == 0xFF && port(0x1C) == 0xFF && port(0x20) == 0xE4, "the timer after a reset");
	setPort(0x18, 3);
	setPort(0x1C, 0);
	setPort(0x20, 0x19); // on, 20 us, with its interrupt
	portsRun(&vb, 3 * 400 - 1);
	check(port(0x18) == 1 && !vb.s.ports.timerLine, "two ticks of 20 us");
	portsRun(&vb, 3 * 400);
	check(!port(0x18) && vb.s.ports.timerLine && (port(0x20) & 2), "the third gets to 0");
	setPort(0x20, 0x1D);
	check(port(0x20) & 2, "0 can't be cleared while it's there");
	portsRun(&vb, 4 * 400);
	check(port(0x18) == 3, "then it's filled again");
	setPort(0x20, 0x1D);
	check(!(port(0x20) & 2) && !vb.s.ports.timerLine, "and can be");
	vbReset(&vb);
	setPort(0x18, 2);
	setPort(0x20, 0x01);
	portsRun(&vb, 1999);
	check(port(0x18) == 2, "a slow tick isn't there before 100 us");
	portsRun(&vb, 2000);
	check(port(0x18) == 1, "and is then");
}

static void pad(void) {
	vbReset(&vb);
	vb.s.pad = VB_PAD_A | VB_PAD_RIGHT_DOWN | VB_PAD_SIGNATURE;
	setPort(0x28, 0x84);
	check(port(0x28) & 2, "a read of the pad is under way");
	portsRun(&vb, 10239);
	check((port(0x28) & 2) && !port(0x10), "for 512 us");
	portsRun(&vb, 10240);
	check(!(port(0x28) & 2) && port(0x10) == 6 && port(0x14) == 0x80, "then the buttons are there");
	vb.s.pad = VB_PAD_B | VB_PAD_SELECT | VB_PAD_SIGNATURE;
	setPort(0x28, 0xA0);
	setPort(0x28, 0x90);
	for (int i = 0; i < 16; i++) {
		setPort(0x28, 0x80);
		setPort(0x28, 0x90);
	}
	check(port(0x10) == 0x0A && port(0x14) == 0x20, "and by a program's own clock");
}

static void put(uint32_t a, uint32_t v) {
	uint16_t const n = (uint16_t) v;
	memcpy(vb.s.vip + a, &n, 2);
}

// One world with one character, an object over it, and the frame both come out in
static void picture(void) {
	vbReset(&vb);
	vb.s.cpu.halted = vb.s.cpu.dead = true;
	for (int i = 0; i < 8; i++) {
		put(0x6010 + i * 2, 0xFFFD);            // character 1: a 1 at the left, then 3s
		put(0x6020 + i * 2, 0x0002);            // character 2: a 2 at the left
	}
	put(0x20000, 1);
	uint32_t const world = 0x3D800 + 31 * 32;
	put(world, 0xC000);
	put(world + 2, 10);                         // GX
	put(world + 4, 2);                          // GP
	put(world + 6, 4);                          // GY
	put(world + 14, 7);
	put(world + 16, 0);                         // a height of 1, which isn't kept to
	put(world - 32, 0xF000);                    // objects
	put(world - 64, 0x40);
	put(0x3E000, 9);
	put(0x3E002, 0x8000 | 1);
	put(0x3E004, 4);
	put(0x3E006, 2);
	vipWrite(&vb, 0x5F848 + 6, 0);
	vipWrite(&vb, 0x5F860, 0xE4);
	vipWrite(&vb, 0x5F868, 0xE4);
	vipWrite(&vb, 0x5F824, 32);
	vipWrite(&vb, 0x5F826, 64);
	vipWrite(&vb, 0x5F828, 32);
	vipWrite(&vb, 0x5F822, 0x0302);
	vipWrite(&vb, 0x5F842, 2);
	for (int i = 0; i < 4; i++) {
		vb.s.vipRegs.objects[i] = i == 3 ? 0 : 1023;
	}
	vbRun(&vb, 0);
	check(vb.s.vipRegs.pending == 0x601E, "a frame's interrupts");
	vbRun(&vb, 0);
	// Levels: 32 and 64 of 128, and all of them
	check(vb.picture[0][4][8] == 127, "an object, in front, for the left eye");
	check(vb.picture[1][4][12] == 63 && !vb.picture[1][4][11], "the background's parallax, for the right");
	check(vb.picture[0][7][9] == 255 && !vb.picture[0][8][9] && !vb.picture[0][3][9], "to the end of the 8 lines it starts in");
	vipWrite(&vb, 0x5F842, 0);
	unsigned const shown = vb.s.vipRegs.shown;
	vbRun(&vb, 0);
	check(vb.s.vipRegs.shown == shown, "with drawing off, the buffers don't swap");
	vipWrite(&vb, 0x5F842, 2);
	vbRun(&vb, 0);
	check(vb.s.vipRegs.shown != shown, "and with it on they do");
}

// How long the VIP draws for, in all
static int32_t drawing(void) {
	struct VbVip* const v = &vb.s.vipRegs;
	v->stage = v->frameCount = 0;
	vipWrite(&vb, 0x5F842, 2);
	vipRun(&vb, 0);
	int32_t clocks = 0;
	while (v->drawing) {
		int const block = v->block;
		clocks += v->blockAt - v->blockFrom;
		while (v->drawing && v->block == block) {
			if (vipNext(&vb) >= VB_FRAME) {
				vipFrame(&vb);
				vipWrite(&vb, 0x5F842, 0); // no second picture
			}
			vipRun(&vb, vipNext(&vb));
		}
	}
	return clocks;
}

static void drawingTime(void) {
	vbReset(&vb);
	uint32_t const world = 0x3D800 + 31 * 32;
	put(world, 0x40);
	check(drawing() == 54996, "an empty picture's time");
	put(world - 32, 0x40);
	put(world, 0);
	check(drawing() == 54996 + 561, "a dummy world's");
	put(world, 0xE000);
	put(world + 14, 383);
	put(world + 16, 223);
	check(drawing() == 54996 + 908 + 224 * (80 + 4 * 384) + 28 * 14 - 1, "a whole picture of an affine world");
	put(world, 0xC000);
	check(drawing() == 54996 + 880 + 28 * (16 + 91 + 48 * 18) - 4 - 3, "and of a normal one");
	put(world, 0xF000);
	vb.s.vipRegs.objects[2] = 1023; // so that the last group has only object 0
	put(0x3E004, 16);
	check(drawing() == 54996 + 757 + 86, "an object's, level with the blocks");
	put(0x3E004, 19);
	check(drawing() == 54996 + 757 + 133, "and of one that isn't");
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
	check(samples == 3 * VB_FRAME / VB_SAMPLE && vb.s.vsu.sampleAt == VB_SAMPLE, "no sample is lost between frames");
}

// One sample of the VSU's at a time
static void samples(int n) {
	while (n--) {
		vb.samples = 0;
		vb.s.cpu.clock = vb.s.vsu.sampleAt = 0;
		vsuRun(&vb, 0);
	}
}

static void channels(void) {
	struct VbVsu* const v = &vb.s.vsu;
	vbReset(&vb);
	for (unsigned i = 0; i < 32; i++) {
		vsuWrite(&vb, 0x01000080 + 4 * i, (uint8_t) (0xC0 | i));
	}
	vsuWrite(&vb, 0x01000404, 0xF8);
	vsuWrite(&vb, 0x01000410, 0xF0);
	vsuWrite(&vb, 0x01000418, 1);
	vsuWrite(&vb, 0x01000408, (2048 - 240) & 0xFF); // half a step a sample
	vsuWrite(&vb, 0x0100040C, (2048 - 240) >> 8);
	vsuWrite(&vb, 0x01000400, 0xA1);
	vsuWrite(&vb, 0x01000080, 5);
	check(!v->waves[1][0], "a wave can't be written while a channel plays");
	samples(41);
	check(v->channels[0].at == 20, "a wave's pitch");
	check(v->in[0] == 20 * 29 >> 4 && v->in[1] == 20 * 16 >> 4, "a channel's volume");
	samples(278);
	check(v->channels[0].interval & 0x80, "a sound with a length plays");
	samples(1);
	check(!(v->channels[0].interval & 0x80), "to its end");

	vsuWrite(&vb, 0x01000550, 0x20);
	vsuWrite(&vb, 0x01000554, 0x51); // the tap with a sequence of 63, and an envelope
	vsuWrite(&vb, 0x01000548, (2048 - 12) & 0xFF); // a step a sample
	vsuWrite(&vb, 0x0100054C, 7);
	vsuWrite(&vb, 0x01000540, 0x80);
	samples(100);
	unsigned const from = v->noise;
	int length = 0;
	do {
		samples(1);
		length++;
	} while (v->noise != from && length < 1000);
	check(length == 63, "the noise repeats");
	samples(640 - 100 - 63);
	check(v->channels[5].level == 1, "an envelope falls");
	samples(1280);
	check(v->channels[5].level == 0, "and stays at its end");

	vsuWrite(&vb, 0x01000508, 0);
	vsuWrite(&vb, 0x0100050C, 4);
	vsuWrite(&vb, 0x01000514, 0x40);
	vsuWrite(&vb, 0x0100051C, 0x19); // up by a half, each 0.96 ms
	vsuWrite(&vb, 0x01000500, 0x80);
	samples(39);
	check(v->channels[4].pitch == 1024, "a sweep waits");
	samples(1);
	check(v->channels[4].pitch == 1536 && !(v->channels[4].interval & 0x80), "and stops the channel before it's past the top");
	vsuWrite(&vb, 0x01000580, 1);
	check(!(v->channels[5].interval & 0x80), "all of them stop");
	vsuWrite(&vb, 0x01000284, 0xFE);
	vsuWrite(&vb, 0x0100050C, 4);
	vsuWrite(&vb, 0x01000508, 1);
	vsuWrite(&vb, 0x01000514, 0x50);
	vsuWrite(&vb, 0x01000500, 0x80);
	samples(80);
	check(v->channels[4].pitch == 1023, "a modulation is of the pitch as written");
	samples(40 * 40);
	check(v->channels[4].pitch == 1025 && v->modulationDone, "and ends after 32");
}

static void states(void) {
	vb.s.vsu.sampleAt = INT32_MAX;
	vb.s.pad = 0xFFFF;
	memset(&vb.s.vsu.channels, 0xFF, sizeof vb.s.vsu.channels);
	vb.s.cpu.clock = INT32_MIN;
	vbLoaded(&vb);
	check(vb.s.vsu.sampleAt == VB_SAMPLE && vb.s.cpu.clock >= 0 && !(vb.s.pad & VB_PAD_BATTERY), "a crafted state is brought into range");
	vbRun(&vb, 0);
	vb.s.sram[5] = 7;
	vb.s.wram[5] = 7;
	vbReset(&vb);
	check(vb.s.sram[5] == 7 && !vb.s.wram[5], "a reset keeps the battery's RAM only");
}

static uint32_t any(uint32_t below) {
	static uint32_t x = 2463534242;
	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	return x % below;
}

// The recompiler asks for the program's fetches a run at a time (busRun), and what a run took is kept: that has to come
// out as a halfword at a time does, whatever the bus was doing
static void runs(void) {
	static struct Vb one;
	bool same = true, left = true;
	unsigned over = 0;
	vb.s.cpu.chcw = 0;
	vb.s.cpu.clock = 0;
	memset(&vb.s.bus, 0, sizeof vb.s.bus);
	vb.s.bus.refresh = BUS_REFRESH;
	uint64_t some[40];
	uint32_t at = 0x07000000;
	for (unsigned n = 0; n < sizeof some / sizeof *some; n++) {
		some[n] = (uint64_t) any(2) << 60;
		for (unsigned i = 0, count = 1 + any(15); i < count; i++) {
			some[n] |= (uint64_t) (any(8) ? 1 + any(3) : 1 + any(15)) << 4 * i;
		}
	}
	for (unsigned n = 0; n < 2000000 && same && left; n++) {
		struct V810* const c = &vb.s.cpu;
		uint64_t const run = some[any(sizeof some / sizeof *some)];
		if (c->clock > 300000) {
			c->clock -= VB_FRAME;
			busFrame(&vb.s.bus);
		}
		if (!any(64)) {
			vb.s.ports.wcr ^= 1;
		}
		one.s.bus = vb.s.bus;
		one.s.cpu = *c;
		one.s.ports = vb.s.ports;
		// A halfword at a time
		int32_t own = 0;
		uint32_t a = at;
		for (uint64_t r = run & ~(UINT64_C(1) << 60); r; r >>= 4, a += 2) {
			busProgram(&one, &one.s.cpu, a);
			one.s.cpu.clock += (int32_t) (r & 15) - 1;
			own += (int32_t) (r & 15) - 1;
		}
		int32_t const waited = one.s.cpu.clock - c->clock - own;
		if (run >> 60) {
			busJump(&one, &one.s.cpu);
			one.s.cpu.clock += BUS_JUMP;
			a = 0x07000000 + any(32) * 2;
		}
		// All at once, at times with too little left for it
		int32_t const most = any(4) ? 100000 : (int32_t) any(60);
		struct VbBus const was = vb.s.bus;
		int32_t const clock = c->clock, got = busRun(&vb, at, run, most);
		if (waited > most) {
			left = got == -1 && !memcmp(&was, &vb.s.bus, sizeof was) && c->clock == clock;
			over++;
			vb.s.bus = one.s.bus;
		} else {
			same = got == waited && !memcmp(&one.s.bus, &vb.s.bus, sizeof was) && c->clock == clock;
		}
		c->clock = one.s.cpu.clock;
		at = a > 0x07000400 ? 0x07000000 : a;
		// And what comes between runs
		if (!any(3)) {
			busStore(&vb, c, 0x05000000, 4);
		}
		if (!any(3)) {
			busLoad(&vb, c, 0x05000000, 2);
		}
		c->clock += any(6) ? 0 : (int32_t) any(50);
	}
	check(same, "a run of program takes as long as its halfwords one by one, and leaves the bus the same");
	check(left && over > 1000, "one that would take too long isn't begun");
	vbReset(&vb);
}

int main(void) {
	cartridge();
	program();
	extras();
	timer();
	pad();
	picture();
	drawingTime();
	sound();
	channels();
	states();
	runs();
	vbFree(&vb);
	static uint8_t const another[VB_ROM_LEAST];
	const char* why = NULL;
	check(vbLoad(&vb, another, sizeof another, &why), "another cartridge loads after one was taken out");
	vbRun(&vb, 0);
	vbFree(&vb);
	vbFree(&vb);
	printf(failed ? "%u failed\n" : "all passed\n", failed);
	return failed != 0;
}
