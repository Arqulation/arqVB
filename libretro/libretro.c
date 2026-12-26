/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "libretro.h"
#include "files.h"
#include "vb/vb.h"

#include <file/archive_file.h>
#include <lists/string_list.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

// The libretro core

#define EXTENSIONS "vb|vboy|bin"

static retro_environment_t environ_cb;
static retro_video_refresh_t video_cb;
static retro_audio_sample_batch_t audio_batch_cb;
static retro_input_poll_t input_poll_cb;
static retro_input_state_t input_state_cb;
static retro_log_printf_t log_cb;

static struct Vb vb;
static uint32_t romCrc;
static uint32_t video[VB_HEIGHT][VB_WIDTH];

void retro_set_environment(retro_environment_t cb) {
	environ_cb = cb;
	static const struct retro_controller_description pads[] = {
		{ "Pad", RETRO_DEVICE_JOYPAD },
	};
	static const struct retro_controller_info info[] = {
		{ pads, 1 }, { NULL, 0 },
	};
	cb(RETRO_ENVIRONMENT_SET_CONTROLLER_INFO, (void*) info);
	arqVfsSetup(cb);
}

void retro_set_video_refresh(retro_video_refresh_t cb) {
	video_cb = cb;
}

void retro_set_audio_sample(retro_audio_sample_t cb) {
	(void) cb;
}

void retro_set_audio_sample_batch(retro_audio_sample_batch_t cb) {
	audio_batch_cb = cb;
}

void retro_set_input_poll(retro_input_poll_t cb) {
	input_poll_cb = cb;
}

void retro_set_input_state(retro_input_state_t cb) {
	input_state_cb = cb;
}

void retro_init(void) {
	struct retro_log_callback log;
	log_cb = environ_cb(RETRO_ENVIRONMENT_GET_LOG_INTERFACE, &log) ? log.log : NULL;
}

void retro_deinit(void) {
}

unsigned retro_api_version(void) {
	return RETRO_API_VERSION;
}

void retro_get_system_info(struct retro_system_info* info) {
	memset(info, 0, sizeof *info);
	info->library_name = "arqVB";
	info->library_version = ARQ_VB_VERSION;
	info->valid_extensions = EXTENSIONS;
	info->need_fullpath = false;
	info->block_extract = false;
}

void retro_get_system_av_info(struct retro_system_av_info* info) {
	memset(info, 0, sizeof *info);
	info->geometry = (struct retro_game_geometry) { VB_WIDTH, VB_HEIGHT, VB_WIDTH, VB_HEIGHT, (float) VB_WIDTH / VB_HEIGHT };
	info->timing.fps = (double) VB_HZ / VB_FRAME;
	info->timing.sample_rate = (double) VB_HZ / VB_SAMPLE;
}

void retro_set_controller_port_device(unsigned port, unsigned device) {
	(void) port;
	(void) device;
}

void retro_reset(void) {
	vbReset(&vb);
}

// The second D-pad has no place yet: docs/ROADMAP.md
static const struct { uint16_t button; uint8_t id; const char* name; } buttons[] = {
	{ VB_PAD_LEFT_UP, RETRO_DEVICE_ID_JOYPAD_UP, "Left D-Pad Up" },
	{ VB_PAD_LEFT_DOWN, RETRO_DEVICE_ID_JOYPAD_DOWN, "Left D-Pad Down" },
	{ VB_PAD_LEFT_LEFT, RETRO_DEVICE_ID_JOYPAD_LEFT, "Left D-Pad Left" },
	{ VB_PAD_LEFT_RIGHT, RETRO_DEVICE_ID_JOYPAD_RIGHT, "Left D-Pad Right" },
	{ VB_PAD_A, RETRO_DEVICE_ID_JOYPAD_A, "A" },
	{ VB_PAD_B, RETRO_DEVICE_ID_JOYPAD_B, "B" },
	{ VB_PAD_L, RETRO_DEVICE_ID_JOYPAD_L, "L" },
	{ VB_PAD_R, RETRO_DEVICE_ID_JOYPAD_R, "R" },
	{ VB_PAD_SELECT, RETRO_DEVICE_ID_JOYPAD_SELECT, "Select" },
	{ VB_PAD_START, RETRO_DEVICE_ID_JOYPAD_START, "Start" },
};
enum { BUTTONS = sizeof buttons / sizeof *buttons };

void retro_run(void) {
	input_poll_cb();
	uint16_t pad = 0;
	for (int i = 0; i < BUTTONS; i++) {
		pad |= input_state_cb(0, RETRO_DEVICE_JOYPAD, 0, buttons[i].id) ? buttons[i].button : 0;
	}
	vbRun(&vb, pad);
	for (int y = 0; y < VB_HEIGHT; y++) {
		for (int x = 0; x < VB_WIDTH; x++) {
			video[y][x] = (uint32_t) vb.picture[0][y][x] << 16;
		}
	}
	video_cb(video, VB_WIDTH, VB_HEIGHT, sizeof *video);
	audio_batch_cb(*vb.sound, vb.samples);
}

