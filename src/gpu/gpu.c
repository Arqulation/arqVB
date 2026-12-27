/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gpu/gpu.h"

#include "scene.frag.h"
#include "scene.vert.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { BACKGROUND = 3, OBJECT, PICTURE }; // as scene.frag has them, after the worlds' kinds
enum { CORNERS = 6, QUADS_MOST = 2 * (32 + 1024 * 4 + VB_BLOCKS) + VB_OVER };

struct Vertex {
	float at[2];
	int32_t a[4], b[4];
};

struct Show { // scene.frag's
	uint32_t palettes[8];
	uint32_t light[96];
	uint32_t stops[3][4];
	int32_t place[4], look[4];
};

struct Memory {
	GfxTexture* texture;
	uint32_t serial; // the scene it's from
};

struct Gpu {
	GfxDevice* device;
	GfxProgram* program;
	GfxTexture* picture[VB_EYES];
	struct Memory memory[VB_SCENES][VB_BLOCKS];
	GfxTexture* none; // for what's drawn without a memory
	struct Vertex* vertices;
	int count;
	int turned, moved, depth;  // how the part being drawn is shown: see VbLook
};

static uint32_t half(const uint8_t* p) {
	return p[0] | (uint32_t) p[1] << 8;
}

static int32_t extend(uint32_t v, unsigned bits) {
	return (int32_t) (v << (32 - bits)) >> (32 - bits);
}

static GfxTexture* texture(GfxDevice* device, int width, int height, enum GfxFormat format) {
	return gfxCreateTexture(device, &(struct GfxTextureInfo) { width, height, format, GFX_TEXTURE_SAMPLED, 1 });
}

struct Gpu* gpuCreate(GfxDevice* device, char* error, size_t errorSize) {
	struct Gpu* const g = calloc(1, sizeof *g);
	if (!g) {
		snprintf(error, errorSize, "there isn't enough memory");
		return NULL;
	}
	g->device = device;
	g->vertices = malloc(sizeof *g->vertices * QUADS_MOST * CORNERS);
	g->program = gfxCreateProgram(device, &(struct GfxProgramInfo) { .vertex = GFX_CODE(scene_vert), .fragment = GFX_CODE(scene_frag),
		.bindings = { GFX_BIND_TEXTURE, GFX_BIND_TEXTURE, GFX_BIND_UNIFORM }, .name = "scene" });
	g->none = texture(device, 512, 160, GFX_FORMAT_R16UI);
	bool good = g->vertices && g->program && g->none;
	for (int eye = 0; eye < VB_EYES; eye++) {
		g->picture[eye] = texture(device, VB_WIDTH, VB_HEIGHT, GFX_FORMAT_R8);
		good &= g->picture[eye] != NULL;
	}
	if (!good) {
		snprintf(error, errorSize, "%s", gfxError(device));
		gpuDestroy(g);
		return NULL;
	}
	return g;
}

void gpuDestroy(struct Gpu* g) {
	if (!g) {
		return;
	}
	for (int i = 0; i < VB_SCENES; i++) {
		for (int n = 0; n < VB_BLOCKS; n++) {
			if (g->memory[i][n].texture) {
				gfxDestroyTexture(g->device, g->memory[i][n].texture);
			}
		}
	}
	for (int eye = 0; eye < VB_EYES; eye++) {
		if (g->picture[eye]) {
			gfxDestroyTexture(g->device, g->picture[eye]);
		}
	}
	if (g->none) {
		gfxDestroyTexture(g->device, g->none);
	}
	if (g->program) {
		gfxDestroyProgram(g->device, g->program);
	}
	free(g->vertices);
	free(g);
}

// Keeps to the picture's edges, so that a world of any size stays exact on the way through the GPU
static int within(int v, int most) {
	return v < 0 ? 0 : v > most ? most : v;
}

