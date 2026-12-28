// arqVB - (c) 2026 Magnominus
// SPDX-License-Identifier: GPL-2.0-or-later
//
// What frontends do with a core's states: run-ahead of 1 to 4 frames, on one core and with a second one, netplay's
// going back over frames guessed wrong, states that aren't right, resets and starting over. Each has to give the
// pictures, sound and states of a game that was simply played.
//
//     aheadtest core.so game.vb [frames [option=value...]]

#include "libretro.h"

#include <dlfcn.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

struct Core {
	bool (*load)(const struct retro_game_info*);
	void (*init)(void), (*deinit)(void), (*unload)(void), (*run)(void), (*reset)(void);
	size_t (*size)(void);
	bool (*save)(void*, size_t), (*restore)(const void*, size_t);
	void* (*memory)(unsigned);
	size_t (*memorySize)(unsigned);
};

enum { MOST = 3000 };
static int av = 3;
static char** options;
static int optionCount;
static uint16_t buttons;
static uint64_t picture, sound;
static int pictures;
static struct { uint64_t picture, sound, state; } was[MOST + 8];
static int failures;

static uint64_t sum(uint64_t h, const void* data, size_t size) {
	const uint8_t* const p = data;
	size_t i = 0;
	for (; i + 8 <= size; i += 8) {
		uint64_t v;
		memcpy(&v, p + i, 8);
		h = (h ^ v) * UINT64_C(0x9E3779B97F4A7C15);
		h ^= h >> 29;
	}
	for (; i < size; i++) {
		h = (h ^ p[i]) * UINT64_C(0x100000001B3);
	}
	return h;
}

static void fail(const char* format, ...) {
	va_list v;
	va_start(v, format);
	if (failures++ < 12) {
		printf("  WRONG: ");
		vprintf(format, v);
		printf("\n");
	}
	va_end(v);
}

static bool environment(unsigned cmd, void* data) {
	switch (cmd) {
	case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
		return true;
	case RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE:
		*(int*) data = av;
		return true;
	case RETRO_ENVIRONMENT_GET_VARIABLE: {
		struct retro_variable* const v = data;
		for (int i = 0; i < optionCount; i++) {
			size_t const n = strlen(v->key);
			if (!strncmp(options[i], v->key, n) && options[i][n] == '=') {
				v->value = options[i] + n + 1;
				return true;
			}
		}
		return false;
	}
	default:
		return false;
	}
}

static void video(const void* data, unsigned width, unsigned height, size_t pitch) {
	if (!(av & 1) || !data) {
		return;
	}
	picture = 1;
	pictures++;
	for (unsigned y = 0; y < height; y++) {
		picture = sum(picture, (const uint8_t*) data + y * pitch, width * 4);
	}
}

static size_t batch(const int16_t* data, size_t frames) {
	if (av & 2) {
		sound = sum(sound, data, frames * 4);
	}
	return frames;
}

static void sample(int16_t l, int16_t r) {
	(void) l;
	(void) r;
}

static void poll(void) {
}

static int16_t input(unsigned port, unsigned device, unsigned index, unsigned id) {
	(void) index;
	return device == RETRO_DEVICE_JOYPAD && id < 16 ? (buttons >> (id ^ port)) & 1 : 0;
}

// What's down in a frame: something else every 24
static uint16_t down(int frame) {
	uint32_t x = (uint32_t) (frame / 24) * 2654435761u;
	x ^= x >> 15;
	return x & 3 ? (uint16_t) (1u << (x >> 8 & 15)) : 0;
}

static struct Core open_(const char* path) {
	void* const lib = dlopen(path, RTLD_NOW | RTLD_LOCAL);
	if (!lib) {
		printf("%s\n", dlerror());
		exit(2);
	}
	struct Core c;
	void (*set)(void*);
#define GET(to, name) *(void**) &(to) = dlsym(lib, name)
	GET(set, "retro_set_environment"); set(environment);
	GET(c.init, "retro_init"); c.init();
	GET(set, "retro_set_video_refresh"); set(video);
	GET(set, "retro_set_audio_sample"); set(sample);
	GET(set, "retro_set_audio_sample_batch"); set(batch);
	GET(set, "retro_set_input_poll"); set(poll);
	GET(set, "retro_set_input_state"); set(input);
	GET(c.load, "retro_load_game"); GET(c.unload, "retro_unload_game"); GET(c.deinit, "retro_deinit");
	GET(c.run, "retro_run"); GET(c.reset, "retro_reset"); GET(c.size, "retro_serialize_size");
	GET(c.save, "retro_serialize"); GET(c.restore, "retro_unserialize");
	GET(c.memory, "retro_get_memory_data"); GET(c.memorySize, "retro_get_memory_size");
	return c;
}

