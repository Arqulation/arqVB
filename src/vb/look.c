/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "vb/look.h"

#include <string.h>

void lookReady(struct VbLook* look) {
	for (int part = 0; part < 2; part++) {
		for (int i = 0; i < 256; i++) {
			int const n = i <= 85 ? 0 : i <= 170 ? 1 : 2, t = i - n * 85;
			uint32_t const from = n ? look->stops[part][n - 1] : 0, to = look->stops[part][n];
			uint32_t c = 0;
			for (int shift = 0; shift < 24; shift += 8) {
				c |= ((from >> shift & 0xFF) * (uint32_t) (85 - t) + (to >> shift & 0xFF) * (uint32_t) t) / 85 << shift;
			}
			look->colours[part][i] = c;
		}
	}
}

void lookSize(const struct VbLook* look, int* width, int* height) {
	bool const wide = look->layout == LOOK_BESIDE || look->layout == LOOK_COLUMNS;
	bool const high = look->layout == LOOK_ABOVE || look->layout == LOOK_LINES;
	*width = look->layout == LOOK_TURNED ? 512 : VB_WIDTH << wide;
	*height = look->layout == LOOK_TURNED ? VB_WIDTH : VB_HEIGHT << high;
}

void lookDraw(const struct VbLook* look, uint8_t (*pictures)[VB_HEIGHT][VB_WIDTH], uint32_t* to) {
	int width, height;
	lookSize(look, &width, &height);
	if (look->layout == LOOK_TURNED) {
		memset(to, 0, (size_t) width * (size_t) height * sizeof *to);
	}
	for (int part = 0; part < (look->layout == LOOK_ONE ? 1 : 2); part++) {
		int const eye = look->eye[part], moved = eye ? -look->apart : look->apart;
		const uint32_t* const colours = look->colours[part];
		for (int y = 0; y < VB_HEIGHT; y++) {
			uint8_t line[VB_WIDTH];
			const uint8_t* from = pictures[eye][y];
			if (moved) {
				int const n = moved < 0 ? -moved : moved;
				memset(line, 0, sizeof line);
				memcpy(line + (moved < 0 ? n : 0), from + (moved < 0 ? 0 : n), (size_t) (VB_WIDTH - n));
				from = line;
			}
			switch (look->layout) {
			case LOOK_COLUMNS:
				for (int x = 0; x < VB_WIDTH; x++) {
					to[y * width + x * 2 + part] = colours[from[x]];
				}
				break;
			case LOOK_TURNED:
				for (int x = 0; x < VB_WIDTH; x++) {
					to[part ? x * width + 511 - 16 - y : (VB_WIDTH - 1 - x) * width + 16 + y] = colours[from[x]];
				}
				break;
			case LOOK_OVER:
				if (part) {
					for (int x = 0; x < VB_WIDTH; x += 8) {
						uint64_t eight;
						memcpy(&eight, from + x, 8);
						for (int i = x; eight && i < x + 8; i++) {
							to[y * width + i] |= colours[from[i]];
						}
					}
					break;
				}
				// fallthrough
			default: {
				int const row = look->layout == LOOK_ABOVE ? y + part * VB_HEIGHT : look->layout == LOOK_LINES ? y * 2 + part : y;
				uint32_t* const out = to + row * width + (look->layout == LOOK_BESIDE ? part * VB_WIDTH : 0);
				for (int x = 0; x < VB_WIDTH; x += 8) {
					// Most of a picture is black, whatever the colours
					uint64_t eight;
					memcpy(&eight, from + x, 8);
					if (!eight) {
						memset(out + x, 0, 8 * sizeof *out);
						continue;
					}
					for (int i = x; i < x + 8; i++) {
						out[i] = colours[from[i]];
					}
				}
				break;
			}
			}
		}
	}
}
