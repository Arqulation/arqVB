/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "link.h"

#include "pair.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Called in the second copy by the first, and in the first by itself: its end of the cable
RETRO_API void retro_arq_vb_together(struct ArqCableShared* shared, unsigned side) {
	vbSetCable(linkConsole(), arqCableTogether(shared, side));
}

// And what it wants of the next frame
int linkWanted = -1;
static uint16_t otherPressed; // what player 1 has just pressed

RETRO_API void retro_arq_vb_wanted(int wanted, uint16_t pressed) {
	linkWanted = wanted;
	otherPressed = pressed;
}

uint16_t linkPad(uint16_t pad) {
	return pad & ~(pad & ~linkConsole()->s.pad & otherPressed);
}

#if defined(ARQ_VB_PAIR)
ARQ_PAIR_CORE(arq_vb_together);
void arqpair_retro_arq_vb_wanted(int, uint16_t);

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

void* arqpair_retro_get_memory_data(unsigned);

static char saveFile[4096];
static uint8_t* written; // what the file holds, or the RAM as it began
static bool netplay;

void linkReadSave(const char* saveDir, const char* name) {
	uint8_t* const ram = arqPairRunning() ? arqpair_retro_get_memory_data(RETRO_MEMORY_SAVE_RAM) : NULL;
	netplay = false;
	saveFile[0] = '\0';
	if (!ram || !saveDir || !*saveDir || !*name ||
		(size_t) snprintf(saveFile, sizeof saveFile, "%s/%s.2.srm", saveDir, name) >= sizeof saveFile - 4) {
		saveFile[0] = '\0';
		return;
	}
	FILE* const f = fopen(saveFile, "rb");
	if (f) {
		size_t const got = fread(ram, 1, VB_SRAM, f);
		(void) got;
		fclose(f);
	}
	free(written);
	written = malloc(VB_SRAM);
	if (written) {
		memcpy(written, ram, VB_SRAM);
	}
}

void linkWriteSave(void) {
	const uint8_t* const ram = arqPairRunning() ? arqpair_retro_get_memory_data(RETRO_MEMORY_SAVE_RAM) : NULL;
	if (!ram || netplay || !saveFile[0] || !written || !memcmp(ram, written, VB_SRAM)) {
		return;
	}
	// Whole under another name first, so the last save stays until this one is there
	char part[sizeof saveFile + 4];
	snprintf(part, sizeof part, "%s.new", saveFile);
	FILE* const f = fopen(part, "wb");
	if (!f) {
		return;
	}
	bool good = fwrite(ram, 1, VB_SRAM, f) == VB_SRAM;
	good = !fclose(f) && good;
	if (good && !rename(part, saveFile)) {
		memcpy(written, ram, VB_SRAM);
	} else {
		remove(part);
	}
}

void linkState(retro_environment_t environment) {
	int context = RETRO_SAVESTATE_CONTEXT_NORMAL;
	if (!netplay && arqPairRunning() && environment(RETRO_ENVIRONMENT_GET_SAVESTATE_CONTEXT, &context) &&
		context == RETRO_SAVESTATE_CONTEXT_ROLLBACK_NETPLAY) {
		linkWriteSave();
		netplay = true;
	}
}

void linkStop(void) {
	bool const running = arqPairRunning();
	linkWriteSave();
	free(written);
	written = NULL;
	arqPairStop();
	if (running) {
		retro_arq_vb_together(NULL, 0);
	}
}

void linkFrame(retro_input_state_t input, int wanted, uint16_t pad) {
	if (!arqPairRunning()) {
		return;
	}
	arqpair_retro_arq_vb_wanted(wanted, pad & ~linkConsole()->s.pad);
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

void linkReadSave(const char* saveDir, const char* name) {
	(void) saveDir;
	(void) name;
}

void linkWriteSave(void) {
}

void linkState(retro_environment_t environment) {
	(void) environment;
}

void linkFrame(retro_input_state_t input, int wanted, uint16_t pad) {
	(void) pad;
	(void) wanted;
	(void) input;
}
#endif
