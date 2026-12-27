# arqVB

An emulator of Nintendo's Virtual Boy, as a libretro core and a standalone app. Games run, with
sound, saves and states; it hasn't had a release. docs/ROADMAP.md says where it stands.

The picture is one eye's, both for coloured glasses, or both beside or above each other, in lines or columns, or turned for the
CyberScope. The console's second D-pad is the right stick, or the face buttons by an option. OpenGL and Vulkan can draw the
picture at up to 8 times the console's resolution, which makes scaled and rotated backgrounds sharper.

- Colours, or your own from `system/arqVB/colours.txt`; eye spacing, 3D depth (OpenGL and Vulkan), frame blending
- Link Mode: two consoles on the link cable, on one device or over netplay
- The Rumble Pack that some homebrew games use
- Cheats (`05001234:63`: an address and what to put there), soft patches, trimmed games

    git submodule update --init
    cmake -B build && make -C build -j2

Licensed under GPL-2.0-or-later (LICENSE).
