/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "link.h"

#include "pair.h"

#include <stdio.h>
#include <string.h>

// Called in the second copy by the first, and in the first by itself: its end of the cable
RETRO_API void retro_arq_vb_together(struct ArqCableShared* shared, unsigned side) {
	vbSetCable(linkConsole(), arqCableTogether(shared, side));
}

#if defined(ARQ_VB_PAIR)
ARQ_PAIR_CORE(arq_vb_together);

static const char* pairOption(const char* key) {
	return !strcmp(key, "arq_vb_link_mode") ? "off" : !strcmp(key, "arq_vb_rumble") ? "disabled" : NULL;
}

// Player 2's controls as they were when the frame began
static int16_t buttons[16], stick[2];

static int16_t pairInput(unsigned port, unsigned device, unsigned index, unsigned id) {
	return port ? 0 : device == RETRO_DEVICE_JOYPAD && id < 16 ? buttons[id] :
		device == RETRO_DEVICE_ANALOG && index == RETRO_DEVICE_INDEX_ANALOG_RIGHT && id < 2 ? stick[id] : 0;
}

bool linkStart(retro_environment_t environment, const struct retro_game_info* game, const char* saveDir, char* error, size_t errorSize) {
	struct ArqPairSetup const setup = { environment, saveDir, VB_CABLE_AHEAD, VB_SAMPLES_MOST, pairOption, pairInput };
	if (!arqPairStart(&arqPairCore, &setup, game, error, errorSize)) {
		return false;
	}
	retro_arq_vb_together(arqPairCable(), 0);
	return true;
}

void linkStop(void) {
	bool const running = arqPairRunning();
	arqPairStop();
	if (running) {
		retro_arq_vb_together(NULL, 0);
	}
}

void linkFrame(retro_input_state_t input) {
	if (!arqPairRunning()) {
		return;
	}
	for (unsigned i = 0; i < 16; i++) {
		buttons[i] = input(1, RETRO_DEVICE_JOYPAD, 0, i);
	}
	for (unsigned i = 0; i < 2; i++) {
		stick[i] = input(1, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT, i);
	}
	arqPairFrameStart(NULL);
}
#else
bool linkStart(retro_environment_t environment, const struct retro_game_info* game, const char* saveDir, char* error, size_t errorSize) {
	(void) environment;
	(void) game;
	(void) saveDir;
	snprintf(error, errorSize, "this build has no second console");
	return false;
}

void linkStop(void) {
}

void linkFrame(retro_input_state_t input) {
	(void) input;
}
#endif
