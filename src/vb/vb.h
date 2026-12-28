/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "v810.h"

// The Virtual Boy. From the Sacred Tech Scroll, NEC's V810 manuals and Nintendo's 1995
// symposium slides; docs/ROADMAP.md lists what none of them says. No sound yet.

enum {
	VB_WIDTH = 384, VB_HEIGHT = 224,
	VB_EYES = 2,                    // the left picture, then the right
	VB_HZ = 20000000,
	VB_FRAME = 400000,              // clocks in a frame, 50 a second
	VB_SAMPLE = 480,                // clocks in a sample of sound, 41,667 a second
	VB_SAMPLES_MOST = VB_FRAME / VB_SAMPLE + 1,
	VB_WRAM = 0x10000,
	VB_SRAM = 0x10000,
	VB_VIP = 0x40000,               // the VIP's memory: frame buffers, characters, maps, worlds, objects
	VB_NEVER = INT32_MAX,
	VB_ROM_LEAST = 0x400, VB_ROM_MOST = 0x1000000,
};

// The pad's word, as a program reads it
enum {
	VB_PAD_BATTERY = 0x0001, VB_PAD_SIGNATURE = 0x0002,
	VB_PAD_A = 0x0004, VB_PAD_B = 0x0008, VB_PAD_R = 0x0010, VB_PAD_L = 0x0020,
	VB_PAD_RIGHT_UP = 0x0040, VB_PAD_RIGHT_RIGHT = 0x0080,
	VB_PAD_LEFT_RIGHT = 0x0100, VB_PAD_LEFT_LEFT = 0x0200, VB_PAD_LEFT_DOWN = 0x0400, VB_PAD_LEFT_UP = 0x0800,
	VB_PAD_START = 0x1000, VB_PAD_SELECT = 0x2000, VB_PAD_RIGHT_LEFT = 0x4000, VB_PAD_RIGHT_DOWN = 0x8000,
};

struct ArqCable;

// The timer, the pad's port, the link port and the wait controller (ports.c)
struct VbPorts {
	int32_t tickAt;                 // when the timer's 20 us tick comes
	int32_t padAt, linkAt;          // when the read or the transfer under way is done
	int32_t lookAt;                 // when to look at what the other console sent
	uint32_t frames;                // since the start, for the cable's time
	uint16_t counter, reload;
	uint16_t sdr;                   // the pad's word, as last read
	uint16_t shift;                 // the pad's own register, and how many of it a program has clocked
	uint8_t shifted;
	uint8_t tick;                   // 0 to 4: five of them make the timer's slow tick
	uint8_t tcr, scr, wcr, ccr, ccsr, cdtr, cdrr;
	bool zero;                      // Z-Stat
	bool timerLine, padLine, linkLine, signalLine;
	bool linkWaits;                 // for a clock from the other console
	bool farCame;                   // the other console's byte for this transfer
	uint8_t farByte, farLines;      // it, and the other's CC-Wr and CC-Sig as CCSR has them
	uint8_t sending;                // this console's
	uint8_t unused[2];
};

enum { VB_CHAINS = 5, VB_CHAIN = 8 };

// A Rumble Pack on the link port (rumble.c)
struct VbRumble {
	uint8_t effects[VB_CHAINS][VB_CHAIN], times[VB_CHAINS][VB_CHAIN];
	uint8_t writing, number, written; // what the bytes that come next are for
	uint8_t last;                   // what was last played
	uint8_t chain, at, played;      // the chain being played, plus 1
	uint8_t left, percent, speed;   // of the effect being played: display frames, strength, the motor's speed
};

