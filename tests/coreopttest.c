// arqVB - (c) 2026 Magnominus
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The core's options, with the core itself built in: where each button of the pad is, and what each way of
// showing the two pictures makes of them.

#include "../libretro/libretro.c"

static const char* chosen[5][2] = { { "arq_vb_view" }, { "arq_vb_glasses" }, { "arq_vb_colour" }, { "arq_vb_right_pad" },
	{ "arq_vb_face_pad", "enabled" } };
static bool changed;
static unsigned geometries;
static int held = -1, stickX, stickY;
static unsigned stick = RETRO_DEVICE_INDEX_ANALOG_RIGHT;
static bool r2;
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
		for (int i = 0; i < 5; i++) {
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
	if (device == RETRO_DEVICE_ANALOG && index == stick) {
		return (int16_t) (id == RETRO_DEVICE_ID_ANALOG_X ? stickX : stickY);
	}
	return port == 0 && device == RETRO_DEVICE_JOYPAD && ((int) id == held || (r2 && id == RETRO_DEVICE_ID_JOYPAD_R2));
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
		// The left stick is the left D-pad in the same way
		stick = RETRO_DEVICE_INDEX_ANALOG_LEFT;
		uint16_t const p = ways[i].pad;
		uint16_t const left = (uint16_t) ((p & VB_PAD_RIGHT_LEFT ? VB_PAD_LEFT_LEFT : 0) | (p & VB_PAD_RIGHT_RIGHT ? VB_PAD_LEFT_RIGHT : 0) |
			(p & VB_PAD_RIGHT_UP ? VB_PAD_LEFT_UP : 0) | (p & VB_PAD_RIGHT_DOWN ? VB_PAD_LEFT_DOWN : 0));
		check(readPad() == left, "the left stick", readPad(), left);
		stick = RETRO_DEVICE_INDEX_ANALOG_RIGHT;
	}
	stickX = stickY = 0;
	check(all == 0xFFFC, "all the buttons", all, 0xFFFC);
}

// Every button with R2 held too
static void padsWithR2(const char* layout, const char* option, const uint16_t wanted[16]) {
	chosen[4][1] = option;
	choose("left", "red_cyan", "red", layout);
	r2 = true;
	for (held = 0; held < 16; held++) {
		char what[64];
		snprintf(what, sizeof what, "%s, R2 %s, button %d", layout, option, held);
		check(readPad() == wanted[held], what, readPad(), wanted[held]);
	}
	held = -1;
	r2 = false;
	chosen[4][1] = "enabled";
}

static const uint32_t* shown;
static unsigned shownWidth, shownHeight;

static void picture(const void* data, unsigned width, unsigned height, size_t pitch) {
	shown = data;
	shownWidth = width;
	shownHeight = height;
	check(pitch == width * 4, "the pitch", (unsigned) pitch, width * 4);
}