static void frame(const struct Core* c, uint16_t pad, int enable) {
	av = enable;
	buttons = pad;
	sound = 1;
	c->run();
	av = 3;
}

static double now(void) {
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

static uint8_t* state;
static size_t size;

static uint64_t stateNow(const struct Core* c) {
	if (!c->save(state, size)) {
		fail("no state was made");
	}
	return sum(1, state, size);
}

static void start(const struct Core* c, const struct retro_game_info* game) {
	c->unload();
	if (!c->load(game)) {
		printf("the game didn't load again\n");
		exit(2);
	}
}

int main(int argc, char** argv) {
	if (argc < 3) {
		printf("aheadtest core.so game.vb [frames [option=value...]]\n");
		return 2;
	}
	int const frames = argc > 3 ? atoi(argv[3]) : 600;
	options = argv + 4;
	optionCount = argc > 4 ? argc - 4 : 0;
	FILE* f = fopen(argv[2], "rb");
	static uint8_t rom[16 << 20];
	if (!f || frames > MOST || frames < 100) {
		return 2;
	}
	size_t const romSize = fread(rom, 1, sizeof rom, f);
	fclose(f);
	struct retro_game_info const game = { "game.vb", rom, romSize, NULL };
	struct Core const c = open_(argv[1]);
	if (!c.load(&game)) {
		return 2;
	}
	size = c.size();
	// A blended picture has the last one shown in it, which going back and a second core change
	bool blends = false;
	for (int i = 0; i < optionCount; i++) {
		blends |= !strcmp(options[i], "arq_vb_blend=enabled");
	}
	state = malloc(size + 64);
	uint8_t* const kept = malloc(size + 64);

	// Simply played
	for (int i = 0; i < frames + 8; i++) {
		frame(&c, down(i), 3);
		was[i].picture = picture;
		was[i].sound = sound;
		was[i].state = stateNow(&c);
	}

	printf("played %016llX ", (unsigned long long) sum(1, was, (size_t) frames * sizeof *was));

	// The same from a new start, each frame's state made and put back at once, at an address that isn't even
	start(&c, &game);
	for (int i = 0; i < frames; i++) {
		frame(&c, down(i), 3);
		if (picture != was[i].picture || sound != was[i].sound || !c.save(kept + 1, size) ||
			!c.restore(kept + 1, size)) {
			fail("frame %d after a new start, with states put back", i);
		}
	}
	if (stateNow(&c) != was[frames - 1].state) {
		fail("the state after %d frames with states put back", frames);
	}

	// Run-ahead on one core
	for (int ahead = 1; ahead <= 4; ahead++) {
		start(&c, &game);
		for (int i = 0; i < frames; i++) {
			frame(&c, down(i), 2);
			if (sound != was[i].sound) {
				fail("run-ahead %d: the sound of frame %d", ahead, i);
			}
			c.save(kept, size);
			for (int j = 1; j < ahead; j++) {
				frame(&c, down(i), 0);
			}
			pictures = 0;
			frame(&c, down(i), 1);
			if (pictures != 1 || (down(i + ahead) == down(i) && (!blends || (i && down(i - 1) == down(i))) && picture != was[i + ahead].picture)) {
				fail("run-ahead %d: the picture at frame %d", ahead, i);
			}
			if (!c.restore(kept, size) || (i % 16 == 0 && stateNow(&c) != was[i].state)) {
				fail("run-ahead %d: the state after frame %d", ahead, i);
			}
		}
	}

	// Netplay: frames run with nothing down, then gone back over with what was, unseen
	start(&c, &game);
	for (int i = 0; i + 8 < frames; i += 7) {
		c.save(kept, size);
		for (int j = 0; j < 7; j++) {
			frame(&c, 0, 3);
		}
		if (!c.restore(kept, size)) {
			fail("a state from before frame %d", i);
		}
		for (int j = 0; j < 7; j++) {
			frame(&c, down(i + j), j == 6 ? 3 : 0);
		}
		if ((picture != was[i + 6].picture && !blends) || sound != was[i + 6].sound || stateNow(&c) != was[i + 6].state) {
			fail("gone back over frames %d to %d", i, i + 6);
		}
	}

	// A second core, given the first one's states
	char other[64];
	snprintf(other, sizeof other, "./ahead-%d.so", (int) getpid());
	FILE* const from = fopen(argv[1], "rb");
	FILE* const to = fopen(other, "wb");
	for (int b; from && to && (b = getc(from)) != EOF;) {
		putc(b, to);
	}
	fclose(from);
	fclose(to);
	struct Core const d = open_(other);
	remove(other);
	if (!d.load(&game)) {
		fail("the second core");
	} else {
		start(&c, &game);
		for (int i = 0; i < frames; i++) {
			frame(&c, down(i), 2);
			if (i % 5 == 0) {
				c.save(kept, size);
				if (!d.restore(kept, size)) {
					fail("a second core didn't take the state after frame %d", i);
				}
				frame(&d, down(i + 1), 3);
				if ((picture != was[i + 1].picture && !blends) || sound != was[i + 1].sound) {
					fail("a second core's frame %d", i + 1);
				}
			}
		}
		d.unload();
	}

	// States that aren't right are refused, and change nothing
	uint64_t const before = stateNow(&c);
	memcpy(kept, state, size);
	if (c.restore(kept, size - 1) || c.restore(kept, 0) || c.restore(kept, 15)) {
		fail("a state cut short was taken");
	}
	for (int at = 0; at < 16; at++) {
		kept[at] ^= 0x10;
		if (c.restore(kept, size)) {
			fail("a state with byte %d of its header changed was taken", at);
		}
		kept[at] ^= 0x10;
	}
	// The second console's size and header, where there is one: after the first's 16 bytes and what they say follows
	uint32_t body;
	memcpy(&body, kept + 12, 4);
	for (size_t at = 16 + body; at < size && at < 16 + body + 20; at++) {
		kept[at] ^= 0x10;
		if (c.restore(kept, size)) {
			fail("a state with byte %zu of the second console's header changed was taken", at - 16 - body);
		}
		kept[at] ^= 0x10;
	}
	if (stateNow(&c) != before) {
		fail("a refused state changed the machine");
	}

	// A reset keeps the battery's RAM, and a state from before it still loads
	size_t const saved = c.memorySize(RETRO_MEMORY_SAVE_RAM);
	uint64_t const battery = sum(1, c.memory(RETRO_MEMORY_SAVE_RAM), saved);
	c.reset();
	if (sum(1, c.memory(RETRO_MEMORY_SAVE_RAM), saved) != battery) {
		fail("a reset changed the battery's RAM");
	}
	for (int i = 0; i < 20; i++) {
		frame(&c, 0, 3);
	}
	if (!c.restore(kept, size) || stateNow(&c) != before) {
		fail("a state from before a reset");
	}

	// How long each takes, at the game's middle
	double t = now(), shown, unseen, saving, restoring;
	enum { TIMES = 100 };
	for (int i = 0; i < TIMES; i++) {
		c.restore(kept, size);
	}
	restoring = (now() - t) / TIMES;
	t = now();
	for (int i = 0; i < TIMES; i++) {
		c.save(state, size);
	}
	saving = (now() - t) / TIMES;
	t = now();
	for (int i = 0; i < TIMES; i++) {
		frame(&c, 0, 3);
	}
	shown = (now() - t) / TIMES;
	c.restore(kept, size);
	t = now();
	for (int i = 0; i < TIMES; i++) {
		frame(&c, 0, 0);
	}
	unseen = (now() - t) / TIMES;
	c.restore(kept, size);
	t = now();
	for (int i = 0; i < TIMES; i++) {
		frame(&c, 0, 2);
		c.save(state, size);
		frame(&c, 0, 1);
		c.restore(state, size);
	}
	printf("%s: ms: frame %.3f, unseen %.3f, save %.3f, load %.3f, with 1 ahead %.3f; state %zu bytes\n", failures ? "WRONG" : "right",
		shown, unseen, saving, restoring, (now() - t) / TIMES, size);
	// Damaged states that get past the header: nothing right is asked of them, but that the core is still there after
	uint32_t seed = 1;
	for (int round = 0; round < 60; round++) {
		c.restore(kept, size);
		memcpy(state, kept, size);
		for (int n = 0; n < 30; n++) {
			seed = seed * 1664525 + 1013904223;
			uint32_t const r = seed >> 4;
			// The registers of either console mostly, and the cable's at the end
			size_t const at = n % 3 == 0 ? r % size : n % 3 == 1 ? size - 1 - r % 2048 : (r & 1 ? size / 2 : 16) + r / 2 % 1400;
			state[at] = (uint8_t) (seed >> 24);
		}
		if (c.restore(state, size)) {
			frame(&c, down(round), 3);
			frame(&c, 0, 3);
		}
	}
	if (!c.restore(kept, size) || stateNow(&c) != before) {
		fail("the machine after damaged states");
	}
	for (int i = 0; i < 5; i++) {
		start(&c, &game);
		frame(&c, down(0), 3);
		if (picture != was[0].picture || sound != was[0].sound || stateNow(&c) != was[0].state) {
			fail("start %d after damaged states", i);
		}
	}
	c.unload();
	c.deinit();
	free(state);
	free(kept);
	return failures != 0;
}