// The VIP's registers and where its two procedures are (vip.c)
struct VbVip {
	int32_t blockAt;                // when the 8 lines being drawn are done
	int32_t blockFrom;              // when they were begun
	uint16_t pending, enabled;      // interrupts
	uint16_t dpctrl;                // LOCK, SYNCE, RE and DISP as written
	uint16_t displays;              // SYNCE and DISP as they are for this display frame, and DPRST until the next
	uint16_t brightness[3], rest;
	uint16_t cta;
	uint16_t objects[4], objectsNow[4]; // as written, and as the drawing under way began with them
	uint16_t palettes[8];           // the backgrounds' four, then the objects'
	uint16_t background, backgroundNow; // as written, and as used: the first 8 lines still have the last
	uint8_t stage;                  // of the display frame: how much of it has been done
	uint8_t frameCycle, frameCount;
	uint8_t compare;
	uint8_t block;
	uint8_t shown;                  // the frame buffer on display; the other is drawn to
	bool drawing, xpen, overtime;
	uint8_t busy;                   // DPBSY
	uint8_t next;                   // the frame buffer to show when a drawing next starts, plus 1, or 0 for no change
	uint8_t settling;               // display frames until the mirrors are steady
	uint8_t unused[2];
};

// All that a save state holds, as it stands
// The processor's bus: what's on its way, in clocks of the processor's
struct VbBus {
	int32_t free;          // when the bus is next free
	int32_t refresh;       // when a refresh is next due
	int32_t stored[2];     // when each store in the buffer may go, the oldest first
	int32_t storeEnd;      // when the last store to go is done
	int32_t readyAt;       // when the last word of program fetched is there
	int32_t spaceAt;       // when there came to be room for another
	uint32_t next;         // the halfword of program that would come next
	uint8_t storeClocks[2];
	uint8_t stores;
	uint8_t queue;         // bytes of program fetched and not yet run
	uint8_t arriving;      // those of them that come at readyAt
	uint8_t op, before;    // this instruction's opcode and the last one's
	uint8_t loaded;        // the register the last instruction loaded, or 0
};

struct VbChannel {
	uint32_t clocks;                // since its last step
	uint16_t written, pitch;        // the pitch as written, and as it is
	uint16_t intervalCount, envelopeCount; // samples
	uint8_t interval, levels, envelope0, envelope1, wave; // as written, but that the end of a sound clears bit 7
	uint8_t level;                  // the envelope's
	uint8_t at;                     // in the wave
	uint8_t unused;
};

struct VbVsu {
	struct VbChannel channels[6];
	int32_t sampleAt;               // when the next sample is due
	int32_t out[2];                 // the last sample out, in 65536ths
	int16_t in[2];                  // and what went in
	uint16_t noise, nextPitch, sweepCount, sweepLength;
	uint8_t sweep, modulationAt;
	bool modulationDone;
	uint8_t unused;
	uint8_t waves[5][32], modulation[32];
};

struct VbState {
	struct V810 cpu;                // its clock counts from the start of the frame
	struct VbBus bus;
	struct VbPorts ports;
	struct VbVip vipRegs;
	struct VbVsu vsu;
	struct VbRumble rumble;
	uint16_t pad;
	uint8_t wram[VB_WRAM];
	uint8_t sram[VB_SRAM];
	uint8_t vip[VB_VIP];
};

// A loop that may only be waiting, for passing over its rounds (again() in vb.c). It isn't part of the machine.
struct VbWait {
	struct V810 cpu;                // as they were at the end of an earlier round
	struct VbBus bus;
	uint32_t from;                  // the branch back
	uint32_t rounds, most;          // since then, and how many until a later round is kept instead
	uint32_t others;                // branches back from elsewhere since the last one from here
	bool on;                        // a frame is running, not one instruction
	bool kept;
	bool stored;                    // something was, since the last branch back from here
};

// What the VIP drew a picture from, for the GPU to draw it again larger (src/gpu). None of it is part of the machine,
// which draws its own pictures all the same.
enum {
	VB_SCENES = 4,                  // the last ones drawn
	VB_BLOCKS = VB_HEIGHT / 8,      // a picture is drawn in blocks of 8 lines
	VB_SCENE_MEMORY = 0x28000,      // the VIP's memory from 20000 on, and then the characters
	VB_OVER = 1024,                 // the most places a program may have drawn over a scene
};

