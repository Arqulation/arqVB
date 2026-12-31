/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "libretro.h"
#include "files.h"
#include "link.h"
#include "linkmode.h"
#include "options.h"
#include "pair.h"
#include "patch.h"
#if ARQ_VB_GPU
#include "gpu/gpu.h"
#include "screen.h"
#endif
#include "vb/look.h"

#include <file/archive_file.h>
#include <lists/string_list.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

// The libretro core

#define EXTENSIONS "vb|vboy|bin|u1"

static retro_environment_t environ_cb;
static retro_video_refresh_t video_cb;
static retro_audio_sample_batch_t audio_batch_cb;
static retro_input_poll_t input_poll_cb;
static retro_input_state_t input_state_cb;
static retro_log_printf_t log_cb;

static struct Vb vb;
static uint32_t romCrc;
static uint32_t video[LOOK_WIDEST * LOOK_HIGHEST], both[LOOK_WIDEST * LOOK_HIGHEST * 2];

// What the two pictures are shown as
enum View { LEFT, RIGHT, GLASSES, SIDE_BY_SIDE, SQUEEZED, CROSS_EYED, TOP_AND_BOTTOM, LINES, COLUMNS, CYBERSCOPE };
static struct VbLook look;
static bool squeezed; // both pictures in the shape of one
static int scale = 1; // of the picture the GPU draws
static bool faceButtons; // the second D-pad is the face buttons, and A and B the shoulders
static bool facesHeld; // with R2 held the face buttons are the second D-pad, and not A and B
static bool opposites; // both ways of a D-pad at once get through
static bool blends; // each picture with the one before
static bool blendable; // there's one before, of this game's and just shown
static int wanted = RETRO_AV_ENABLE_VIDEO | RETRO_AV_ENABLE_AUDIO; // of this frame: those ahead or gone back over are run for less
static enum Screens { SCREENS_SIDE, SCREENS_STACKED, SCREENS_FIRST, SCREENS_SECOND } screens; // with two consoles
static bool rumbles;
static int narrow; // how much of the other side each side of the sound has, in quarters

// The keys, categories and order are Arqulators' (docs/OPTIONS.md), the same in every arq emulator
static struct retro_core_option_v2_definition optionDefinitions[] = {
	{ "arq_vb_mirrors", "Mirror Start-up", NULL,
		"The console's mirrors take 4 seconds to get going, and nothing shows until they have. Off: they're steady at once. "
		"Applies on Restart.",
		NULL, "system",
		{ { "disabled", "Off" }, { "enabled", "On" }, { NULL, NULL } },
		"disabled" },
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
		"for glasses with coloured lenses. Side by Side, Top and Bottom and the Interlaced ones: both, for a viewer or a 3D "
		"screen of that kind. Cross-Eyed: the two the other way round, to see in 3D by crossing your eyes.",
		NULL, "video",
		{ { "left", "Left Eye" }, { "right", "Right Eye" }, { "glasses", "3D Glasses" }, { "side_by_side", "Side by Side" },
			{ "side_by_side_half", "Side by Side, Squeezed" }, { "cross_eyed", "Cross-Eyed" }, { "top_and_bottom", "Top and Bottom" },
			{ "lines", "Interlaced Lines" }, { "columns", "Interlaced Columns" }, { "cyberscope", "CyberScope" }, { NULL, NULL } },
		"left" },
	{ "arq_vb_glasses", "3D Glasses' Colours", "Glasses' Colours",
		"The lenses of your glasses, the left eye's first.",
		NULL, "video",
		{ { "red_cyan", "Red and Cyan" }, { "red_blue", "Red and Blue" }, { "red_green", "Red and Green" },
			{ "green_magenta", "Green and Magenta" }, { "yellow_blue", "Yellow and Blue" }, { "amber_blue", "Amber and Blue" },
			{ "cyan_red", "Cyan and Red" }, { NULL, NULL } },
		"red_cyan" },
	{ "arq_vb_apart", "Eye Spacing", NULL,
		"Moves the left eye's picture left and the right eye's right by so many dots, or closer together below 0. It moves "
		"everything nearer or farther at once, to suit your eyes and your screen.",
		NULL, "video",
		{ { "-16", NULL }, { "-12", NULL }, { "-8", NULL }, { "-6", NULL }, { "-4", NULL }, { "-2", NULL }, { "0", NULL }, { "2", NULL },
			{ "4", NULL }, { "6", NULL }, { "8", NULL }, { "12", NULL }, { "16", NULL }, { NULL, NULL } },
		"0" },