// The first game in an archive, for the caller to free
static uint8_t* unpack(const char* archive, size_t* size) {
	struct string_list* const games = file_archive_get_file_list(archive, EXTENSIONS);
	char inner[4096];
	void* data = NULL;
	int64_t length = 0;
	if (games && games->size &&
		(size_t) snprintf(inner, sizeof inner, "%s#%s", archive, games->elems[0].data) < sizeof inner) {
		file_archive_compressed_read(inner, &data, NULL, &length);
	}
	if (games) {
		string_list_free(games);
	}
	*size = data && length > 0 ? (size_t) length : 0;
	return data;
}

static bool loadCartridge(const struct retro_game_info* game, const char** why) {
	uint8_t* own = NULL;
	const uint8_t* data = game->data;
	size_t size = game->size;
	if (game->path && (arqHasExtension(game->path, "zip") || arqHasExtension(game->path, "7z"))) {
		data = own = unpack(game->path, &size);
	} else if (!data && game->path) {
		data = own = arqReadFile(game->path, &size);
	}
	*why = "it can't be read";
	bool const good = data && vbLoad(&vb, data, size, why);
	free(own);
	return good;
}

static void describeInputs(void) {
	static struct retro_input_descriptor descriptors[BUTTONS + 1];
	for (int i = 0; i < BUTTONS; i++) {
		descriptors[i] = (struct retro_input_descriptor) { 0, RETRO_DEVICE_JOYPAD, 0, buttons[i].id, buttons[i].name };
	}
	environ_cb(RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS, descriptors);
}

// The memory achievements see, at the console's own addresses, as rcheevos' map has them
static void describeMemory(void) {
	static struct retro_memory_descriptor memory[] = {
		{ .flags = RETRO_MEMDESC_SYSTEM_RAM, .ptr = vb.s.wram, .start = 0x05000000, .len = VB_WRAM },
		{ .flags = RETRO_MEMDESC_SAVE_RAM, .ptr = vb.s.sram, .start = 0x06000000, .len = VB_SRAM },
	};
	struct retro_memory_map map = { memory, 2 };
	environ_cb(RETRO_ENVIRONMENT_SET_MEMORY_MAPS, &map);
}

bool retro_load_game(const struct retro_game_info* game) {
	enum retro_pixel_format format = RETRO_PIXEL_FORMAT_XRGB8888;
	if (!game || !environ_cb(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &format)) {
		return false;
	}
	const char* why = NULL;
	if (!loadCartridge(game, &why)) {
		arqLoadError(environ_cb, log_cb, "arqVB", "The game didn't load: %s.", why);
		return false;
	}
	romCrc = (uint32_t) crc32(0, vb.rom, vb.romSize);
	describeInputs();
	describeMemory();
	return true;
}

bool retro_load_game_special(unsigned type, const struct retro_game_info* info, size_t count) {
	(void) type;
	(void) info;
	(void) count;
	return false;
}

void retro_unload_game(void) {
	vbFree(&vb);
}

unsigned retro_get_region(void) {
	return RETRO_REGION_NTSC;
}

// A state is a mark, a version and the game's checksum, then the machine's struct as it stands
#define STATE_MARK 0x42565141u  // "AQVB"
#define STATE_VERSION 0u        // 0 until the first release: states aren't kept between builds

static void stateHeader(uint32_t header[4]) {
	header[0] = STATE_MARK;
	header[1] = STATE_VERSION;
	header[2] = romCrc;
	header[3] = sizeof vb.s;
}

size_t retro_serialize_size(void) {
	return vb.rom ? 16 + sizeof vb.s : 0;
}

bool retro_serialize(void* data, size_t size) {
	if (!vb.rom || size < 16 + sizeof vb.s) {
		return false;
	}
	uint32_t header[4];
	stateHeader(header);
	memcpy(data, header, 16);
	memcpy((uint8_t*) data + 16, &vb.s, sizeof vb.s);
	return true;
}

bool retro_unserialize(const void* data, size_t size) {
	uint32_t header[4];
	stateHeader(header);
	if (!vb.rom || size < 16 + sizeof vb.s || memcmp(data, header, 16)) {
		return false;
	}
	memcpy(&vb.s, (const uint8_t*) data + 16, sizeof vb.s);
	vbLoaded(&vb);
	return true;
}

void* retro_get_memory_data(unsigned id) {
	return !vb.rom ? NULL : id == RETRO_MEMORY_SAVE_RAM ? vb.s.sram : id == RETRO_MEMORY_SYSTEM_RAM ? vb.s.wram : NULL;
}

size_t retro_get_memory_size(unsigned id) {
	return !vb.rom ? 0 : id == RETRO_MEMORY_SAVE_RAM ? VB_SRAM : id == RETRO_MEMORY_SYSTEM_RAM ? VB_WRAM : 0;
}

void retro_cheat_reset(void) {
}

void retro_cheat_set(unsigned index, bool enabled, const char* code) {
	(void) index;
	(void) enabled;
	(void) code;
}
