/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

#include "gfx.h"
#include "vb/look.h"

// Draws the console's pictures on the GPU, at a multiple of their size, from the scenes the machine keeps (vbKeepScenes).
// What can't be drawn again, as when the program put dots in the picture itself, is shown as the machine has it. At the
// console's own size every dot is the same as the machine's.

struct Gpu;

// NULL, with why, if it can't be
struct Gpu* gpuCreate(GfxDevice* device, char* error, size_t errorSize);
void gpuDestroy(struct Gpu* gpu); // before its device
// Into a target of RGBA8 that's scale times the look's size
void gpuDraw(struct Gpu* gpu, const struct Vb* vb, const struct VbLook* look, GfxTexture* target, int scale);
