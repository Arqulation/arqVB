/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "libretro.h"
#include "files.h"
#include "options.h"
#if ARQ_VB_GPU
#include "gpu/gpu.h"
#include "screen.h"
#endif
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
static uint32_t video[VB_HEIGHT * VB_WIDTH * VB_EYES];

// What the two pictures are shown as
enum View { LEFT, RIGHT, GLASSES, SIDE_BY_SIDE, CROSS_EYED };
static enum View view;
static int scale = 1; // of the picture the GPU draws
static bool faceButtons; // the second D-pad is the face buttons, and A and B the shoulders

// The keys, categories and order are Arqulators' (docs/OPTIONS.md), the same in every arq emulator
static struct retro_core_option_v2_definition optionDefinitions[] = {
#if ARQ_VB_GPU
	{ "arq_vb_renderer", "Renderer", NULL,
		"Software draws the console's own picture. OpenGL and Vulkan draw it again on the GPU, at the Resolution below. "
		"Applies when a game next starts.",
		NULL, "video",
		{ { "Software", NULL }, { "OpenGL", NULL }, { "Vulkan", NULL }, { NULL, NULL } },
		"Software" },
	{ "arq_vb_resolution", "Resolution", NULL,
		"How many times the console's resolution OpenGL and Vulkan draw at. Scaled and rotated backgrounds get sharper; "
		"the rest is drawn dot by dot and looks the same. Applies when a game next starts.",
		NULL, "video",
		{ { "1x", NULL }, { "2x", NULL }, { "3x", NULL }, { "4x", NULL }, { "5x", NULL }, { "6x", NULL }, { "7x", NULL },
			{ "8x", NULL }, { NULL, NULL } },
		"2x" },
#endif
	{ "arq_vb_view", "Picture", NULL,
		"The console shows each eye its own picture. Left Eye and Right Eye: one of them. 3D Glasses: both in one, "
		"for glasses with coloured lenses. Side by Side: both, for a viewer that shows each eye its half. "
		"Cross-Eyed: the two the other way round, to see in 3D by crossing your eyes.",
		NULL, "video",
		{ { "left", "Left Eye" }, { "right", "Right Eye" }, { "glasses", "3D Glasses" }, { "side_by_side", "Side by Side" },
			{ "cross_eyed", "Cross-Eyed" }, { NULL, NULL } },
		"left" },
	{ "arq_vb_glasses", "3D Glasses' Colours", "Glasses' Colours",
		"The lenses of your glasses, the left eye's first.",
		NULL, "video",
		{ { "red_cyan", "Red and Cyan" }, { "red_blue", "Red and Blue" }, { "red_green", "Red and Green" },
			{ "green_magenta", "Green and Magenta" }, { "yellow_blue", "Yellow and Blue" }, { NULL, NULL } },
		"red_cyan" },
	{ "arq_vb_colour", "Colour", NULL,
		"The colour of the picture. Red is the console's own.",
		NULL, "video",
		{ { "red", "Red" }, { "white", "White" }, { "amber", "Amber" }, { "green", "Green" }, { "blue", "Blue" }, { NULL, NULL } },
		"red" },
	{ "arq_vb_right_pad", "Right D-Pad", NULL,
		"The console's pad has a second D-pad, on the right. Right Stick: the right stick is it. Face Buttons: the four "
		"face buttons are it (the right stick too), with B and A on L and R, and the console's L and R on L2 and R2.",
		NULL, "input",
		{ { "stick", "Right Stick" }, { "buttons", "Face Buttons" }, { NULL, NULL } },
		"stick" },
	{ NULL, NULL, NULL, NULL, NULL, NULL, { { NULL, NULL } }, NULL },
};

static struct retro_core_option_v2_category categories[] = {
	{ "video", "Video", "How the two eyes' pictures are shown, and their colour." },
	{ "input", "Input", "Where the pad's second D-pad is." },
	{ NULL, NULL, NULL },
};

