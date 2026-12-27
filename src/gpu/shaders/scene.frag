#version 450
// The VIP's backgrounds and objects, a pixel at a time
precision highp float;
precision highp int;
precision highp usampler2D;
layout(set = 0, binding = 0) uniform usampler2D memory;  // R16UI: from 20000 on, then the characters
layout(set = 0, binding = 1) uniform sampler2D picture;  // R8: the machine's own, in brightness
layout(set = 0, binding = 2, std140) uniform Show {
	uvec4 palettes[2];
	uvec4 light[24]; // the brightness of the four levels for every 4 columns, a byte each
	uvec4 colour;    // red, green and blue at full brightness
	ivec4 place;     // the part's left edge in pixels, and the scale
};
layout(location = 0) flat in ivec4 a;
layout(location = 1) flat in ivec4 b;
layout(location = 0) out vec4 o;

const int BACKGROUND = 3, OBJECT = 4, PICTURE = 5; // and the worlds' own kinds: 0 normal, 1 with each line moved, 2 affine

int read16(int address) {
	int n = address >> 1 & 0xFFFF;
	return int(texelFetch(memory, ivec2(n & 511, n >> 9), 0).r);
}

int signed16(int address) {
	return read16(address) << 16 >> 16;
}

void show(uint bright) {
	o = vec4(vec3(colour.rgb * bright / 255u) / 255.0, 1.0);
}

void level(int n, int column) {
	show(light[column >> 4][column >> 2 & 3] >> 8 * n & 255u);
}

// A dot of a cell's character through its palette: nothing if it's see-through
void cellDot(int cell, int x, int y, int palettesFrom, int column) {
	x = (cell & 0x2000) != 0 ? 7 - (x & 7) : x & 7;
	y = (cell & 0x1000) != 0 ? 7 - (y & 7) : y & 7;
	int n = 0x10000 + (cell & 0x7FF) * 8 + y;
	int c = int(texelFetch(memory, ivec2(n & 511, n >> 9), 0).r) >> 2 * x & 3;
	if (c == 0) {
		discard;
	}
	int p = palettesFrom + (cell >> 14 & 3);
	level(int(palettes[p >> 2][p & 3]) >> 2 * c & 3, column);
}

void main() {
	int scale = place.y;
	ivec2 pixel = ivec2(gl_FragCoord.xy) - ivec2(place.x, 0);
	ivec2 dot = pixel / scale, part = pixel - dot * scale;
	int kind = a.x;
	if (kind == PICTURE) {
		show(uint(texelFetch(picture, dot, 0).r * 255.0 + 0.5));
		return;
	}
	if (kind == BACKGROUND) {
		level(a.y, dot.x);
		return;
	}
	if (kind == OBJECT) {
		cellDot(a.w, dot.x - a.y, dot.y - a.z, 4, dot.x);
		return;
	}
	// A world: where it starts, where its maps do, its parameters', the maps', and the cell beyond them
	int column = dot.x - a.y, line = dot.y - a.z, x, y;
	if (kind == 2) {
		int at = b.y + line * 16 & 0x1FFFE;
		int away = signed16(at | 2);
		int eye = b.w >> 16 & 1;
		int from = column + (away < 0 ? (eye != 0 ? 0 : -away) : eye != 0 ? away : 0);
		int mx = signed16(at), my = signed16(at | 4), dx = signed16(at | 6), dy = signed16(at | 8);
		x = (mx << 6) + dx * from + dx * part.x / scale;
		y = (my << 6) + dy * from + dy * part.x / scale;
		if (part.y != 0) {
			// Between this line and the next, if that goes on from it
			int next = at + 16 & 0x1FFFE;
			int nextAway = signed16(next | 2);
			int nextFrom = column + (nextAway < 0 ? (eye != 0 ? 0 : -nextAway) : eye != 0 ? nextAway : 0);
			int ndx = signed16(next | 6), ndy = signed16(next | 8);
			int moreX = (signed16(next) << 6) + ndx * nextFrom + ndx * part.x / scale - x;
			int moreY = (signed16(next | 4) << 6) + ndy * nextFrom + ndy * part.x / scale - y;
			if (line + 1 < b.w >> 17 && abs(moreX) < 8 << 9 && abs(moreY) < 8 << 9) {
				x += moreX * part.y / scale;
				y += moreY * part.y / scale;
			}
		}
		x >>= 9;
		y >>= 9;
	} else {
		x = a.w + column;
		y = b.x + line;
		if (kind == 1) {
			x += read16((b.y + line * 4 & 0x1FFFE) | (b.w >> 16 & 1) * 2) << 19 >> 19;
		}
	}
	// (Its size in maps, how many of them there are across before they come again, the first, and whether it repeats)
	int wide = b.z & 15, high = b.z >> 4 & 15, across = b.z >> 8 & 15, base = b.z >> 12 & 15;
	int cell;
	if ((b.z & 1 << 16) != 0 && (x < 0 || y < 0 || x >= wide << 9 || y >= high << 9)) {
		cell = b.w & 0xFFFF;
	} else {
		int map = base + (y >> 9 & high - 1) * across + (x >> 9 & wide - 1 & across - 1);
		cell = read16(map << 13 | (y >> 3 & 63) << 7 | (x >> 3 & 63) << 1);
	}
	cellDot(cell, x, y, 0, dot.x);
}