static void quad(struct Gpu* g, int left, int top, int right, int bottom, const int32_t a[4], const int32_t b[4]) {
	left = within(within(left, VB_WIDTH) + g->moved, VB_WIDTH);
	right = within(within(right, VB_WIDTH) + g->moved, VB_WIDTH);
	top = within(top, VB_HEIGHT);
	bottom = within(bottom, VB_HEIGHT);
	if (left >= right || top >= bottom || g->count + CORNERS > QUADS_MOST * CORNERS) {
		return;
	}
	int const x[2] = { left, right }, y[2] = { top, bottom };
	static const uint8_t corners[CORNERS] = { 0, 1, 2, 2, 1, 3 };
	for (int i = 0; i < CORNERS; i++) {
		struct Vertex* const v = &g->vertices[g->count++];
		float const across = (float) x[corners[i] & 1] / (VB_WIDTH / 2) - 1, down = (float) y[corners[i] >> 1] / (VB_HEIGHT / 2) - 1;
		v->at[0] = g->turned == 1 ? down : g->turned ? -down : across;
		v->at[1] = g->turned == 1 ? -across : g->turned ? across : down;
		memcpy(v->a, a, sizeof v->a);
		memcpy(v->b, b, sizeof v->b);
	}
}

static void addWorld(struct Gpu* g, const uint8_t* memory, const uint8_t* w, int eye, int top, int bottom) {
	uint32_t const head = half(w);
	int const kind = head >> 12 & 3;
	int const gp = extend(half(w + 4), 10) * g->depth / LOOK_DEPTH, mp = extend(half(w + 10), 15) * g->depth / LOOK_DEPTH;
	int const gx = extend(half(w + 2), 10) + (eye ? gp : -gp), gy = (int16_t) half(w + 6);
	int const width = (kind == 2 ? (int) (half(w + 14) & 0x3FF) : extend(half(w + 14), 13)) + 1;
	int height = (int16_t) half(w + 16) + 1;
	// But for affine ones, a world always fills the 8 lines it starts in, from there on
	if (kind != 2 && gy >= 0 && height < 8 - (gy & 7)) {
		height = 8 - (gy & 7);
	}
	uint32_t const wide = 1u << (head >> 10 & 3), high = 1u << (head >> 8 & 3);
	uint32_t const across = wide * high > 8 ? 8 / high : wide, base = (head & 15) & ~(across * high - 1);
	int32_t const a[4] = { kind, gx, gy, extend(half(w + 8), 13) + (eye ? mp : -mp) };
	int32_t const b[4] = { extend(half(w + 12), 13), (int32_t) (half(w + 18) << 1),
		(int32_t) (wide | high << 4 | across << 8 | base << 12 | (head & 0x80 ? 1u << 16 : 0)),
		(int32_t) (half(memory + (half(w + 20) << 1)) | (uint32_t) eye << 16 | (uint32_t) within(height, 0x3FFF) << 17) };
	int const end = gy + height;
	quad(g, gx, gy > top ? gy : top, gx + width, end < bottom ? end : bottom, a, b);
}

static void addObjects(struct Gpu* g, const struct VbSceneMemory* m, unsigned group, int eye, int top, int bottom) {
	uint32_t const first = group ? (m->objects[group - 1] + 1u) & 1023 : 0;
	for (uint32_t n = m->objects[group] & 1023;; n = (n - 1) & 1023) {
		const uint8_t* const o = m->memory + 0x1E000 + n * 8;
		uint32_t const eyes = half(o + 2);
		if (eyes & 0x8000 >> eye) {
			int const jp = extend(eyes, 10) * g->depth / LOOK_DEPTH, x = extend(half(o), 10) + (eye ? jp : -jp);
			int const low = half(o + 4) & 0xFF, y = low > VB_HEIGHT ? low - 256 : low;
			int32_t const a[4] = { OBJECT, x, y, (int32_t) half(o + 6) }, b[4] = { 0 };
			quad(g, x, y > top ? y : top, x + 8, y + 8 < bottom ? y + 8 : bottom, a, b);
		}
		if (n == first) {
			return;
		}
	}
}