static void show(const char* view, const char* glasses, const char* colour, unsigned width, unsigned height, uint32_t first, uint32_t last) {
	choose(view, glasses, colour, "stick");
	// The left eye is full on, the right one at 0x80
	memset(vb.picture[0], 0xFF, sizeof vb.picture[0]);
	memset(vb.picture[1], 0x80, sizeof vb.picture[1]);
	showPicture();
	check(shownWidth == width && shownHeight == height, view, shownWidth, width);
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
	padsWithR2("stick", "enabled", (const uint16_t[16]) { VB_PAD_RIGHT_DOWN, VB_PAD_RIGHT_LEFT, VB_PAD_SELECT, VB_PAD_START,
		VB_PAD_LEFT_UP, VB_PAD_LEFT_DOWN, VB_PAD_LEFT_LEFT, VB_PAD_LEFT_RIGHT, VB_PAD_RIGHT_RIGHT, VB_PAD_RIGHT_UP, VB_PAD_L,
		VB_PAD_R, 0, 0, 0, 0 });
	padsWithR2("stick", "disabled", (const uint16_t[16]) { VB_PAD_B, 0, VB_PAD_SELECT, VB_PAD_START, VB_PAD_LEFT_UP,
		VB_PAD_LEFT_DOWN, VB_PAD_LEFT_LEFT, VB_PAD_LEFT_RIGHT, VB_PAD_A, 0, VB_PAD_L, VB_PAD_R, 0, 0, 0, 0 });
	enum { R = VB_PAD_R };
	padsWithR2("buttons", "enabled", (const uint16_t[16]) { R | VB_PAD_RIGHT_DOWN, R | VB_PAD_RIGHT_LEFT, R | VB_PAD_SELECT,
		R | VB_PAD_START, R | VB_PAD_LEFT_UP, R | VB_PAD_LEFT_DOWN, R | VB_PAD_LEFT_LEFT, R | VB_PAD_LEFT_RIGHT,
		R | VB_PAD_RIGHT_RIGHT, R | VB_PAD_RIGHT_UP, R | VB_PAD_B, R | VB_PAD_A, R | VB_PAD_L, R, R, R });
	show("left", "red_cyan", "red", VB_WIDTH, VB_HEIGHT, 0xFF0000, 0xFF0000);
	show("right", "red_cyan", "white", VB_WIDTH, VB_HEIGHT, 0x808080, 0x808080);
	show("glasses", "red_cyan", "white", VB_WIDTH, VB_HEIGHT, 0xFF8080, 0xFF8080);
	show("glasses", "red_blue", "red", VB_WIDTH, VB_HEIGHT, 0xFF0080, 0xFF0080);
	show("glasses", "red_green", "red", VB_WIDTH, VB_HEIGHT, 0xFF8000, 0xFF8000);
	show("glasses", "green_magenta", "red", VB_WIDTH, VB_HEIGHT, 0x80FF80, 0x80FF80);
	show("glasses", "yellow_blue", "red", VB_WIDTH, VB_HEIGHT, 0xFFFF80, 0xFFFF80);
	check(geometries == 0, "changes of size", geometries, 0);
	show("side_by_side", "red_cyan", "red", VB_WIDTH * 2, VB_HEIGHT, 0xFF0000, 0x800000);
	show("cross_eyed", "red_cyan", "red", VB_WIDTH * 2, VB_HEIGHT, 0x800000, 0xFF0000);
	show("left", "red_cyan", "green", VB_WIDTH, VB_HEIGHT, 0x33FF33, 0x33FF33);
	check(geometries == 2, "changes of size", geometries, 2);
	show("side_by_side_half", "red_cyan", "red", VB_WIDTH * 2, VB_HEIGHT, 0xFF0000, 0x800000);
	check(geometry().aspect_ratio < 1.8f, "the squeezed one's shape", 0, 0);
	show("top_and_bottom", "red_cyan", "fire", VB_WIDTH, VB_HEIGHT * 2, 0xFFF0A0, 0xB53000);
	show("lines", "red_cyan", "red", VB_WIDTH, VB_HEIGHT * 2, 0xFF0000, 0x800000);
	check(shown[VB_WIDTH] == 0x800000, "the second line", shown[VB_WIDTH], 0x800000);
	show("columns", "red_cyan", "red", VB_WIDTH * 2, VB_HEIGHT, 0xFF0000, 0x800000);
	check(shown[1] == 0x800000, "the second column", shown[1], 0x800000);
	show("cyberscope", "red_cyan", "red", 512, VB_WIDTH, 0, 0);
	check(shown[16] == 0xFF0000 && shown[495] == 0x800000 && !shown[240] && !shown[271] && !shown[496], "the CyberScope's", shown[495], 0x800000);
	show("glasses", "amber_blue", "red", VB_WIDTH, VB_HEIGHT, 0xFFA080, 0xFFA080);
	// Cheats: what they put where, and what isn't one
	vb.rom = NULL;
	retro_cheat_set(0, true, "05000010:63+0600_0:1\n05000021 1234");
	retro_cheat_set(1, false, "05000000:01");
	check(cheatCount == 2, "cheats", (unsigned) cheatCount, 2);
	for (int i = 0; i < cheatCount; i++) {
		vbPoke(&vb, cheats[i].at, cheats[i].value, cheats[i].size);
	}
	check(vb.s.wram[0x10] == 0x63 && vb.s.wram[0x20] == 0x34 && vb.s.wram[0x21] == 0x12, "a cheat's byte", vb.s.wram[0x10], 0x63);
	// Without options, the console's own red for the left eye
	show(NULL, NULL, NULL, VB_WIDTH, VB_HEIGHT, 0xFF0000, 0xFF0000);
	printf(wrong ? "%d wrong\n" : "all passed\n", wrong);
	return wrong != 0;
}
