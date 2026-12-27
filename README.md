# arqVB

An emulator of Nintendo's Virtual Boy, as a libretro core and a standalone app. Games run, with
sound, saves and states; it hasn't had a release. docs/ROADMAP.md says where it stands.

The picture is one eye's, both for coloured glasses, or the two side by side. The console's second D-pad is the
right stick, or the face buttons by an option. OpenGL and Vulkan can draw the picture at up to 8 times the console's
resolution, which makes scaled and rotated backgrounds sharper.

    git submodule update --init
    cmake -B build && make -C build -j2

Licensed under GPL-2.0-or-later (LICENSE).
