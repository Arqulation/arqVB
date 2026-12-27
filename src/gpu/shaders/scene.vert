#version 450
// A rectangle of the picture, where it goes on the screen, and what's in it
layout(location = 0) in vec2 at;
layout(location = 1) in ivec4 first;
layout(location = 2) in ivec4 second;
layout(location = 0) flat out ivec4 a;
layout(location = 1) flat out ivec4 b;

void main() {
	a = first;
	b = second;
	gl_Position = vec4(at, 0.0, 1.0);
}
