/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

#include "vb/vb.h"

#include "cable.h"

#include <string.h>

// What the machine's files share. Every time in the state is in the processor's clocks from the start of
// the frame, as its clock is; VB_NEVER is one that isn't waited for.

enum {
	LEVEL_PAD, LEVEL_TIMER, LEVEL_CARTRIDGE, LEVEL_LINK, LEVEL_VIP, // the interrupts' levels
};

static inline uint32_t half(const uint8_t* p) {
	uint16_t v;
	memcpy(&v, p, 2);
	return v;
}

// The interrupt lines and the next time something is due, worked out again after a change to either
void vbLines(struct Vb*);

uint32_t portsRead(struct Vb*, uint32_t address);
void portsWrite(struct Vb*, uint32_t address, uint8_t v);
void portsReset(struct Vb*);
void portsRun(struct Vb*, int32_t now);
int32_t portsNext(const struct Vb*);
void portsFrame(struct Vb*);        // the frame's length taken off each time
void portsLoaded(struct Vb*);

uint32_t vipRead(struct Vb*, uint32_t address);
void vipWrite(struct Vb*, uint32_t address, uint16_t v);
void vipReset(struct Vb*);
void vipRun(struct Vb*, int32_t now);
int32_t vipNext(const struct Vb*);
void vipFrame(struct Vb*);
void vipLoaded(struct Vb*);

void vsuWrite(struct Vb*, uint32_t address, uint8_t v);
void vsuReset(struct Vb*);
void vsuRun(struct Vb*, int32_t now);
void vsuFrame(struct Vb*);
void vsuLoaded(struct Vb*);

#ifdef VB_TRACE
void VB_TRACE(struct Vb*); // before each instruction
#endif

void rumbleByte(struct VbRumble*, uint8_t);
void rumbleFrame(struct VbRumble*);
void rumbleReset(struct VbRumble*);
void rumbleLoaded(struct VbRumble*);

static inline void lessFrame(int32_t* time) {
	*time -= *time == VB_NEVER ? 0 : VB_FRAME;
}

static inline void boolLoaded(bool* b) {
	uint8_t v;
	memcpy(&v, b, 1);
	*b = v != 0;
}

// A time from a state: not before the frame, nor further on than it can be
static inline void timeLoaded(int32_t* time, int32_t most) {
	if (*time != VB_NEVER && (*time < 0 || *time > VB_FRAME + most)) {
		*time = VB_FRAME;
	}
}