// What was drawn from one memory, back to front
static void addScene(struct Gpu* g, const struct VbScene* s, int n, int eye) {
	const struct VbSceneMemory* const m = s->memory[n];
	int const from = m->block, to = n + 1 < s->memories ? s->memory[n + 1]->block : VB_BLOCKS;
	for (int block = from; block < to;) {
		int end = block + 1;
		while (end < to && s->background[end] == s->background[block]) {
			end++;
		}
		quad(g, 0, block * 8, VB_WIDTH, end * 8, (int32_t[4]) { BACKGROUND, s->background[block] }, (int32_t[4]) { 0 });
		block = end;
	}
	unsigned group = 3;
	for (int i = 31; i >= 0; i--) {
		const uint8_t* const w = m->memory + 0x1D800 + i * 32;
		uint32_t const head = half(w);
		if (head & 0x40) {
			break;
		}
		if (!(head & 0xC000)) {
			continue;
		}
		if ((head >> 12 & 3) == 3) {
			addObjects(g, m, group, eye, from * 8, to * 8);
			group = (group - 1) & 3;
		} else if (head & 0x8000 >> eye) {
			addWorld(g, m->memory, w, eye, from * 8, to * 8);
		}
	}
}

static void send(struct Gpu* g, const struct VbLook* look, int part, const int32_t place[4], const struct Vb* vb, const struct VbSceneMemory* m, GfxTexture* memory) {
	if (!g->count) {
		return;
	}
	GfxDevice* const d = g->device;
	int const eye = look->eye[part];
	GfxRef uniform, vertices;
	struct Show* const show = gfxStream(d, sizeof *show, 256, &uniform);
	void* const to = gfxStream(d, (size_t) g->count * sizeof *g->vertices, 4, &vertices);
	if (!show || !to) {
		return;
	}
	// (In what order it takes the lines or columns: 1 or 2 for the first of two lines, 3 or 4 of two columns)
	int const turn = look->layout == LOOK_LINES ? 1 + part : look->layout == LOOK_COLUMNS ? 3 + part : 0;
	*show = (struct Show) { .place = { place[0], place[1], place[2], place[3] }, .look = { g->turned, turn, g->moved, g->depth } };
	for (int i = 0; i < 3; i++) {
		uint32_t const c = look->stops[part][i];
		show->stops[i][0] = c >> 16;
		show->stops[i][1] = c >> 8 & 0xFF;
		show->stops[i][2] = c & 0xFF;
	}
	for (int i = 0; i < 8 && m; i++) {
		show->palettes[i] = m->palettes[i];
	}
	for (int i = 0; i < 96; i++) {
		const uint8_t* const l = vb->scenes->shown[eye].light[i];
		show->light[i] = l[0] | (uint32_t) l[1] << 8 | (uint32_t) l[2] << 16 | (uint32_t) l[3] << 24;
	}
	memcpy(to, g->vertices, (size_t) g->count * sizeof *g->vertices);
	struct GfxState state = { .stride = sizeof(struct Vertex), .attributes = {
		{ GFX_FLOAT2, 0, offsetof(struct Vertex, at) }, { GFX_INT4, 1, offsetof(struct Vertex, a) }, { GFX_INT4, 2, offsetof(struct Vertex, b) } } };
	if (look->layout == LOOK_OVER) {
		uint32_t const colour = look->stops[part][2];
		state.noWrite = (colour >> 16 ? 0 : GFX_NO_RED) | (colour >> 8 & 0xFF ? 0 : GFX_NO_GREEN) | (colour & 0xFF ? 0 : GFX_NO_BLUE);
	}
	gfxUse(d, g->program, &state);
	gfxBindTexture(d, 0, memory, (struct GfxSampler) { 0 });
	gfxBindTexture(d, 1, g->picture[eye], (struct GfxSampler) { 0 });
	gfxBindBuffer(d, 2, uniform, sizeof *show);
	gfxBindVertices(d, vertices);
	gfxDraw(d, g->count, 0);
	g->count = 0;
}

