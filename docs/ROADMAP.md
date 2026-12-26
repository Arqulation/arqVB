# Roadmap

An emulator of Nintendo's Virtual Boy.

## Where it stands

Games show pictures and take input: the V810 with the Virtual Boy's own instructions, the timer, the pad's
port, the VIP with every kind of world, and battery RAM. There's no sound, and the second D-pad has no
place on a handheld's pad yet. The first look, on 2026-12-26: of the library and the test programs, 122 in
all, 113 showed a picture within 1500 frames. Of the nine others, four waited for the end of a drawing that
had been turned on in the same write as its reset, which works now; three are versions of one demo (below);
and two draw something but were dark when looked at, after presses of Start.

## Sources

The Sacred Tech Scroll (May 2026), the Programmers Manual 0.521, Nintendo's 1995 symposium slides and NEC's
V810 manuals, kept in ~/arqVB-refs with the test programs. The VIP's
drawing time is from measurements on a console: skyfloogle.github.io/vip-timing. Not copied here.

## What no document says

Each is a guess in the code, to be measured on a console or worked out from what programs need:

- **Waits.** ROM has 2, or 1 by the wait controller, on a bus cycle of 2 clocks. One console measurement
  puts work RAM at 1 clock less than the faster ROM, and reads of the VIP's memory at 5 more than the RAM;
  another says RAM and the faster ROM are the same. The first is used. The VIP's writes, the VSU and the
  ports aren't known: none are counted.
- **Programs outside the instruction cache.** Fetching is added to the instruction's own clocks, though the
  processor does both at once: too slow by some amount. A demo that leaves the cache off gets its first
  timer interrupt before it has a handler, and never gets on.
- **The time to take an interrupt** (15 clocks used), and floating-point times inside their ranges.
- **When the frame buffers swap.** At a game frame, if drawing was done since the last one.
- **CTA**, which the mirrors' servo sets: always the middle of the table here.
- **What unused addresses and bits read.** 0 here.
- **The order of XPRST and XPEN in one write.** Reset first, then drawing on: programs wait for its end.
- **A world lower than 8 lines.** The scroll says 8 is the least; the measurements say a world fills the 8
  lines it starts in, from there on. The second is used.
- **A byte written to an even VIP register** also takes the register's next 8 bits; the shared V810 gives
  the bus only the byte. Needs a small change there.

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
