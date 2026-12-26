/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "vb/parts.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// vbrun <game.vb> [frames]: runs it and prints where the processor is and what the VIP is set to

#ifdef VB_TRACE
// Clocks by 64 bytes of program, over the last frames, and the last instruction's place
static bool counting;
static uint64_t clocks[VB_ROM_MOST / 64], instructions;
static uint32_t lastPc;
static int32_t lastClock;

void vbTrace(struct Vb* vb) {
	int32_t const now = vb->s.cpu.clock;
	if (counting && now > lastClock) {
		clocks[(lastPc & (VB_ROM_MOST - 1)) / 64] += (uint32_t) (now - lastClock);
		instructions++;
	}
	lastPc = vb->s.cpu.pc;
	lastClock = now;
}

static void tell(int frames) {
	printf("%llu instructions a frame; clocks a frame by place:", (unsigned long long) (instructions / (unsigned) frames));
	for (int n = 0; n < 24; n++) {
		size_t most = 0;
		for (size_t i = 0; i < sizeof clocks / sizeof *clocks; i++) {
			most = clocks[i] > clocks[most] ? i : most;
		}
		if (clocks[most]) {
			printf(" %X:%llu", 0x7000000 + (unsigned) most * 64, (unsigned long long) (clocks[most] / (unsigned) frames));
		}
		clocks[most] = 0;
	}
	printf("\n");
}
#endif