struct VbSceneMemory {
	uint8_t memory[VB_SCENE_MEMORY];
	uint16_t palettes[8], objects[4];
	int block;                      // the first drawn with it
};

struct VbScene {
	bool whole;                     // all of it was drawn
	uint32_t serial;
	int memories;                   // more than one if the program changed something while it was drawn
	struct VbSceneMemory* memory[VB_BLOCKS];
	uint8_t background[VB_BLOCKS];
	uint8_t drawn[VB_EYES][VB_WIDTH][VB_HEIGHT / 4]; // what the VIP made of it, 2 bits a dot, by which it's known again
};

struct VbScenes {
	struct VbScene scene[VB_SCENES];
	int now;                        // the one being drawn
	uint32_t serial;
	bool written;                   // to the VIP's memory, since the last block
	struct {
		const struct VbScene* scene; // NULL if the picture isn't one of those
		// Where the picture isn't what the VIP made of the scene, since a program may draw in it too: 4 dots, down
		int overs;
		struct { uint16_t x, y; } over[VB_OVER];
		uint8_t light[VB_WIDTH / 4][4]; // the brightness of each level, for every 4 columns
	} shown[VB_EYES];
};

// How a run of program with the cache off went (busRun): what it waited, and the bus after it, from its start
struct VbRunKept {
	uint64_t run;
	uint32_t key, waiting; // the bus before it, and the stores waiting there
	int16_t waited, reach; // it's the same if no refresh comes by reach
	int16_t free, readyAt, spaceAt, storeEnd;
	uint8_t queue, arriving, bytes, stores;
};

struct Vb {
	struct VbState s;
	struct VbScenes* scenes;        // or NULL: kept only if someone wants them (vbKeepScenes)
	struct VbWait wait;
	struct Jit* jit;                // the recompiler, or NULL where there is none
	uint8_t* rom;                   // the machine's own copy
	uint32_t romSize;               // a power of two: the cartridge repeats through its 16 MB
	const struct ArqCable* cable;   // to another console, or NULL (vbSetCable)
	bool slowMirrors;               // they take their time to settle after a reset
	int32_t limit;                  // the clock when something is due next
	uint8_t picture[VB_EYES][VB_HEIGHT][VB_WIDTH];  // the brightness of each dot
	uint8_t unseen;                 // a bit for each eye whose picture nobody wants this frame: it's left as it was
	int16_t sound[VB_SAMPLES_MOST][2];
	unsigned samples;               // how many the last frame made
	struct VbRunKept runs[1 << 10]; // no part of the state: only to be quicker
};

// Takes a copy of the cartridge and turns the machine on. False, with why, when it isn't one.
bool vbLoad(struct Vb*, const uint8_t* rom, size_t size, const char** why);
void vbFree(struct Vb*);
void vbReset(struct Vb*);
// Runs a frame with these buttons down (VB_PAD_*).
void vbRun(struct Vb*, uint16_t pad);
// A byte as the processor sees it, with nothing changed by looking.
uint8_t vbPeek(const struct Vb*, uint32_t address);
// Puts 1, 2 or 4 bytes in memory between frames, for a cheat. Ports and the ROM stay as they are.
void vbPoke(struct Vb*, uint32_t address, uint32_t value, unsigned size);
// Plugs the link port into another console, or into nothing (NULL). Its ticks are the processor's clocks.
void vbSetCable(struct Vb*, const struct ArqCable*);
enum { VB_CABLE_AHEAD = 1400 };     // clocks what's sent takes at the least
// How hard the Rumble Pack's motor turns, to FFFF: as a slow motor, and a fast one's share
unsigned vbRumble(const struct Vb*, unsigned* fast);
// After a state is put in s: brings what a crafted one could have wrong into range.
void vbLoaded(struct Vb*);
// One instruction and nothing else of the machine, for measuring its clocks
void vbStep(struct Vb*);
// Starts keeping scenes, or stops. False if there isn't the memory.
bool vbKeepScenes(struct Vb*, bool on);
