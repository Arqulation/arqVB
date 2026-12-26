# Roadmap

An emulator of Nintendo's Virtual Boy.

## Where it stands

The skeleton builds: the core for x86-64 and 64-bit ARM, the app for 64-bit ARM. It loads cartridges
(.vb, .zip, .7z), takes save states and keeps battery RAM. The V810 runs programs from the
memory map, without waits, the Virtual Boy's own instructions, ports, picture or sound.

## Decisions

- **The V810 is Arqulators'** (`cpu/v810`), with the Virtual Boy's own instructions given by this
  emulator (`V810_MORE`) and its bus timing by the bus. arqVB pins fd2a320, which arqPCE checked with
  the PC-FX; changes for the Virtual Boy go on the branch `arqvb`, and arqPCE checks any to shared files. The recompiler comes after the interpreter is right.
- **One emulated clock**, the processor's 20 MHz. The timer, the VIP and the VSU work out their state
  from it when a program looks or when something is due. No host time.
- **State is one flat struct** (`struct VbState`), versioned, tied to the game by its checksum, and
  brought into range after it loads.
- **Both eyes are always drawn.** Leaving one out is a speed option for later, only where a program
  can't tell.
- **A cartridge's size must be a power of two.** The vectors are at the end of the address space, so
  where another size would sit isn't known.
- **Achievements' memory** is as rcheevos has it: RAM at 05000000, cartridge RAM at 06000000, 64 KB each.

## To check against a document

These are from general knowledge, and in the code or about to be:

- a frame's length (400,000 clocks, 50 a second) and where in it each eye is shown and drawing starts;
- the sound's rate (a sample each 480 clocks);
- the pad's word and how long the hardware read of it takes;
- the size of the cartridge's RAM and whether it repeats, and its 8-bit bus;
- the waits of each area, and what WCR changes;
- the VIP's drawing time for each kind of world, and what overrunning does;
- MPYHW, REV, XB, XH, CLI and SEI: encodings, flags and clocks.

## 1. First games

1. The V810 with the extra instructions, the bus with its waits, and a test of both.
2. The timer, the interrupts and the pad.
3. The VIP's registers and interrupts, normal backgrounds and objects, the palettes and brightness.

Done when the first games show pictures and take input.

## 2. The whole console

1. Line-shifted and affine worlds, and the drawing done in blocks of 8 lines in the time it takes.
2. The column table and the display's own timing.
3. The VSU: five wave channels, sweep and modulation, noise.
4. Battery saves in the size a cartridge has.

Done when every game of the library starts and the test programs pass.

## 3. What a player sees

Ways of showing the two pictures, colours, the second D-pad, the options menu, the app.

## 4. States and achievements

Run-ahead, rewind and netplay exact on every build; damaged states safe; achievements checked with a
real set.

## 5. Speed

The recompiler, then the VIP's drawing, measured on an RK3566 with both eyes drawn.

## Defaults that may change

- What the picture shows by default, and the choices.
- Where the second D-pad goes on a handheld.
- The documents and test programs to download.
