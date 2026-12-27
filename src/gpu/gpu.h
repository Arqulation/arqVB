/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

#include "gfx.h"
#include "vb/vb.h"

// Draws the console's pictures on the GPU, at a multiple of their size, from the scenes the machine keeps (vbKeepScenes).
// What can't be drawn again, as when the program put dots in the picture itself, is shown as the machine has it. At the
// console's own size every dot is the same as the machine's.

struct GpuView {
	int eye[2];             // whose picture each part is: the first at the left, the second right of it or over it
	int parts;              // 1 or 2
	bool over;              // both in one place: then their colours have no channel in common
	uint32_t colour[2];     // 0xRRGGBB at full brightness
};

struct Gpu;

// NULL, with why, if it can't be
struct Gpu* gpuCreate(GfxDevice* device, char* error, size_t errorSize);
void gpuDestroy(struct Gpu* gpu); // before its device
// Into a target of RGBA8 that's scale times the parts' size
void gpuDraw(struct Gpu* gpu, const struct Vb* vb, const struct GpuView* view, GfxTexture* target, int scale);