int main(int argc, char** argv) {
	static struct Vb vb;
	static uint8_t rom[VB_ROM_MOST];
	FILE* const f = argc > 1 ? fopen(argv[1], "rb") : NULL;
	if (!f) {
		fprintf(stderr, "usage: vbrun <game.vb> [frames [buttons,from,to]...]  (buttons in hex, VB_PAD_*)\n");
		return 2;
	}
	size_t const size = fread(rom, 1, sizeof rom, f);
	fclose(f);
	const char* why;
	if (!vbLoad(&vb, rom, size, &why)) {
		printf("not loaded: %s\n", why);
		return 1;
	}
	// VBRUN_SAVE=file: the battery's RAM, read from there if it's there, and written back at the end
	const char* const save = getenv("VBRUN_SAVE");
	static uint8_t before[VB_SRAM];
	FILE* const kept = save ? fopen(save, "rb") : NULL;
	if (kept) {
		size_t const got = fread(vb.s.sram, 1, VB_SRAM, kept);
		fclose(kept);
		printf("save: %zu bytes read\n", got);
	}
	memcpy(before, vb.s.sram, VB_SRAM);
	int const frames = argc > 2 ? atoi(argv[2]) : 600;
	for (int i = 0; i < frames; i++) {
#ifdef VB_TRACE
		counting = i >= frames / 2;
#endif
		unsigned pad = 0;
		for (int k = 3; k < argc; k++) {
			unsigned buttons;
			int from, to;
			pad |= sscanf(argv[k], "%x,%d,%d", &buttons, &from, &to) == 3 && i >= from && i < to ? buttons : 0;
		}
		vbRun(&vb, (uint16_t) pad);
		if (i < frames - 3) {
			continue;
		}
		const struct V810* const c = &vb.s.cpu;
		const struct VbVip* const v = &vb.s.vipRegs;
		printf("frame %d pc %08X psw %05X ecr %08X eipc %08X fepc %08X level %d%s%s\n", i, c->pc, c->psw, c->ecr, c->eipc,
			c->fepc, c->level, c->halted ? " halted" : "", c->dead ? " dead" : "");
		printf("  code");
		for (int k = -8; k < 12; k += 2) {
			printf("%s%02X%02X", k ? " " : " >", vbPeek(&vb, c->pc + k + 1), vbPeek(&vb, c->pc + k));
		}
		printf("\n  regs");
		for (int k = 0; k < 32; k++) {
			printf(" %X", c->r[k]);
		}
		printf("\n  vip pending %04X enabled %04X dpctrl %04X xpen %d light %u %u %u cycle %u shown %u; tcr %02X scr %02X\n",
			v->pending, v->enabled, v->dpctrl, v->xpen, v->brightness[0], v->brightness[1], v->brightness[2], v->frameCycle,
			v->shown, vb.s.ports.tcr, vb.s.ports.scr);
	}
#ifdef VB_TRACE
	tell(frames - frames / 2);
#endif
	unsigned used[3] = { 0 };
	for (unsigned k = 0; k < 0x8000; k++) {
		used[0] += vbPeek(&vb, 0x78000 + k) != 0;
		used[1] += vb.s.vip[0x20000 + k] != 0;
		used[2] += vb.s.vip[k & 0x5FFF] != 0;
	}
	unsigned dots[2][256] = { { 0 } }, buffers[4] = { 0 };
	for (int eye = 0; eye < 2; eye++) {
		for (int i = 0; i < VB_WIDTH * VB_HEIGHT; i++) {
			dots[eye][vb.picture[eye][i / VB_WIDTH][i % VB_WIDTH]]++;
		}
		printf("eye %d's lights:", eye);
		for (int i = 0; i < 256; i++) {
			if (dots[eye][i]) {
				printf(" %d:%u", i, dots[eye][i]);
			}
		}
		printf("; columns");
		for (unsigned i = 0x50; i < 0xB0; i += 12) {
			printf(" %02X%02X", vb.s.vip[0x3DC01 + eye * 0x200 + i * 2], vb.s.vip[0x3DC00 + eye * 0x200 + i * 2]);
		}
		printf("\n");
	}
	for (unsigned k = 0; k < 0x6000; k++) {
		for (unsigned i = 0; i < 4; i++) {
			buffers[i] += vb.s.vip[i * 0x8000 + k] != 0;
		}
	}
	printf("frame buffers: left %u %u, right %u %u\n", buffers[0], buffers[1], buffers[2], buffers[3]);
	if (save) {
		unsigned set = 0, changed = 0, last = 0;
		for (unsigned i = 0; i < VB_SRAM; i++) {
			set += vb.s.sram[i] != 0;
			changed += vb.s.sram[i] != before[i];
			last = vb.s.sram[i] ? i : last;
		}
		printf("save: %u bytes set, the last at %04X, %u changed in this run\n", set, last, changed);
		FILE* const out = fopen(save, "wb");
		if (out) {
			fwrite(vb.s.sram, 1, VB_SRAM, out);
			fclose(out);
		}
	}
	// All zero in what never wrote to it
	unsigned waves = 0;
	for (int i = 0; i < 5 * 32; i++) {
		waves += vb.s.vsu.waves[i / 32][i % 32] != 0;
	}
	printf("vsu: %u samples of waves;", waves);
	for (int i = 0; i < 6; i++) {
		const struct VbChannel* const c = &vb.s.vsu.channels[i];
		printf(" %02X/%02X/%02X%02X/%03X/%u", c->interval, c->levels, c->envelope0, c->envelope1, c->written, c->wave);
	}
	printf("\n");
	printf("chcw %X; bytes set: characters %u, first 4 maps %u, frame buffer %u\n", vb.s.cpu.chcw, used[0], used[1], used[2]);
	const struct VbPorts* const t = &vb.s.ports;
	printf("timer %04X of %04X zero %d line %d tick %d\npalettes", t->counter, t->reload, t->zero, t->timerLine, t->tick);
	for (int k = 0; k < 8; k++) {
		printf(" %02X", vb.s.vipRegs.palettes[k]);
	}
	printf(" background %d objects", vb.s.vipRegs.background);
	for (int k = 0; k < 4; k++) {
		printf(" %d", vb.s.vipRegs.objects[k]);
	}
	for (int w = 31; w >= 0; w--) {
		const uint8_t* const p = vb.s.vip + 0x3D800 + w * 32;
		printf("\nworld %d", w);
		for (int k = 0; k < 11; k++) {
			printf(" %04X", half(p + k * 2));
		}
		if (half(p) & 0x40) {
			break;
		}
	}
	printf("\n");
	vbFree(&vb);
	return 0;
}
