# arqVB

An emulator of Nintendo's Virtual Boy for ARM and x86 handhelds and computers: a libretro core for
RetroArch and others, and a standalone app for Linux and Android. It needs no BIOS.

## Legal

- **Your own games.** arqVB comes with no games and doesn't download any. Play only games you own,
  dumped from your own cartridges or bought legally. arqVB doesn't support or promote piracy.
- **Nothing is shared in netplay.** Each player needs their own copy of the game.
- **Independent.** arqVB is not affiliated with or endorsed by Nintendo. Virtual Boy is a trademark of its
  owner.

## What it does

- Runs `.vb`, `.vboy` and `.bin` games, also from `.zip` and `.7z`, with battery saves, save states, rewind,
  run-ahead and netplay.
- The picture as one eye's, for coloured glasses (red and blue, red and cyan and more), side by side, cross-eyed,
  one above the other, in lines or columns for 3D screens, or turned for the CyberScope.
- Colours, or your own from `system/arqVB/colours.txt`; eye spacing and frame blending.
- OpenGL and Vulkan can draw at up to 8 times the console's resolution, which makes scaled and rotated backgrounds
  sharper, and can make the 3D weaker. Software draws the console's own picture.
- The left stick works as the left D-pad and the right stick as the right one. While R2 is held, the four face buttons are the
  right D-pad too, and an option makes them it all the time. In the app, every direction can be given a button or a key of its
  own; R2 with the face buttons uses whatever A, B, X and Y are set to.
- Link Mode: two consoles on the link cable, on one device or over netplay. The second one's battery save is
  `<game>.2.srm`.
- RetroAchievements, in RetroArch and in the app.
- Cheats (`05001234:63`: an address and what to put there), soft patches, trimmed games, and the Rumble Pack that some
  homebrew games use.

It recompiles the console's code for ARM64 and x86-64, and runs it in blocks where a system doesn't allow that. On an RK3566
(Anbernic RG353M) the programs timed ran at about 210 to 940 frames a second on average; the console shows 50.

## Files in a release

- `arq_vb_libretro-<version>-<arch>.zip`: the libretro core and its `.info` for x86_64 and aarch64 Linux (glibc 2.31
  or later). Put them in RetroArch's cores and info folders.
- `arqVB-<arch>.AppImage`: the app for x86_64 and aarch64 Linux.
- `arqVB-arm64.apk`: the app for Android 7 and later on 64-bit ARM.

## Known gaps

- Nobody has compared it with a console side by side: timing comes from documents and from others' published
  measurements. docs/ROADMAP.md lists each guess.
- Three versions of one homebrew demo show nothing: its timer goes off long before the demo is ready for it, which should stop it
  on a console too.
- In one homebrew game for two, both players have to start at least half a second apart. The game itself is the cause.
- The Android app hasn't been tried on a device, nor the Rumble Pack with a real controller. RetroAchievements sets load in
  RetroArch, but earning one hasn't been tried, nor signing in from the app.

## Building

    git submodule update --init
    cmake -B build && make -C build -j2

That makes `build/arq_vb_libretro.so`. With `-DARQ_VB_APP=ON` and SDL2, `make -C build arq_vb-app` makes the app.

Licensed under GPL-2.0-or-later (LICENSE).