static struct retro_core_options_v2 options = { categories, optionDefinitions };

// The glasses' colours show with the glasses, the picture's colour without them
static bool showOptions(void) {
	bool const glasses = optionIs(environ_cb, "arq_vb_view", "glasses");
	struct retro_core_option_display lenses = { "arq_vb_glasses", glasses }, colour = { "arq_vb_colour", !glasses };
	environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &lenses);
	environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &colour);
#if ARQ_VB_GPU
	struct retro_core_option_display resolution = { "arq_vb_resolution", !optionIs(environ_cb, "arq_vb_renderer", "Software") };
	environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &resolution);
#endif
	return true;
}

void retro_set_environment(retro_environment_t cb) {
	environ_cb = cb;
	static const struct retro_controller_description pads[] = {
		{ "Pad", RETRO_DEVICE_JOYPAD },
	};
	static const struct retro_controller_info info[] = {
		{ pads, 1 }, { NULL, 0 },
	};
	cb(RETRO_ENVIRONMENT_SET_CONTROLLER_INFO, (void*) info);
	optionsGive(cb, &options);
	static struct retro_core_options_update_display_callback update = { showOptions };
	cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_UPDATE_DISPLAY_CALLBACK, &update);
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

static struct retro_game_geometry geometry(void) {
	unsigned const width = view >= SIDE_BY_SIDE ? VB_WIDTH * 2 : VB_WIDTH;
	unsigned const s = (unsigned) scale;
	return (struct retro_game_geometry) { width * s, VB_HEIGHT * s, VB_WIDTH * 2 * s, VB_HEIGHT * s, (float) width / VB_HEIGHT };
}