#if ARQ_VB_GPU
	{ "arq_vb_depth", "3D Depth", NULL,
		"How far apart near and far things look. Only with OpenGL and Vulkan, and not for pictures a game draws itself.",
		NULL, "video",
		{ { "100", "100%" }, { "75", "75%" }, { "50", "50%" }, { "25", "25%" }, { "0", "0% (Flat)" }, { NULL, NULL } },
		"100" },
#endif
	{ "arq_vb_colour", "Colour", NULL,
		"The colour of the picture. Red is the console's own. The last ones go from one colour to another as the picture gets "
		"brighter; Custom takes three from colours.txt in the system folder's arqVB folder, dark to bright, as in 552200 "
		"CC6600 FFEE88.",
		NULL, "video",
		{ { "red", "Red" }, { "white", "White" }, { "amber", "Amber" }, { "green", "Green" }, { "blue", "Blue" }, { "fire", "Fire" },
			{ "forest", "Forest" }, { "ice", "Ice" }, { "sunset", "Sunset" }, { "custom", "Custom" }, { NULL, NULL } },
		"red" },
	{ "arq_vb_blend", "Frame Blending", NULL,
		"Mixes each picture with the one before, for things a game shows every other frame. Only with the Software renderer.",
		NULL, "video",
		{ { "disabled", "Off" }, { "enabled", "On" }, { NULL, NULL } },
		"disabled" },
	{ "arq_vb_stereo", "Stereo Width", NULL,
		"How far apart the left and right of the sound are. Less is easier on headphones.",
		NULL, "audio",
		{ { "100", "100%" }, { "75", "75%" }, { "50", "50%" }, { "0", "Mono" }, { NULL, NULL } },
		"100" },
	{ "arq_vb_right_pad", "Right D-Pad", NULL,
		"The console's pad has a second D-pad, on the right. Right Stick: the right stick is it. Face Buttons: the four "
		"face buttons are it (the right stick too), with B and A on L and R, and the console's L and R on L2 and R2.",
		NULL, "input",
		{ { "stick", "Right Stick" }, { "buttons", "Face Buttons" }, { NULL, NULL } },
		"stick" },
	{ "arq_vb_face_pad", "Right D-Pad on Face Buttons", NULL,
		"Holding R2, the four face buttons are the right D-pad in their places, and not A and B. With Right D-Pad on Right "
		"Stick only: on Face Buttons they always are.",
		NULL, "input",
		{ { "enabled", "R2 + Face Buttons" }, { "disabled", "Off" }, { NULL, NULL } },
		"enabled" },
	{ "arq_vb_opposites", "Opposite Directions", NULL,
		"Lets left and right, or up and down, be down at once on a D-pad. The console's own can't be, and some games go wrong.",
		NULL, "input",
		{ { "disabled", "Off" }, { "enabled", "On" }, { NULL, NULL } },
		"disabled" },
	{ "arq_vb_rumble", "Rumble Pack", NULL,
		"Plugs in the Rumble Pack that some homebrew games use. The original games don't know it, and it isn't there with Link "
		"Mode on.",
		NULL, "input",
		{ { "disabled", "Off" }, { "enabled", "On" }, { NULL, NULL } },
		"disabled" },
	{ "arq_vb_link_mode", "Link Mode", NULL,
		"Two consoles joined by the link cable, for games that two play. Together: both are here, player 2 on the second "
		"controller. For play over a network each player needs this on, in RetroArch's netplay. The picture is the Software "
		"renderer's. Applies when a game next starts or is reset.",
		NULL, "link",
		{ { "off", "Off" }, { "together", "Together" }, { NULL, NULL } },
		"off" },
	{ "arq_vb_link_screens", "Screen Layout", NULL,
		"Which of the two consoles' pictures show with Link Mode on. The sound is the first one shown's.",
		NULL, "link",
		{ { "side", "Side by Side" }, { "stacked", "Top and Bottom" }, { "player1", "Player 1 Only" }, { "player2", "Player 2 Only" },
			{ NULL, NULL } },
		"side" },
	{ NULL, NULL, NULL, NULL, NULL, NULL, { { NULL, NULL } }, NULL },
};

static struct retro_core_option_v2_category categories[] = {
	{ "system", "System", "The console itself." },
	{ "video", "Video", "How the two eyes' pictures are shown, and their colour." },
	{ "audio", "Audio", "The sound." },
	{ "input", "Input", "Where the pad's second D-pad is." },
	{ "link", "Link", "Two consoles joined by the link cable." },
	{ NULL, NULL, NULL },
};

static struct retro_core_options_v2 options = { categories, optionDefinitions };

