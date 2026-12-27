/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// Draws a game's pictures on the GPU and compares them with the machine's own: at the console's size every dot has to be
// the same, in every way of showing the two eyes. gputest gl|vulkan game.vb [frames [scale picture.ppm frame]], or with
// scenes made at random, which change as they're drawn too: gputest gl|vulkan random scenes seed

#include "gfx-host.h"
#include "gpu/gpu.h"
#include "vb/parts.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct Vb vb;
static uint8_t rom[16 << 20];

static uint32_t tint(uint32_t colour, uint32_t bright) {
	return (colour >> 16) * bright / 255 << 16 | (colour >> 8 & 0xFF) * bright / 255 << 8 | (colour & 0xFF) * bright / 255;
}

static uint32_t wanted(const struct GpuView* view, int x, int y) {
	if (view->over) {
		return tint(view->colour[0], vb.picture[view->eye[0]][y][x]) | tint(view->colour[1], vb.picture[view->eye[1]][y][x]);
	}
	int const part = x / VB_WIDTH;
	return tint(view->colour[part], vb.picture[view->eye[part]][y][x % VB_WIDTH]);
}

static uint32_t seed;

static uint32_t any(void) {
	seed ^= seed << 13;
	seed ^= seed >> 17;
	return seed ^= seed << 5;
}

static int between(int least, int most) {
	return least + (int) (any() % (uint32_t) (most - least + 1));
}

static void put(uint32_t at, uint32_t v) {
	vb.s.vip[at] = (uint8_t) v;
	vb.s.vip[at + 1] = (uint8_t) (v >> 8);
}

static void randomWorld(int n, uint32_t kind) {
	uint32_t const w = 0x3D800 + (uint32_t) n * 32;
	put(w, (any() & 0xCF8F) | kind << 12 | (any() % 64 ? 0 : 0x40));
	put(w + 2, any() % 8 ? (uint32_t) between(-20, 400) : any());
	put(w + 4, (uint32_t) between(-20, 20));
	put(w + 6, any() % 8 ? (uint32_t) between(-40, 240) : any());
	put(w + 14, any() % 4 ? any() % 400 : any());
	put(w + 16, any() % 4 ? any() % 240 : any());
	if (kind == 2 && any() & 1) {
		// Lines with steps a game might have, rather than any at all
		uint32_t const lines = (uint32_t) (vb.s.vip[w + 18] | vb.s.vip[w + 19] << 8) << 1;
		for (uint32_t at = lines & 0x1FFF0, i = 0; i < 224 && at < 0x1D800; i++, at += 16) {
			put(0x20000 + at + 6, (uint32_t) between(212, 811));
			put(0x20000 + at + 8, any() & 1 ? 0 : any() % 200);
		}
	}
}

static void randomScene(int n) {
	struct VbVip* const v = &vb.s.vipRegs;
	vipReset(&vb);
	for (uint32_t i = 0; i < sizeof vb.s.vip; i += 2) {
		put(i, n & 1 && any() & 3 ? 0 : any());
	}
	for (int i = 0; i < 32; i++) {
		int const all = n % 5;
		randomWorld(i, all == 4 ? any() % 4 : all == 3 ? (any() % 8 ? 0 : 3) : (uint32_t) all);
	}
	for (uint32_t i = 0; i < 1024; i++) {
		put(0x3E000 + i * 8, (uint32_t) between(-20, 400));
		put(0x3E002 + i * 8, (any() & 0xC000) | ((uint32_t) between(-15, 15) & 0x3FFF));
		put(0x3E004 + i * 8, (uint32_t) between(-10, 240));
	}
	for (uint32_t i = 0; i < 512; i++) {
		put(0x3DC00 + i * 2, (any() % 4) << 8);
	}
	for (int i = 0; i < 8; i++) {
		v->palettes[i] = any() & 0xFC;
	}
	for (int i = 0; i < 4; i++) {
		v->objects[i] = any() & 1023;
	}
	v->background = any() & 3;
	v->backgroundNow = any() & 3;
	v->brightness[0] = any() & 63;
	v->brightness[1] = any() & 127;
	v->brightness[2] = any() & 63;
	v->dpctrl = 0x202 | (any() & 0x400);
	v->cta = (uint16_t) any();
	v->xpen = true;
	v->stage = 0;
	v->blockAt = VB_NEVER;
	// A few things change while some are drawn, which may take several frames; then one more shows it
	for (int frame = 0; frame < 40; frame++) {
		bool const drawn = frame && !v->drawing;
		for (int i = 1; i <= 40; i++) {
			vipRun(&vb, i * (VB_FRAME / 40) - 1);
			if (n % 3 == 2 && !drawn && any() % 8 == 0) {
				if (any() & 1) {
					put(any() % 0x20000 * 2, any());
				} else {
					randomWorld((int) (any() % 32), any() % 3);
				}
				v->palettes[any() % 8] = any() & 0xFC;
				vb.scenes->written = true;
			}
		}
		vipFrame(&vb);
		if (drawn) {
			break;
		}
	}
}