void retro_get_system_av_info(struct retro_system_av_info* info) {
	memset(info, 0, sizeof *info);
	info->geometry = geometry();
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

struct Button {
	uint16_t button;
	uint8_t id;
	const char* name;
};
enum { BUTTONS = 14 };
#define LEFT_AND_MIDDLE \
	{ VB_PAD_LEFT_UP, RETRO_DEVICE_ID_JOYPAD_UP, "Left D-Pad Up" }, \
	{ VB_PAD_LEFT_DOWN, RETRO_DEVICE_ID_JOYPAD_DOWN, "Left D-Pad Down" }, \
	{ VB_PAD_LEFT_LEFT, RETRO_DEVICE_ID_JOYPAD_LEFT, "Left D-Pad Left" }, \
	{ VB_PAD_LEFT_RIGHT, RETRO_DEVICE_ID_JOYPAD_RIGHT, "Left D-Pad Right" }, \
	{ VB_PAD_SELECT, RETRO_DEVICE_ID_JOYPAD_SELECT, "Select" }, \
	{ VB_PAD_START, RETRO_DEVICE_ID_JOYPAD_START, "Start" }

// With the second D-pad on the right stick, and on the face buttons
static const struct Button buttons[2][BUTTONS] = {
	{
		LEFT_AND_MIDDLE,
		{ VB_PAD_A, RETRO_DEVICE_ID_JOYPAD_A, "A" },
		{ VB_PAD_B, RETRO_DEVICE_ID_JOYPAD_B, "B" },
		{ VB_PAD_L, RETRO_DEVICE_ID_JOYPAD_L, "L" },
		{ VB_PAD_R, RETRO_DEVICE_ID_JOYPAD_R, "R" },
	},
	{
		LEFT_AND_MIDDLE,
		{ VB_PAD_RIGHT_UP, RETRO_DEVICE_ID_JOYPAD_X, "Right D-Pad Up" },
		{ VB_PAD_RIGHT_DOWN, RETRO_DEVICE_ID_JOYPAD_B, "Right D-Pad Down" },
		{ VB_PAD_RIGHT_LEFT, RETRO_DEVICE_ID_JOYPAD_Y, "Right D-Pad Left" },
		{ VB_PAD_RIGHT_RIGHT, RETRO_DEVICE_ID_JOYPAD_A, "Right D-Pad Right" },
		{ VB_PAD_A, RETRO_DEVICE_ID_JOYPAD_R, "A" },
		{ VB_PAD_B, RETRO_DEVICE_ID_JOYPAD_L, "B" },
		{ VB_PAD_L, RETRO_DEVICE_ID_JOYPAD_L2, "L" },
		{ VB_PAD_R, RETRO_DEVICE_ID_JOYPAD_R2, "R" },
	},
};

static void describeInputs(void) {
	static struct retro_input_descriptor descriptors[BUTTONS + 3];
	int n = 0;
	for (int i = 0; i < BUTTONS && buttons[faceButtons][i].button; i++) {
		const struct Button* const b = &buttons[faceButtons][i];
		descriptors[n++] = (struct retro_input_descriptor) { 0, RETRO_DEVICE_JOYPAD, 0, b->id, b->name };
	}
	descriptors[n++] = (struct retro_input_descriptor) { 0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT,
		RETRO_DEVICE_ID_ANALOG_X, "Right D-Pad Left and Right" };
	descriptors[n++] = (struct retro_input_descriptor) { 0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT,
		RETRO_DEVICE_ID_ANALOG_Y, "Right D-Pad Up and Down" };
	descriptors[n] = (struct retro_input_descriptor) { 0 };
	environ_cb(RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS, descriptors);
}

static uint16_t readPad(void) {
	enum { PUSHED = 0x4000 };
	uint16_t pad = 0;
	for (int i = 0; i < BUTTONS && buttons[faceButtons][i].button; i++) {
		const struct Button* const b = &buttons[faceButtons][i];
		pad |= input_state_cb(0, RETRO_DEVICE_JOYPAD, 0, b->id) ? b->button : 0;
	}
	int const x = input_state_cb(0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT, RETRO_DEVICE_ID_ANALOG_X);
	int const y = input_state_cb(0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT, RETRO_DEVICE_ID_ANALOG_Y);
	pad |= x < -PUSHED ? VB_PAD_RIGHT_LEFT : x > PUSHED ? VB_PAD_RIGHT_RIGHT : 0;
	pad |= y < -PUSHED ? VB_PAD_RIGHT_UP : y > PUSHED ? VB_PAD_RIGHT_DOWN : 0;
	return pad;
}

static uint32_t colours[VB_EYES][256]; // of each brightness: the last is the colour itself

static void setColours(int eye, uint32_t full) {
	for (uint32_t i = 0; i < 256; i++) {
		uint32_t const r = (full >> 16) * i / 255, g = (full >> 8 & 0xFF) * i / 255, b = (full & 0xFF) * i / 255;
		colours[eye][i] = r << 16 | g << 8 | b;
	}
}

static void readOptions(void) {
	static const struct OptionChoice views[] = {
		{ "left", LEFT }, { "right", RIGHT }, { "glasses", GLASSES }, { "side_by_side", SIDE_BY_SIDE }, { "cross_eyed", CROSS_EYED },
	};
	static const struct OptionChoice tints[] = {
		{ "red", 0xFF0000 }, { "white", 0xFFFFFF }, { "amber", 0xFFB000 }, { "green", 0x33FF33 }, { "blue", 0x4D8CFF },
	};
	static const struct OptionChoice lefts[] = {
		{ "red_cyan", 0xFF0000 }, { "red_blue", 0xFF0000 }, { "red_green", 0xFF0000 }, { "green_magenta", 0x00FF00 },
		{ "yellow_blue", 0xFFFF00 },
	};
	static const struct OptionChoice rights[] = {
		{ "red_cyan", 0x00FFFF }, { "red_blue", 0x0000FF }, { "red_green", 0x00FF00 }, { "green_magenta", 0xFF00FF },
		{ "yellow_blue", 0x0000FF },
	};
#define CHOICE(key, from, otherwise) optionChoice(environ_cb, key, from, sizeof from / sizeof *from, otherwise)
	view = (enum View) CHOICE("arq_vb_view", views, LEFT);
	if (view == GLASSES) {
		setColours(0, (uint32_t) CHOICE("arq_vb_glasses", lefts, 0xFF0000));
		setColours(1, (uint32_t) CHOICE("arq_vb_glasses", rights, 0x00FFFF));
	} else {
		uint32_t const tint = (uint32_t) CHOICE("arq_vb_colour", tints, 0xFF0000);
		setColours(0, tint);
		setColours(1, tint);
	}
#undef CHOICE
	faceButtons = optionIs(environ_cb, "arq_vb_right_pad", "buttons");
}

static void changeOptions(void) {
	bool changed = false;
	if (!environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE, &changed) || !changed) {
		return;
	}
	optionsForget();
	unsigned const width = geometry().base_width;
	bool const face = faceButtons;
	readOptions();
	if (geometry().base_width != width) {
		struct retro_game_geometry now = geometry();
		environ_cb(RETRO_ENVIRONMENT_SET_GEOMETRY, &now);
	}
	if (faceButtons != face) {
		describeInputs();
	}
}