static void showOption(const char* key, bool visible) {
	struct retro_core_option_display const d = { key, visible };
	environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, (void*) &d);
}

// The glasses' colours show with the glasses, the picture's colour without them, and what's for two pictures with two
static bool showOptions(void) {
	bool const glasses = optionIs(environ_cb, "arq_vb_view", "glasses");
	bool const both = !optionIs(environ_cb, "arq_vb_view", "left") && !optionIs(environ_cb, "arq_vb_view", "right");
	showOption("arq_vb_glasses", glasses);
	showOption("arq_vb_colour", !glasses);
	showOption("arq_vb_apart", both);
	showOption("arq_vb_link_screens", arqPairRunning());
#if ARQ_VB_GPU
	bool const software = optionIs(environ_cb, "arq_vb_renderer", "Software");
	showOption("arq_vb_resolution", !software);
	showOption("arq_vb_depth", !software && both);
	showOption("arq_vb_blend", software);
#endif
	return true;
}

void retro_set_environment(retro_environment_t cb) {
	environ_cb = cb;
	static const struct retro_controller_description pads[] = {
		{ "Pad", RETRO_DEVICE_JOYPAD },
	};
	static const struct retro_controller_info info[] = {
		{ pads, 1 }, { pads, 1 }, { NULL, 0 },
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
	unsigned const s = (unsigned) scale;
	int width, height;
	lookSize(&look, &width, &height);
	// Only what's shown next to each other is twice as wide as one picture
	float const aspect = look.layout == LOOK_BESIDE && !squeezed ? 2.0f * VB_WIDTH / VB_HEIGHT :
		look.layout == LOOK_TURNED ? (float) width / (float) height : (float) VB_WIDTH / VB_HEIGHT;
	if (arqPairRunning()) {
		bool const side = screens == SCREENS_SIDE, stacked = screens == SCREENS_STACKED;
		return (struct retro_game_geometry) { (unsigned) width << side, (unsigned) height << stacked, LOOK_WIDEST * 2, LOOK_HIGHEST * 2,
			side ? aspect * 2 : stacked ? aspect / 2 : aspect };
	}
	return (struct retro_game_geometry) { (unsigned) width * s, (unsigned) height * s, LOOK_WIDEST * s, LOOK_HIGHEST * s, aspect };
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

static void linkFollow(void);

void retro_reset(void) {
	linkFollow();
	vb.slowMirrors = optionIs(environ_cb, "arq_vb_mirrors", "enabled");
	vbReset(&vb);
	arqPairReset();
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
	static struct retro_input_descriptor descriptors[2 * (BUTTONS + 5) + 1];
	int n = 0;
	for (unsigned port = 0; port < (arqPairRunning() ? 2 : 1); port++) {
		for (int i = 0; i < BUTTONS && buttons[faceButtons][i].button; i++) {
			const struct Button* const b = &buttons[faceButtons][i];
			descriptors[n++] = (struct retro_input_descriptor) { port, RETRO_DEVICE_JOYPAD, 0, b->id, b->name };
		}
		if (facesHeld) {
			descriptors[n++] = (struct retro_input_descriptor) { port, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R2,
				"Face Buttons as Right D-Pad (Hold)" };
		}
		descriptors[n++] = (struct retro_input_descriptor) { port, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT,
			RETRO_DEVICE_ID_ANALOG_X, "Left D-Pad Left and Right" };
		descriptors[n++] = (struct retro_input_descriptor) { port, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT,
			RETRO_DEVICE_ID_ANALOG_Y, "Left D-Pad Up and Down" };
		descriptors[n++] = (struct retro_input_descriptor) { port, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT,
			RETRO_DEVICE_ID_ANALOG_X, "Right D-Pad Left and Right" };
		descriptors[n++] = (struct retro_input_descriptor) { port, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT,
			RETRO_DEVICE_ID_ANALOG_Y, "Right D-Pad Up and Down" };
	}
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
	if (facesHeld && input_state_cb(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R2)) {
		pad &= (uint16_t) ~(VB_PAD_A | VB_PAD_B);
		for (int i = 0; i < BUTTONS; i++) {
			const struct Button* const b = &buttons[1][i];
			bool const way = b->button & (VB_PAD_RIGHT_UP | VB_PAD_RIGHT_DOWN | VB_PAD_RIGHT_LEFT | VB_PAD_RIGHT_RIGHT);
			pad |= way && input_state_cb(0, RETRO_DEVICE_JOYPAD, 0, b->id) ? b->button : 0;
		}
	}
	// Each stick, pushed past halfway, is the D-pad on its side
	static const struct { unsigned index; uint16_t left, right, up, down; } sticks[2] = {
		{ RETRO_DEVICE_INDEX_ANALOG_LEFT, VB_PAD_LEFT_LEFT, VB_PAD_LEFT_RIGHT, VB_PAD_LEFT_UP, VB_PAD_LEFT_DOWN },
		{ RETRO_DEVICE_INDEX_ANALOG_RIGHT, VB_PAD_RIGHT_LEFT, VB_PAD_RIGHT_RIGHT, VB_PAD_RIGHT_UP, VB_PAD_RIGHT_DOWN },
	};
	for (int i = 0; i < 2; i++) {
		int const x = input_state_cb(0, RETRO_DEVICE_ANALOG, sticks[i].index, RETRO_DEVICE_ID_ANALOG_X);
		int const y = input_state_cb(0, RETRO_DEVICE_ANALOG, sticks[i].index, RETRO_DEVICE_ID_ANALOG_Y);
		pad |= x < -PUSHED ? sticks[i].left : x > PUSHED ? sticks[i].right : 0;
		pad |= y < -PUSHED ? sticks[i].up : y > PUSHED ? sticks[i].down : 0;
	}
	for (int i = 0; i < 4 && !opposites; i++) {
		static const uint16_t ways[4] = { VB_PAD_LEFT_LEFT | VB_PAD_LEFT_RIGHT, VB_PAD_LEFT_UP | VB_PAD_LEFT_DOWN,
			VB_PAD_RIGHT_LEFT | VB_PAD_RIGHT_RIGHT, VB_PAD_RIGHT_UP | VB_PAD_RIGHT_DOWN };
		pad &= (pad & ways[i]) == ways[i] ? (uint16_t) ~ways[i] : 0xFFFF;
	}
	return pad;
}

// The player's own colours, dark to bright
static bool ownColours(uint32_t stops[3]) {
	const char* system = NULL;
	char path[4096], text[256];
	if (!environ_cb(RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY, &system) || !system ||
		(size_t) snprintf(path, sizeof path, "%s/arqVB/colours.txt", system) >= sizeof path) {
		return false;
	}
	size_t size;
	uint8_t* const file = arqReadFile(path, &size);
	if (!file) {
		return false;
	}
	size = size < sizeof text ? size : sizeof text - 1;
	memcpy(text, file, size);
	text[size] = 0;
	free(file);
	unsigned c[3];
	if (sscanf(text, " %*[#]%x %*[#]%x %*[#]%x", c, c + 1, c + 2) != 3 && sscanf(text, "%x %x %x", c, c + 1, c + 2) != 3) {
		return false;
	}
	for (int i = 0; i < 3; i++) {
		stops[i] = c[i] & 0xFFFFFF;
	}
	return true;
}

static void plain(uint32_t stops[3], uint32_t full) {
	for (uint32_t i = 1; i <= 3; i++) {
		stops[i - 1] = (full >> 16) * i / 3 << 16 | (full >> 8 & 0xFF) * i / 3 << 8 | (full & 0xFF) * i / 3;
	}
}

static void readOptions(void) {
	static const struct OptionChoice views[] = {
		{ "left", LEFT }, { "right", RIGHT }, { "glasses", GLASSES }, { "side_by_side", SIDE_BY_SIDE }, { "side_by_side_half", SQUEEZED },
		{ "cross_eyed", CROSS_EYED }, { "top_and_bottom", TOP_AND_BOTTOM }, { "lines", LINES }, { "columns", COLUMNS },
		{ "cyberscope", CYBERSCOPE },
	};
	static const enum VbLayout layouts[] = {
		LOOK_ONE, LOOK_ONE, LOOK_OVER, LOOK_BESIDE, LOOK_BESIDE, LOOK_BESIDE, LOOK_ABOVE, LOOK_LINES, LOOK_COLUMNS, LOOK_TURNED,
	};
	static const struct OptionChoice tints[] = {
		{ "red", 0xFF0000 }, { "white", 0xFFFFFF }, { "amber", 0xFFB000 }, { "green", 0x33FF33 }, { "blue", 0x4D8CFF },
	};
	static const struct { const char* name; uint32_t stops[3]; } ramps[] = {
		{ "fire", { 0x7A0000, 0xF06000, 0xFFF0A0 } }, { "forest", { 0x1B4A2A, 0x5F9E3C, 0xDFF5A8 } },
		{ "ice", { 0x103A7A, 0x3FA0D8, 0xE8FBFF } }, { "sunset", { 0x4A1A6A, 0xD84878, 0xFFD890 } },
	};
	static const struct { const char* name; uint32_t eyes[2]; } lenses[] = {
		{ "red_cyan", { 0xFF0000, 0x00FFFF } }, { "red_blue", { 0xFF0000, 0x0000FF } }, { "red_green", { 0xFF0000, 0x00FF00 } },
		{ "green_magenta", { 0x00FF00, 0xFF00FF } }, { "yellow_blue", { 0xFFFF00, 0x0000FF } }, { "amber_blue", { 0xFFA000, 0x0000FF } },
		{ "cyan_red", { 0x00FFFF, 0xFF0000 } },
	};
#define COUNT(a) (sizeof a / sizeof *a)
	enum View const view = (enum View) optionChoice(environ_cb, "arq_vb_view", views, COUNT(views), LEFT);
	look.layout = layouts[view];
	squeezed = view == SQUEEZED;
	look.eye[0] = view == RIGHT || view == CROSS_EYED;
	look.eye[1] = !look.eye[0];
	if (view == GLASSES) {
		unsigned n = 0;
		for (unsigned i = 0; i < COUNT(lenses); i++) {
			n = optionIs(environ_cb, "arq_vb_glasses", lenses[i].name) ? i : n;
		}
		plain(look.stops[0], lenses[n].eyes[0]);
		plain(look.stops[1], lenses[n].eyes[1]);
	} else {
		plain(look.stops[0], (uint32_t) optionChoice(environ_cb, "arq_vb_colour", tints, COUNT(tints), 0xFF0000));
		for (unsigned i = 0; i < COUNT(ramps); i++) {
			if (optionIs(environ_cb, "arq_vb_colour", ramps[i].name)) {
				memcpy(look.stops[0], ramps[i].stops, sizeof look.stops[0]);
			}
		}
		if (optionIs(environ_cb, "arq_vb_colour", "custom")) {
			ownColours(look.stops[0]);
		}
		memcpy(look.stops[1], look.stops[0], sizeof look.stops[1]);
	}
#undef COUNT
	const char* const apart = optionValue(environ_cb, "arq_vb_apart");
	int const dots = apart ? atoi(apart) : 0;
	look.apart = look.layout == LOOK_ONE ? 0 : dots < -16 ? -16 : dots > 16 ? 16 : dots;
	const char* const depth = optionValue(environ_cb, "arq_vb_depth");
	int const percent = depth ? atoi(depth) : 100;
	look.depth = percent < 0 || percent > 100 || look.layout == LOOK_ONE ? LOOK_DEPTH : percent * LOOK_DEPTH / 100;
	static const struct OptionChoice layoutsOfTwo[] = {
		{ "side", SCREENS_SIDE }, { "stacked", SCREENS_STACKED }, { "player1", SCREENS_FIRST }, { "player2", SCREENS_SECOND },
	};
	screens = (enum Screens) optionChoice(environ_cb, "arq_vb_link_screens", layoutsOfTwo, 4, SCREENS_SIDE);
	rumbles = optionIs(environ_cb, "arq_vb_rumble", "enabled");
	lookReady(&look);
	const char* const stereo = optionValue(environ_cb, "arq_vb_stereo");
	int const width = stereo ? atoi(stereo) : 100;
	narrow = width < 0 || width > 100 ? 0 : (100 - width) / 25;
	blends = optionIs(environ_cb, "arq_vb_blend", "enabled");
	faceButtons = optionIs(environ_cb, "arq_vb_right_pad", "buttons");
	facesHeld = !faceButtons && optionIs(environ_cb, "arq_vb_face_pad", "enabled");
	opposites = optionIs(environ_cb, "arq_vb_opposites", "enabled");
}

static void changeOptions(void) {
	wanted = RETRO_AV_ENABLE_VIDEO | RETRO_AV_ENABLE_AUDIO;
	if (linkWanted >= 0) {
		wanted = linkWanted;
	} else if (!environ_cb(RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE, &wanted)) {
		wanted = RETRO_AV_ENABLE_VIDEO | RETRO_AV_ENABLE_AUDIO;
	}
	bool changed = false;
	if (!environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE, &changed) || !changed) {
		return;
	}
	optionsForget();
	arqPairOptionsChanged();
	struct retro_game_geometry const was = geometry();
	bool const face = faceButtons, hold = facesHeld;
	blendable = false; // (the picture before may lack an eye that shows now)
	readOptions();
	struct retro_game_geometry now = geometry();
	if (memcmp(&now, &was, sizeof now)) {
		environ_cb(RETRO_ENVIRONMENT_SET_GEOMETRY, &now);
	}
	if (faceButtons != face || facesHeld != hold) {
		describeInputs();
	}
}

#if ARQ_VB_GPU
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
	if (vb.scenes && screenDraw(&vb, &look, scale, video_cb)) {
		return;
	}
#endif
	static uint8_t before[VB_EYES][VB_HEIGHT][VB_WIDTH], mixed[VB_EYES][VB_HEIGHT][VB_WIDTH];
	if (blends) {
		const uint8_t* const now = **vb.picture;
		uint8_t* const last = **before;
		if (!blendable) {
			memcpy(before, vb.picture, sizeof before);
		}
		for (size_t i = 0; i < sizeof mixed; i++) {
			(**mixed)[i] = (uint8_t) ((now[i] + last[i] + 1) >> 1);
		}
		memcpy(before, vb.picture, sizeof before);
	}
	blendable = blends;
	int width, height;
	lookSize(&look, &width, &height);
	lookDraw(&look, blends ? mixed : vb.picture, video);
	unsigned farWidth, farHeight;
	const uint32_t* const theirs = arqPairRunning() ? arqPairPicture(&farWidth, &farHeight) : NULL;
	if (theirs && screens != SCREENS_FIRST && farWidth == (unsigned) width && farHeight == (unsigned) height) {
		if (screens == SCREENS_SECOND) {
			video_cb(theirs, farWidth, farHeight, farWidth * sizeof *theirs);
			return;
		}
		bool const side = screens == SCREENS_SIDE;
		int const wide = width << side;
		uint32_t* const second = both + (side ? width : width * height);
		for (int y = 0; y < height; y++) {
			memcpy(both + y * wide, video + y * width, (size_t) width * sizeof *video);
			memcpy(second + y * wide, theirs + y * width, (size_t) width * sizeof *video);
		}
		video_cb(both, (unsigned) wide, (unsigned) (side ? height : height * 2), (size_t) wide * sizeof *both);
		return;
	}
	video_cb(video, (unsigned) width, (unsigned) height, (size_t) width * sizeof *video);
}

