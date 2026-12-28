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
// The second console's battery RAM: from its file, <saves>/<name>.2.srm, and to it when it has changed
void linkReadSave(const char* saveDir, const char* name);
void linkWriteSave(void);
// A state is being made or loaded: from netplay's on, the second console may be somebody else's, and isn't written
void linkState(retro_environment_t environment);
// Before a frame: takes player 2's controls and sets the second console going
// (wanted: RETRO_AV_ENABLE_* of what it gives)
void linkFrame(retro_input_state_t input, int wanted);
// In a second copy: what the first wants of this frame, or -1 to ask the frontend
extern int linkWanted;
