// arqVB - (c) 2026 Magnominus
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The core's options, with the core itself built in: where each button of the pad is, and what each way of
// showing the two pictures makes of them.

#include "../libretro/libretro.c"

static const char* chosen[4][2] = { { "arq_vb_view" }, { "arq_vb_glasses" }, { "arq_vb_colour" }, { "arq_vb_right_pad" } };
static bool changed;
static unsigned geometries;
static int held = -1, stickX, stickY;
static int wrong;

static void check(bool good, const char* what, unsigned got, unsigned wanted) {
	if (!good) {
		printf("%s: %X, not %X\n", what, got, wanted);
		wrong++;
	}
}

static bool environment(unsigned command, void* data) {
	switch (command) {
	case RETRO_ENVIRONMENT_GET_VARIABLE: {
		struct retro_variable* const v = data;
		for (int i = 0; i < 4; i++) {
			if (!strcmp(v->key, chosen[i][0])) {
				v->value = chosen[i][1];
			}
		}
		return v->value != NULL;
	}
	case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
		*(bool*) data = changed;
		changed = false;
		return true;
	case RETRO_ENVIRONMENT_SET_GEOMETRY:
		geometries++;
		return true;
	default:
		return false;
	}
}

static int16_t input(unsigned port, unsigned device, unsigned index, unsigned id) {
	if (device == RETRO_DEVICE_ANALOG && index == RETRO_DEVICE_INDEX_ANALOG_RIGHT) {
		return (int16_t) (id == RETRO_DEVICE_ID_ANALOG_X ? stickX : stickY);
	}
	return port == 0 && device == RETRO_DEVICE_JOYPAD && (int) id == held;
}

static void choose(const char* view, const char* glasses, const char* colour, const char* pad) {
	chosen[0][1] = view;
	chosen[1][1] = glasses;
	chosen[2][1] = colour;
	chosen[3][1] = pad;
	changed = true;
	changeOptions();
}

static void pads(const char* layout, const uint16_t wanted[16]) {
	choose("left", "red_cyan", "red", layout);
	unsigned all = 0;
	for (held = 0; held < 16; held++) {
		unsigned const got = readPad();
		char what[64];
		snprintf(what, sizeof what, "%s, button %d", layout, held);
		check(got == wanted[held], what, got, wanted[held]);
		all |= got;
	}
	held = -1;
	static const struct { int x, y; uint16_t pad; } ways[] = {
		{ -0x7FFF, 0, VB_PAD_RIGHT_LEFT }, { 0x7FFF, 0, VB_PAD_RIGHT_RIGHT }, { 0, -0x7FFF, VB_PAD_RIGHT_UP },
		{ 0, 0x7FFF, VB_PAD_RIGHT_DOWN }, { 0x5000, 0x5000, VB_PAD_RIGHT_RIGHT | VB_PAD_RIGHT_DOWN }, { 0x1000, -0x1000, 0 },
	};
	for (unsigned i = 0; i < sizeof ways / sizeof *ways; i++) {
		stickX = ways[i].x;
		stickY = ways[i].y;
		check(readPad() == ways[i].pad, "the right stick", readPad(), ways[i].pad);
		all |= readPad();
	}
	stickX = stickY = 0;
	check(all == 0xFFFC, "all the buttons", all, 0xFFFC);
}

static const uint32_t* shown;
static unsigned shownWidth, shownHeight;

static void picture(const void* data, unsigned width, unsigned height, size_t pitch) {
	shown = data;
	shownWidth = width;
	shownHeight = height;
	check(pitch == width * 4, "the pitch", (unsigned) pitch, width * 4);
}

static void look(const char* view, const char* glasses, const char* colour, unsigned width, uint32_t first, uint32_t last) {
	choose(view, glasses, colour, "stick");
	// The left eye is full on, the right one at 0x80
	memset(vb.picture[0], 0xFF, sizeof vb.picture[0]);
	memset(vb.picture[1], 0x80, sizeof vb.picture[1]);
	showPicture();
	check(shownWidth == width && shownHeight == VB_HEIGHT, view, shownWidth, width);
	first |= 0xFF000000;
	last |= 0xFF000000;
	check(shown[0] == first, view, shown[0], first);
	check(shown[shownWidth * shownHeight - 1] == last, glasses, shown[shownWidth * shownHeight - 1], last);
	struct retro_system_av_info info;
	retro_get_system_av_info(&info);
	check(info.geometry.base_width == width && info.geometry.max_width >= width, "the geometry", info.geometry.base_width, width);
}

int main(void) {
	environ_cb = environment;
	input_state_cb = input;
	video_cb = picture;
	readOptions();
	// In libretro's order: B, Y, Select, Start, Up, Down, Left, Right, A, X, L, R, L2, R2, L3, R3
	pads("stick", (const uint16_t[16]) { VB_PAD_B, 0, VB_PAD_SELECT, VB_PAD_START, VB_PAD_LEFT_UP, VB_PAD_LEFT_DOWN, VB_PAD_LEFT_LEFT,
		VB_PAD_LEFT_RIGHT, VB_PAD_A, 0, VB_PAD_L, VB_PAD_R, 0, 0, 0, 0 });
	pads("buttons", (const uint16_t[16]) { VB_PAD_RIGHT_DOWN, VB_PAD_RIGHT_LEFT, VB_PAD_SELECT, VB_PAD_START, VB_PAD_LEFT_UP,
		VB_PAD_LEFT_DOWN, VB_PAD_LEFT_LEFT, VB_PAD_LEFT_RIGHT, VB_PAD_RIGHT_RIGHT, VB_PAD_RIGHT_UP, VB_PAD_B, VB_PAD_A, VB_PAD_L,
		VB_PAD_R, 0, 0 });
	look("left", "red_cyan", "red", VB_WIDTH, 0xFF0000, 0xFF0000);
	look("right", "red_cyan", "white", VB_WIDTH, 0x808080, 0x808080);
	look("glasses", "red_cyan", "white", VB_WIDTH, 0xFF8080, 0xFF8080);
	look("glasses", "red_blue", "red", VB_WIDTH, 0xFF0080, 0xFF0080);
	look("glasses", "red_green", "red", VB_WIDTH, 0xFF8000, 0xFF8000);
	look("glasses", "green_magenta", "red", VB_WIDTH, 0x80FF80, 0x80FF80);
	look("glasses", "yellow_blue", "red", VB_WIDTH, 0xFFFF80, 0xFFFF80);
	check(geometries == 0, "changes of size", geometries, 0);
	look("side_by_side", "red_cyan", "red", VB_WIDTH * 2, 0xFF0000, 0x800000);
	look("cross_eyed", "red_cyan", "red", VB_WIDTH * 2, 0x800000, 0xFF0000);
	look("left", "red_cyan", "green", VB_WIDTH, 0x33FF33, 0x33FF33);
	check(geometries == 2, "changes of size", geometries, 2);
	// Without options, the console's own red for the left eye
	look(NULL, NULL, NULL, VB_WIDTH, 0xFF0000, 0xFF0000);
	printf(wrong ? "%d wrong\n" : "all passed\n", wrong);
	return wrong != 0;
}