// Each side with some of the other's
static void showSound(void) {
	size_t frames;
	const int16_t* const theirs = arqPairRunning() && screens == SCREENS_SECOND ? arqPairSound(&frames) : NULL;
	if (theirs) {
		audio_batch_cb(theirs, frames);
		return;
	}
	for (unsigned i = 0; narrow && i < vb.samples; i++) {
		int const l = vb.sound[i][0], r = vb.sound[i][1];
		vb.sound[i][0] = (int16_t) ((l * (8 - narrow) + r * narrow) / 8);
		vb.sound[i][1] = (int16_t) ((r * (8 - narrow) + l * narrow) / 8);
	}
	audio_batch_cb(*vb.sound, vb.samples);
}

static struct retro_rumble_interface motors;
static unsigned was[2]; // how hard they turn

static void stopRumble(void) {
	if (was[0] && motors.set_rumble_state) {
		motors.set_rumble_state(0, RETRO_RUMBLE_STRONG, 0);
		motors.set_rumble_state(0, RETRO_RUMBLE_WEAK, 0);
	}
	was[0] = was[1] = 0;
}

static void showRumble(void) {
	unsigned now[2] = { 0, 0 };
	now[0] = rumbles && !arqPairRunning() ? vbRumble(&vb, &now[1]) : 0;
	now[1] = now[0] ? now[1] : 0;
	if ((now[0] == was[0] && now[1] == was[1]) || (!motors.set_rumble_state && !environ_cb(RETRO_ENVIRONMENT_GET_RUMBLE_INTERFACE, &motors))) {
		return;
	}
	motors.set_rumble_state(0, RETRO_RUMBLE_STRONG, (uint16_t) (was[0] = now[0]));
	motors.set_rumble_state(0, RETRO_RUMBLE_WEAK, (uint16_t) (was[1] = now[1]));
}

