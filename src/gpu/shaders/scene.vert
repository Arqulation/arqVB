#version 450
// A rectangle of the picture, in its dots from its top left corner, and what's in it
layout(location = 0) in ivec2 at;
layout(location = 1) in ivec4 first;
layout(location = 2) in ivec4 second;
layout(location = 0) flat out ivec4 a;
layout(location = 1) flat out ivec4 b;

void main() {
	a = first;
	b = second;
	gl_Position = vec4(vec2(at) / vec2(192.0, 112.0) - 1.0, 0.0, 1.0);
}
