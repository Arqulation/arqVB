/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

#include "libretro.h"
#include "vb/vb.h"

#include <stdbool.h>

// Link Mode Together: a second console in the core, on the other end of the link cable (Arqulators' docs/LINK.md)

// This copy's console, for the cable
struct Vb* linkConsole(void);
bool linkStart(retro_environment_t environment, const struct retro_game_info* game, const char* saveDir, char* error, size_t errorSize);
void linkStop(void);
// Before a frame: takes player 2's controls and sets the second console going
void linkFrame(retro_input_state_t input);
