/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

#include "libretro.h"

#include <stdbool.h>

// The frontend's OpenGL context or Vulkan device, with the GPU renderer (src/gpu) on it

struct Vb;
struct GpuView;

enum Renderer { SOFTWARE, OPENGL, VULKAN };

// As a game loads. False if the frontend won't give one: the software picture it is then.
bool screenAsk(retro_environment_t environ_cb, retro_log_printf_t log_cb, enum Renderer renderer);
// Before a frame is drawn: the frontend has used the context since the last
void screenFrame(void);
// Draws the picture into the frontend's own, at scale times its size. False if there's no GPU renderer now.
bool screenDraw(const struct Vb* vb, const struct GpuView* view, int scale, retro_video_refresh_t video_cb);
