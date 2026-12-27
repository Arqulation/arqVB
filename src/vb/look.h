/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

#include "vb/vb.h"

// How the two eyes' pictures become one. Drawn here by the processor, and by src/gpu the same but larger.

enum VbLayout {
	LOOK_ONE,        // the first eye's alone
	LOOK_OVER,       // both in one place, in colours with no channel in common
	LOOK_BESIDE,
	LOOK_ABOVE,
	LOOK_LINES,      // a line of each in turn, for a screen that's polarised so
	LOOK_COLUMNS,
	LOOK_TURNED,     // on their sides, their tops outwards: the CyberScope's, a viewer for a monitor
};

enum { LOOK_WIDEST = VB_WIDTH * 2, LOOK_HIGHEST = VB_HEIGHT * 2, LOOK_DEPTH = 4 };

struct VbLook {
	enum VbLayout layout;
	int eye[2];              // whose picture each part is: the first at the left or on top
	uint32_t stops[2][3];    // each part's colours at a third, two thirds and all of the brightness, 0xRRGGBB
	int apart;               // dots each eye's picture is moved outwards
	int depth;               // of the 3D, in LOOK_DEPTH parts: only the GPU can draw less than all
	uint32_t colours[2][256]; // made of the stops by lookReady
};

void lookReady(struct VbLook* look);
void lookSize(const struct VbLook* look, int* width, int* height);
// 0x00RRGGBB, with no gap between lines
void lookDraw(const struct VbLook* look, uint8_t (*pictures)[VB_HEIGHT][VB_WIDTH], uint32_t* to);