int main(int argc, char** argv) {
	bool const random = argc > 4 && !strcmp(argv[2], "random");
	seed = random ? (uint32_t) atoi(argv[4]) * 7919 + 1 : 0;
	FILE* const f = random ? fopen("/dev/null", "rb") : argc > 2 ? fopen(argv[2], "rb") : NULL;
	if (!f) {
		printf("gputest gl|vulkan game.vb [frames [scale picture.ppm frame]]\n");
		return 2;
	}
	size_t const size = fread(rom, 1, sizeof rom, f);
	fclose(f);
	int const frames = argc > 3 ? atoi(argv[3]) : 1000, scale = argc > 5 && !random ? atoi(argv[4]) : 1, at = argc > 6 ? atoi(argv[6]) : -1;
	const char* why = NULL;
	char error[512] = "";
	struct GfxOwnHost own = { .vulkan = !strcmp(argv[1], "vulkan"), .application = "gputest" };
	struct GfxHost const host = gfxOwnHost(&own);
	GfxDevice* const device = host.make(host.user, error, sizeof error);
	struct Gpu* const gpu = device ? gpuCreate(device, error, sizeof error) : NULL;
	if (!gpu) {
		printf("no GPU: %s\n", error);
		return 2;
	}
	if ((!random && !vbLoad(&vb, rom, size, &why)) || !vbKeepScenes(&vb, true)) {
		printf("it didn't load: %s\n", why ? why : "memory");
		return 2;
	}
	static const struct GpuView views[] = {
		{ { 0, 1 }, 2, false, { 0xFF0000, 0xFF0000 } }, { { 0, 1 }, 2, true, { 0xFF0000, 0x00FFFF } },
		{ { 1, 0 }, 2, false, { 0xFFFFFF, 0xFFB000 } }, { { 0 }, 1, false, { 0x4D8CFF } },
	};
	GfxTexture* const target = gfxCreateTexture(device, &(struct GfxTextureInfo) { VB_WIDTH * 2 * scale, VB_HEIGHT * scale, GFX_FORMAT_RGBA8, GFX_TEXTURE_TARGET, 1 });
	GfxReadback* const back = gfxCreateReadback(device, (size_t) VB_WIDTH * 2 * scale * VB_HEIGHT * scale * 4);
	long compared = 0, bad = 0, scenes = 0, machines = 0, several = 0, over = 0;
	for (int i = 0; i < frames; i++) {
		if (random) {
			randomScene(i);
		} else {
			vbRun(&vb, i < 200 || i % 50 > 6 ? 0 : i % 100 < 50 ? VB_PAD_START : VB_PAD_A);
		}
		if (!random && i % 7 && i != at) {
			continue;
		}
		for (int eye = 0; eye < VB_EYES; eye++) {
			const struct VbScene* const s = vb.scenes->shown[eye].scene;
			scenes += s != NULL;
			machines += !s;
			several += s && s->memories > 1;
			over += s && vb.scenes->shown[eye].overs;
		}
		const struct GpuView* const view = &views[i == at ? 0 : (random ? i : i / 7) % 4];
		int const width = view->over ? VB_WIDTH : VB_WIDTH * view->parts;
		gpuDraw(gpu, &vb, view, target, scale);
		gfxReadTexture(device, back, target, 0, 0, width * scale, VB_HEIGHT * scale);
		const uint8_t* const got = gfxReadbackWait(device, back);
		if (!got) {
			printf("nothing came back: %s\n", gfxError(device));
			return 1;
		}
		if (i == at) {
			FILE* const o = fopen(argv[5], "wb");
			fprintf(o, "P6 %d %d 255\n", width * scale, VB_HEIGHT * scale);
			for (int n = 0; n < width * scale * VB_HEIGHT * scale; n++) {
				fwrite(got + n * 4, 1, 3, o);
			}
			fclose(o);
		}
		if (scale == 1) {
			compared++;
			long wrong = 0;
			for (int y = 0; y < VB_HEIGHT; y++) {
				for (int x = 0; x < width; x++) {
					const uint8_t* const p = got + (y * width + x) * 4;
					uint32_t const is = (uint32_t) p[0] << 16 | (uint32_t) p[1] << 8 | p[2], want = wanted(view, x, y);
					if (is != want && !wrong++ && bad < 3) {
						printf("frame %d, view %d, %d, %d: %06X, not %06X\n", i, i / 7 % 4, x, y, is, want);
					}
				}
			}
			if (wrong) {
				if (bad < 3) {
					printf("frame %d: %ld dots differ\n", i, wrong);
				}
				bad++;
			}
		}
	}
	printf("%s: %ld pictures compared, %ld differ; eyes from a scene %ld (%ld that changed while drawn, %ld drawn over), as the machine has them %ld\n",
		gfxCaps(device)->renderer, compared, bad, scenes, several, over, machines);
	gfxDestroyReadback(device, back);
	gfxDestroyTexture(device, target);
	gpuDestroy(gpu);
	host.drop(host.user, device);
	return bad != 0;
}
