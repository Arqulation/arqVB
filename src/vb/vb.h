/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "v810.h"

// The Virtual Boy. So far its processor and memory: no picture, sound or ports yet.

enum {
	VB_WIDTH = 384, VB_HEIGHT = 224,
	VB_EYES = 2,                    // the left picture, then the right
	VB_HZ = 20000000,
	VB_FRAME = 400000,              // clocks in a frame, 50 a second (to check against a document)
	VB_SAMPLE = 480,                // clocks in a sample of sound, 41,667 a second (to check too)
	VB_SAMPLES_MOST = VB_FRAME / VB_SAMPLE + 1,
	VB_WRAM = 0x10000,
	VB_SRAM = 0x10000,
	VB_VIP = 0x40000,               // the VIP's memory: frame buffers, characters, maps, worlds, objects
	VB_ROM_LEAST = 0x400, VB_ROM_MOST = 0x1000000,
};

// The pad's word, as a program reads it (to check against a document)
enum {
	VB_PAD_BATTERY = 0x0001, VB_PAD_SIGNATURE = 0x0002,
	VB_PAD_A = 0x0004, VB_PAD_B = 0x0008, VB_PAD_R = 0x0010, VB_PAD_L = 0x0020,
	VB_PAD_RIGHT_UP = 0x0040, VB_PAD_RIGHT_RIGHT = 0x0080,
	VB_PAD_LEFT_RIGHT = 0x0100, VB_PAD_LEFT_LEFT = 0x0200, VB_PAD_LEFT_DOWN = 0x0400, VB_PAD_LEFT_UP = 0x0800,
	VB_PAD_START = 0x1000, VB_PAD_SELECT = 0x2000, VB_PAD_RIGHT_LEFT = 0x4000, VB_PAD_RIGHT_DOWN = 0x8000,
};

// All that a save state holds, as it stands
struct VbState {
	struct V810 cpu;                // its clock counts from the start of the frame
	uint32_t sampleClock;           // clocks since the last sample of sound
	uint16_t pad;
	uint16_t unused;
	uint8_t wram[VB_WRAM];
	uint8_t sram[VB_SRAM];
	uint8_t vip[VB_VIP];
};

struct Vb {
	struct VbState s;
	uint8_t* rom;                   // the machine's own copy
	uint32_t romSize;               // a power of two: the cartridge repeats through its 16 MB
	uint8_t picture[VB_EYES][VB_HEIGHT][VB_WIDTH];  // the brightness of each dot
	int16_t sound[VB_SAMPLES_MOST][2];
	unsigned samples;               // how many the last frame made
};

// Takes a copy of the cartridge and turns the machine on. False, with why, when it isn't one.
bool vbLoad(struct Vb*, const uint8_t* rom, size_t size, const char** why);
void vbFree(struct Vb*);
void vbReset(struct Vb*);
// Runs a frame with these buttons down (VB_PAD_*).
void vbRun(struct Vb*, uint16_t pad);
// A byte as the processor sees it, with nothing changed by looking.
uint8_t vbPeek(const struct Vb*, uint32_t address);
// After a state is put in s: brings what a crafted one could have wrong into range.
void vbLoaded(struct Vb*);