void gpuDraw(struct Gpu* g, const struct Vb* vb, const struct VbLook* look, GfxTexture* target, int scale) {
	GfxDevice* const d = g->device;
	bool ready[2] = { false, false };
	int const parts = look->layout == LOOK_ONE ? 1 : 2;
	for (int part = 0; part < parts; part++) {
		int const eye = look->eye[part];
		const struct VbScene* const s = vb->scenes ? vb->scenes->shown[eye].scene : NULL;
		ready[part] = s && s->whole;
		for (int n = 0; ready[part] && n < s->memories; n++) {
			struct Memory* const m = &g->memory[s - vb->scenes->scene][n];
			m->texture = m->texture ? m->texture : texture(d, 512, 160, GFX_FORMAT_R16UI);
			if (!m->texture) {
				ready[part] = false;
			} else if (m->serial != s->serial) {
				gfxUploadTexture(d, m->texture, 0, 0, 512, 160, s->memory[n]->memory, 0);
				m->serial = s->serial;
			}
		}
		if (!ready[part] || vb->scenes->shown[eye].overs) {
			gfxUploadTexture(d, g->picture[eye], 0, 0, VB_WIDTH, VB_HEIGHT, vb->picture[eye], 0);
		}
	}
	int width, height;
	lookSize(look, &width, &height);
	width *= scale;
	height *= scale;
	g->depth = look->depth;
	gfxBeginPass(d, &(struct GfxPass) { .colors = { { target, GFX_CLEAR, false, { 0, 0, 0, 1 } } }, .area = { 0, 0, width, height } });
	for (int part = 0; part < parts; part++) {
		int const eye = look->eye[part];
		bool const turned = look->layout == LOOK_TURNED;
		int const x = turned ? (part ? 512 - 16 - VB_HEIGHT : 16) * scale : look->layout == LOOK_BESIDE ? part * VB_WIDTH * scale : 0;
		int const y = look->layout == LOOK_ABOVE ? part * VB_HEIGHT * scale : 0;
		int const w = turned ? VB_HEIGHT * scale : look->layout == LOOK_BESIDE ? VB_WIDTH * scale : width;
		int const h = look->layout == LOOK_ABOVE ? VB_HEIGHT * scale : height;
		int32_t const place[4] = { x, y, look->layout == LOOK_COLUMNS ? scale * 2 : scale, look->layout == LOOK_LINES ? scale * 2 : scale };
		g->turned = turned ? 1 + part : 0;
		g->moved = eye ? look->apart : -look->apart;
		gfxViewport(d, (float) x, (float) y, (float) w, (float) h);
		gfxScissor(d, x, y, w, h);
		g->count = 0;
		if (!ready[part]) {
			quad(g, 0, 0, VB_WIDTH, VB_HEIGHT, (int32_t[4]) { PICTURE }, (int32_t[4]) { 0 });
			send(g, look, part, place, vb, NULL, g->none);
			continue;
		}
		const struct VbScene* const s = vb->scenes->shown[eye].scene;
		for (int n = 0; n < s->memories; n++) {
			addScene(g, s, n, eye);
			send(g, look, part, place, vb, s->memory[n], g->memory[s - vb->scenes->scene][n].texture);
		}
		for (int n = 0; n < vb->scenes->shown[eye].overs; n++) {
			int const left = vb->scenes->shown[eye].over[n].x, top = vb->scenes->shown[eye].over[n].y;
			quad(g, left, top, left + 1, top + 4, (int32_t[4]) { PICTURE }, (int32_t[4]) { 0 });
		}
		send(g, look, part, place, vb, NULL, g->none);
	}
	gfxEndPass(d);
}