// Cheats: what each puts in memory, every frame

struct Cheat {
	uint32_t at, value;
	uint8_t size;
};
static struct Cheat cheats[256];
static int cheatCount;

// "05001234:63", with 2, 4 or 8 digits for the value. Several are apart by a + or a new line.
static void addCheats(const char* code) {
	for (; code && *code && cheatCount < (int) (sizeof cheats / sizeof *cheats); code = strpbrk(code, "+\n;") ? strpbrk(code, "+\n;") + 1 : NULL) {
		unsigned at, value;
		int from = 0, to = 0;
		if (sscanf(code, " %8x%*[ :=?]%n%8x%n", &at, &from, &value, &to) == 2 && (to - from == 2 || to - from == 4 || to - from == 8)) {
			cheats[cheatCount++] = (struct Cheat) { at, value, (uint8_t) ((to - from) / 2) };
		} else if (log_cb) {
			log_cb(RETRO_LOG_WARN, "arqVB: a cheat wasn't understood: it's an address and a value, as in 05001234:63.\n");
		}
	}
}

void retro_run(void) {
	changeOptions();
	input_poll_cb();
#if ARQ_VB_GPU
	screenFrame();
#endif
	for (int i = 0; i < cheatCount; i++) {
		vbPoke(&vb, cheats[i].at, cheats[i].value, cheats[i].size);
	}
	uint16_t const pad = linkPad(readPad());
	arqCableFrameBegin();
	// Of two consoles, one may be all that shows
	bool const pair = arqPairRunning(), pictures = wanted & RETRO_AV_ENABLE_VIDEO, sounds = wanted & RETRO_AV_ENABLE_AUDIO;
	linkFrame(input_state_cb, (pictures && screens != SCREENS_FIRST ? RETRO_AV_ENABLE_VIDEO : 0) |
		(sounds && screens == SCREENS_SECOND ? RETRO_AV_ENABLE_AUDIO : 0), pad);
	vb.unseen = !pictures || (pair && screens == SCREENS_SECOND) ? 3 : look.layout == LOOK_ONE ? (uint8_t) (1 << !look.eye[0]) : 0;
	vbRun(&vb, pad);
	arqCableFrameEnd();
	arqPairFrameEnd();
	static unsigned frames;
	if (++frames % 300 == 0) {
		linkWriteSave();
	}
	if (pictures) {
		showPicture();
	}
	if (sounds) {
		showSound();
	}
	// The motor is for frames that are played, which are heard: one run ahead only to be seen isn't. But a frontend may
	// have its sound off for good
	static unsigned silent;
	silent = sounds ? 0 : silent + 1;
	if (sounds || (pictures && silent > 8)) {
		showRumble();
	}
}

