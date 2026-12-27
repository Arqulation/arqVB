/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// Draws a game's pictures on the GPU and compares them with the machine's own: at the console's size every dot has to be
// the same, in every way of showing the two eyes. gputest gl|vulkan game.vb [frames [scale picture.ppm frame]]

#include "gfx-host.h"
#include "gpu/gpu.h"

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

int main(int argc, char** argv) {
	FILE* const f = argc > 2 ? fopen(argv[2], "rb") : NULL;
	if (!f) {
		printf("gputest gl|vulkan game.vb [frames [scale picture.ppm frame]]\n");
		return 2;
	}
	size_t const size = fread(rom, 1, sizeof rom, f);
	fclose(f);
	int const frames = argc > 3 ? atoi(argv[3]) : 1000, scale = argc > 5 ? atoi(argv[4]) : 1, at = argc > 6 ? atoi(argv[6]) : -1;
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
	if (!vbLoad(&vb, rom, size, &why) || !vbKeepScenes(&vb, true)) {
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
		vbRun(&vb, i < 200 || i % 50 > 6 ? 0 : i % 100 < 50 ? VB_PAD_START : VB_PAD_A);
		if (i % 7 && i != at) {
			continue;
		}
		for (int eye = 0; eye < VB_EYES; eye++) {
			const struct VbScene* const s = vb.scenes->shown[eye].scene;
			scenes += s != NULL;
			machines += !s;
			several += s && s->memories > 1;
			over += s && vb.scenes->shown[eye].overs;
		}
		const struct GpuView* const view = &views[i == at ? 0 : i / 7 % 4];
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