static void drawEye(int eye, uint32_t* to, unsigned pitch) {
	for (int y = 0; y < VB_HEIGHT; y++, to += pitch) {
		for (int x = 0; x < VB_WIDTH; x++) {
			to[x] = colours[eye][vb.picture[eye][y][x]];
		}
	}
}

#if ARQ_VB_GPU
static bool showOnGpu(void) {
	int const first = view == RIGHT || view == CROSS_EYED;
	struct GpuView const v = { { first, !first }, view >= GLASSES ? 2 : 1, view == GLASSES, { colours[first][255], colours[!first][255] } };
	return screenDraw(&vb, &v, scale, video_cb);
}

static void startRenderer(void) {
	static const struct OptionChoice renderers[] = { { "Software", SOFTWARE }, { "OpenGL", OPENGL }, { "Vulkan", VULKAN } };
	enum Renderer const renderer = (enum Renderer) optionChoice(environ_cb, "arq_vb_renderer", renderers, 3, SOFTWARE);
	scale = 1;
	if (renderer != SOFTWARE && vbKeepScenes(&vb, true)) {
		if (screenAsk(environ_cb, log_cb, renderer)) {
			struct retro_variable resolution = { "arq_vb_resolution", NULL };
			int const s = environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &resolution) && resolution.value ? atoi(resolution.value) : 2;
			scale = s < 1 ? 1 : s > 8 ? 8 : s;
		} else {
			vbKeepScenes(&vb, false);
			if (log_cb) {
				log_cb(RETRO_LOG_WARN, "arqVB: the frontend has no such renderer: the software picture is shown.\n");
			}
		}
	}
}
#endif

static void showPicture(void) {
#if ARQ_VB_GPU
	if (vb.scenes && showOnGpu()) {
		return;
	}
#endif
	unsigned const width = view >= SIDE_BY_SIDE ? VB_WIDTH * 2 : VB_WIDTH;
	if (view == GLASSES) {
		// No two lenses share a colour
		uint32_t* to = video;
		for (int y = 0; y < VB_HEIGHT; y++) {
			for (int x = 0; x < VB_WIDTH; x++) {
				*to++ = colours[0][vb.picture[0][y][x]] | colours[1][vb.picture[1][y][x]];
			}
		}
	} else if (view >= SIDE_BY_SIDE) {
		drawEye(view == CROSS_EYED, video, width);
		drawEye(view != CROSS_EYED, video + VB_WIDTH, width);
	} else {
		drawEye(view == RIGHT, video, width);
	}
	video_cb(video, width, VB_HEIGHT, width * sizeof *video);
}

void retro_run(void) {
	changeOptions();
	input_poll_cb();
#if ARQ_VB_GPU
	screenFrame();
#endif
	vbRun(&vb, readPad());
	showPicture();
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
	readOptions();
#if ARQ_VB_GPU
	startRenderer();
#endif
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