// The first game in an archive, for the caller to free
static uint8_t* unpack(const char* archive, size_t* size, const char** why) {
	struct string_list* const games = file_archive_get_file_list(archive, EXTENSIONS);
	char inner[4096];
	void* data = NULL;
	int64_t length = 0;
	if (games && games->size &&
		(size_t) snprintf(inner, sizeof inner, "%s#%s", archive, games->elems[0].data) < sizeof inner) {
		file_archive_compressed_read(inner, &data, NULL, &length);
		// (An archive needn't have the checksum)
		uint32_t const sum = data && length > 0 ? file_archive_get_file_crc32(inner) : 0;
		if (sum && sum != (uint32_t) crc32(0, data, (uInt) length)) {
			*why = "the archive is damaged";
			free(data);
			data = NULL;
		}
	}
	if (games) {
		string_list_free(games);
	}
	*size = data && length > 0 ? (size_t) length : 0;
	return data;
}

struct Vb* linkConsole(void) {
	return &vb;
}

static bool loadCartridge(const struct retro_game_info* game, const char** why) {
	uint8_t* own = NULL;
	const uint8_t* data = game->data;
	size_t size = game->size;
	*why = "it can't be read";
	if (game->path && (arqHasExtension(game->path, "zip") || arqHasExtension(game->path, "7z"))) {
		data = own = unpack(game->path, &size, why);
	} else if (!data && game->path) {
		data = own = arqReadFile(game->path, &size);
	}
	if (own) {
		// (The frontend sees to the patches of a game it reads itself)
		void* patched = own;
		char name[256];
		int const patches = patchGame(game->path, &patched, &size, name, sizeof name);
		data = own = patched;
		if (patches < 0 && log_cb) {
			log_cb(RETRO_LOG_WARN, "arqVB: %s isn't for this game, or is damaged: it's as it was.\n", name);
		}
	}
	vb.slowMirrors = optionIs(environ_cb, "arq_vb_mirrors", "enabled");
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

static char gameName[512]; // the game's file without folder or extension, for player 2's save

static void nameGame(const char* path) {
	const char* const inside = path ? strstr(path, ".zip#") ? strstr(path, ".zip#") + 5 : strstr(path, ".7z#") ? strstr(path, ".7z#") + 4 : path : "";
	const char* const slash = strrchr(inside, '/');
	snprintf(gameName, sizeof gameName, "%s", slash ? slash + 1 : inside);
	char* const dot = strrchr(gameName, '.');
	if (dot) {
		*dot = '\0';
	}
}

// Starts or stops the second console as Link Mode says. True if that's a change
static bool linkRead(void) {
	bool const wanted = optionIs(environ_cb, "arq_vb_link_mode", "together");
	if (!vb.rom || wanted == arqPairRunning()) {
		return false;
	}
	if (!wanted) {
		linkStop();
		return true;
	}
	struct retro_game_info const game = { .path = "game.vb", .data = vb.rom, .size = vb.romSize };
	const char* saves = NULL;
	char error[256];
	environ_cb(RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY, &saves);
	if (!linkStart(environ_cb, &game, saves, error, sizeof error)) {
		arqLoadError(environ_cb, log_cb, "arqVB", "Link Mode is off: %s.", error);
		return false;
	}
	linkReadSave(saves, gameName);
	return true;
}

static int scaleAlone; // the GPU renderer's, kept while there are two consoles

// The same at a reset, when there's a picture already: with two consoles it's the software's, so the GPU's waits
static void linkFollow(void) {
	if (!linkRead()) {
		return;
	}
#if ARQ_VB_GPU
	if (arqPairRunning() && vb.scenes) {
		scaleAlone = scale;
		vbKeepScenes(&vb, false);
		scale = 1;
	} else if (!arqPairRunning() && scaleAlone && vbKeepScenes(&vb, true)) {
		scale = scaleAlone;
		scaleAlone = 0;
	}
#endif
	struct retro_system_av_info info;
	retro_get_system_av_info(&info);
	environ_cb(RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO, &info);
	describeInputs();
	optionsForget();
	readOptions();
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
	nameGame(game->path);
	linkRead();
#if ARQ_VB_GPU
	if (!arqPairRunning()) {
		startRenderer();
	}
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
	cheatCount = 0;
	blendable = false;
	stopRumble();
	linkStop();
	scaleAlone = 0;
	vbFree(&vb);
}

unsigned retro_get_region(void) {
	return RETRO_REGION_NTSC;
}

// A state is a mark, a version and the game's checksum, then the machine's struct as it stands
#define STATE_MARK 0x42565141u  // "AQVB"
#define STATE_VERSION 1u        // since 0.1. When struct VbState changes, this goes up and older states are converted

static void stateHeader(uint32_t header[4]) {
	header[0] = STATE_MARK;
	header[1] = STATE_VERSION;
	header[2] = romCrc;
	header[3] = sizeof vb.s;
}

size_t retro_serialize_size(void) {
	return vb.rom ? 16 + sizeof vb.s + arqPairStateSize() : 0;
}

bool retro_serialize(void* data, size_t size) {
	if (!vb.rom || size < retro_serialize_size()) {
		return false;
	}
	linkState(environ_cb);
	uint32_t header[4];
	stateHeader(header);
	memcpy(data, header, 16);
	memcpy((uint8_t*) data + 16, &vb.s, sizeof vb.s);
	return !arqPairRunning() || arqPairSave((uint8_t*) data + 16 + sizeof vb.s);
}

bool retro_unserialize(const void* data, size_t size) {
	uint32_t header[4];
	stateHeader(header);
	if (!vb.rom || size < retro_serialize_size() || memcmp(data, header, 16)) {
		return false;
	}
	// The second console's comes after it and its size, and begins the same: looked at before anything changes
	size_t const own = 16 + sizeof vb.s;
	uint32_t const second = (uint32_t) own;
	if (arqPairRunning() && (memcmp((const uint8_t*) data + own, &second, 4) || memcmp((const uint8_t*) data + own + 4, header, 16))) {
		return false;
	}
	linkState(environ_cb);
	memcpy(&vb.s, (const uint8_t*) data + 16, sizeof vb.s);
	vbLoaded(&vb);
	return !arqPairRunning() || arqPairLoad((const uint8_t*) data + own, size - own);
}

void* retro_get_memory_data(unsigned id) {
	return !vb.rom ? NULL : id == RETRO_MEMORY_SAVE_RAM ? vb.s.sram : id == RETRO_MEMORY_SYSTEM_RAM ? vb.s.wram : NULL;
}

size_t retro_get_memory_size(unsigned id) {
	return !vb.rom ? 0 : id == RETRO_MEMORY_SAVE_RAM ? VB_SRAM : id == RETRO_MEMORY_SYSTEM_RAM ? VB_WRAM : 0;
}

void retro_cheat_reset(void) {
	cheatCount = 0;
}

void retro_cheat_set(unsigned index, bool enabled, const char* code) {
	(void) index;
	if (enabled) {
		addCheats(code);
	}
}
