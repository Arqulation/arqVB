# Roadmap

An emulator of Nintendo's Virtual Boy.

## Where it stands

Games show pictures and take input: the V810 with the Virtual Boy's own instructions, the timer, the pad's
port, the VIP with every kind of world, and battery RAM. The sound chip plays all six channels.
The left stick is the left D-pad. The second D-pad is the right stick, and the face buttons while R2 is held (as arqN64 has its C buttons),
or the face buttons all the time by an option. The first look, on 2026-12-26: of the library and the test programs, 122 in
all, 113 showed a picture within 1500 frames. Of the nine others, four waited for the end of a drawing that
had been turned on in the same write as its reset, which works now; and
three are versions of one demo. It turns a 10 ms timer on, clears about 12 KB of RAM with the cache off, and only then says
where its interrupts go, 360 to 420 ms later. Fetching the program for that clearing takes over 18 ms by itself, so
no error in the bus's clocks explains it. The timer asks until it's answered, which the demo's handler doesn't do yet, and
the MiSTer core, made from tests on a console, takes the next interrupt before the instruction that RETI returns to: the
demo never gets on. A console should stop there too, though nobody has said they saw it. Of the other two,
one waits for a second console on the link cable, and so does the other, by the same author: with Link Mode they find each
other and swap bytes, and both show pictures. Two golf games
that stopped at a dim logo wait for frame buffer 0 to be shown with drawing off, which settled when the buffers swap: as a
drawing starts. With that, only the three versions of the one demo show nothing at all. (The core's tester, `coretest`, presses Start, A and Right by
itself, so its pictures are never of a game left alone; `vbrun` presses only what it's told.)

## Sources

The Sacred Tech Scroll (May 2026), the Programmers Manual 0.521, Nintendo's 1995 symposium slides and NEC's
V810 manuals, and the test programs. The VIP's
drawing time is from measurements on a console: skyfloogle.github.io/vip-timing. Not copied here.

Pizza Gauntlet (git.virtual-boy.com/PVB/pizza-gauntlet), a test program for the processor with 695 places to stop at a wrong
result, passes on x86-64 and AArch64, plain, recompiled and in blocks, but for one: it wants 9001 of 9000.5 (CVT.SW), and arqVB gives
9000, the even one, as IEEE 754's "toward nearest" does. It found the processor's number (PIR) wrong, which was the PC-FX's.

## What no document says

Each is a guess in the code, to be measured on a console or worked out from what programs need:

- **The bus** (`src/vb/bus.h`) is a model fitted to a console's figures for 12 loops, with the cache on and off, in
  three areas: 1.6% off on average (`vbtiming` prints them all). A halfword takes 3 clocks in the RAM, 4 in ROM (3 on
  its faster setting, as another console test has it), 8 to read the VIP's memory and 4 to write it; a refresh takes 8 in every 320. Taken from
  the same figures but not measured by themselves: the cartridge's RAM (3), jumps
  that aren't branches, and jumps to an address that's a multiple of 4. The worst fits are stores of words to the
  RAM with the cache off (8 to 26% slow) and two loads and two stores there (up to 11% slow).
  With one more clock to use what was just loaded, a second console test (Guy Perfect's "speedy", 2013) comes out
  right for the RAM and the ROM: six results, five within 0.01% and the slower ROM's reads 0.5% fast.
- **The VIP's memory while it draws.** "speedy" has the VIP drawing all the while it measures, and the VIP has its memory
  first: with 7 clocks more for a read and 1 for a write while a drawing is under way, both its results are within 0.3%
  (without them 4.5% and 0.7% fast). It's an average: the MiSTer core works out each turn at the memory, and gives
  the drawing up to 8 of them in a row. That a program slows the drawing down in turn isn't done.
- **The time to take an interrupt** (15 clocks used), and floating-point times inside their ranges.
- **The cycle test.** Its figures are the documented clocks for the instructions with one, LDSR's 8 among them (the
  scroll's: NEC's tables leave out LDSR and STSR). Its "CMP (Immediate)" shows 0 because it builds the instruction
  wrongly, as FFF4, which is an OUT.W: not a fault here.
- **BR after an instruction that sets flags.** It doesn't wait for them here, nor does the branch that's never taken.
  The cycle test only gives the documented clocks that way.
- **The start of a sound with an envelope.** The scroll's author heard 5 to 10 ms of silence first, without knowing
  why. Not done here.
- **CTA**, which the mirrors' servo sets: always the middle of the table here.
- **What unused addresses and bits read.** 0 here.
- **The order of XPRST and XPEN in one write.** Reset first, then drawing on: programs wait for its end.
- **A world lower than 8 lines.** The scroll says 8 is the least; the measurements say a world fills the 8
  lines it starts in, from there on. The second is used.

## Taken from another emulator's measurements

The MiSTer core's author ran some 6,300 tests on a console and says about 6,000 of them come out the same. Its code was
read for what it found (notes only, none of it is here), where the documents say nothing:

- A frame buffer is shown when the next drawing starts, if the last one was finished. Buffer 0 is shown after a reset,
  or after XPRST, and buffer 1 drawn first. Two golf games need the first part.
- DISP and SYNCE as written count from the next display frame, and DPSTTS shows them only then. After DPRST nothing is
  shown until the next one, which starts a game frame. SPT0 to 3 count from the start of a drawing.
- The VIP's registers have no wait for memory: 4 clocks on the bus.
- The VSU hasn't the address's bit 1.
- A byte written to an even VIP register brings the next 8 bits of the processor's register with it.
- The mirrors take 4 seconds to settle from cold ("Mirror Start-up", off by default).

It also has a display frame of 399,353 clocks (50.08 Hz) where the documents have 400,000. That's the mirrors' motor,
which differs from one console to the next, so the documents' figure stays.

## 1. First games

1. The V810 with the extra instructions, the bus with its waits, and a test of both.
2. The timer, the interrupts and the pad.
3. The VIP's registers and interrupts, normal backgrounds and objects, the palettes and brightness.

Done when the first games show pictures and take input.

## 2. The whole console

1. Line-shifted and affine worlds, and the drawing done in blocks of 8 lines in the time it takes.
2. The column table and the display's own timing.
3. The VSU: five wave channels, sweep and modulation, noise.
4. Battery saves: done, 64 KB for every game. The cartridges sold have 8 KB (MAME's list), which would repeat through the
   64, but homebrew may have more and nothing in a file says how much.

Done when every game of the library starts and the test programs pass.

## 3. What a player sees

Ways of showing the two pictures, colours, the second D-pad and the options menu: done, and `coreopttest` checks them.
There's no way of showing the eyes in turn: it flickers on a screen, and which eye a frame is for would have to be kept in
states. The app builds for x86 and AArch64 and was tried on
x86 without a screen: games, menus and options. Left: the app and its controls on a real device.

## 4. States and achievements

Run-ahead, rewind and netplay exact on every build; damaged states safe; achievements checked with a
real set.

`statefuzz` runs a game's good states on and damages others: on six games, 400 rounds each, every good one ran on the same,
x86, AArch64 and ARMv7 came out the same, and the sanitizers found nothing (gcc -fsanitize=address,undefined, linked
statically, on a machine that isn't the desktop). rcheevos' own code finds all its 128 KB at the right addresses. In the
app, rewinding shows the same pictures in reverse and playing on shows them again, with run-ahead (2 frames) and
without; and two copies of it played 25 seconds of netplay on one machine with no state differing at its checks. An AArch64
handheld and an x86-64 laptop did the same over a home network, ordinary and with Link Mode, 22 seconds each.

`aheadtest` does with the core what frontends do: run-ahead of 1 to 4 frames, a second core given the first one's states,
netplay going back over frames guessed wrong, states cut short or of another game, damaged ones, resets and new starts, with
one console and two. All 122 games and test programs give the pictures, sound and states of a game simply played, and the
sanitizers find nothing. A frame run ahead or gone back over makes no picture or sound (the frontend says which are wanted):
14 to 32% less time each. An eye that isn't shown isn't drawn either, and black is written without looking its colour up,
which on a little core gives 6 to 23% more frames a second. A damaged zip or 7z is refused by its checksum. Left: a real
set, which needs an account.

## 5. Speed

The recompiler, then the VIP's drawing, measured on an RK3566 with both eyes drawn.

The drawing went first, eight dots at a time instead of one: pictures, sound and states are the same as before in
122 of 122 games and test programs. Frames a second on an RK3566 at 1.8 GHz over the first 2,000 frames, 50 being full
speed, with the slowest second in brackets. Later levels aren't measured.

| Game | One dot at a time | Eight | Waiting loops passed over |
|---|---|---|---|
| A maze shooter, Japanese | 69 (59) | 99 (89) | 124 (98) |
| The same, American | 72 (61) | 102 (89) | 125 (98) |
| A platformer | 101 (63) | 115 (83) | 142 (82) |
| Bowling | 101 (67) | 116 (89) | 187 (99) |
| Squash | 85 (71) | 99 (93) | 187 (143) |
| A fixed shooter | 125 (85) | 147 (88) | 148 (91) |
| Golf | 127 (87) | 133 (96) | 133 (86) |
| An unreleased ball game | 111 (96) | 120 (105) | 268 (183) |

Then the loops that only wait for something due: once one is back with the processor and the bus exactly as they were, its
rounds are passed over (`again` in vb.c). The timer is only due where it comes to 0 and interrupts; until then its ticks
are counted when they're looked at, so a read now sees a tick that comes during it, as a write did. But for that, 122 of
122 are the same again. How much of a game's time it passes over goes from 2% (the fixed shooter) to 86% (the ball game), and a
game's heaviest seconds, which wait least, gain least. The golf game's slowest second lost 7 frames to it, in every run (95 to 88);
keeping the first copy later raised its average to 140 but not that, so the cause isn't known.

Then the recompiler, Arqulators' for the V810 (`ARQ_VB_JIT=0` turns it off). Run in step with the instructions' own code,
and the whole machine compared after each of 1,500 frames, 122 of 122 were the same. Then the drawing again, a whole
character at once with SSE2 or NEON: the same pictures in 15,000 scenes made at random, and the same everything in 122 of
122. On the RK3566, again the average with the slowest second in brackets:

| Game | Neither | Recompiler | Whole characters too | Every waiting loop too |
|---|---|---|---|---|
| A maze shooter, Japanese | 119 (93) | 139 (117) | 209 (134) | 226 (137) |
| The same, American | 120 (93) | 140 (105) | 204 (116) | 223 (118) |
| A platformer | 136 (77) | 168 (127) | 209 (171) | 231 (173) |
| Bowling | 179 (95) | 213 (134) | 274 (153) | 287 (173) |
| Squash | 178 (138) | 137 (123) | 165 (147) | 281 (215) |
| A fixed shooter | 141 (81) | 257 (199) | 351 (212) | 354 (210) |
| Golf | 133 (84) | 169 (107) | 177 (124) | 179 (128) |
| An unreleased ball game | 261 (182) | 266 (192) | 331 (233) | 338 (244) |

The squash game was slower with the recompiler because its waiting loop was never passed over: a loop in ROM can end several
blocks, and only the last one compiled was made to look for it. Since that was put right, and loops that turn out to do
something are compiled again without the look, it's twice as fast on x86, and the others gain up to 15%: the table's last
column. The bus and VIP changes made after that cost up to about 7% on another handheld. Since then
programs with the cache off, which the recompiler leaves to the instructions' own code, got up to 25% faster, and loads from the RAM
are done without a call. The final build on the RK3566, with other work on the machine: the eight games average 185 to 335 with
slowest seconds of 133 to 224, and six of the library's heaviest programs average 148 to 225 with slowest seconds of 81 to 151. The
81 is a game that fills memory for its first two seconds; after that its slowest is 189. An RK3326 hasn't been tried. 

Then the recompiler took on programs with the cache off, which most of the heaviest are. How long a program's fetches take doesn't
depend on what its instructions work out, so they're asked for a run at a time, up to the next load, store or branch
(`busRun` in bus.h), and what a run took from the same state of the bus is kept and used again. `vbtest` compares it with a halfword at a
time in two million cases made at random. Where a return or a jump through a register went, no block was ever begun unless something
else led there too: putting that right helps every program. Before and after on the RK3566, from
the fifth second to the 26th: five of the heaviest go from 194, 210, 224, 179 and 336 frames a second to 212, 215, 332, 204 and 397, and six
others gain 2 to 12%. The slowest seconds are 137 to 342, two of the eleven 3 or 4% lower than before and the rest higher. The game that fills
memory as it starts does its first two seconds at 123 or more, where it was 86 to 92. 122 of 122 are the same as before, and the same as the exact processor.

`jitlock` compares the recompiler with the instructions alone, frame by
frame: 122 of 122 the same on x86, and eight of eight on AArch64 and ARMv7.

Where a system gives no memory for code, the recompiler's blocks are rows of operations instead, which one C function goes
through (`ARQ_VB_JIT=2` has it do that anywhere; Arqulators' `docs/V810.md`). On the RK3566 seven programs ran 1.5 to 2.2
times as fast as with the instructions alone, about as fast as with the recompiler. `cputest` compares all three by
programs made at random, a slice of the clock at a time. It also found two faults that release 0.1's recompiler has: a
block didn't go when only the instruction after it changed, and a jump to an address with odd top bits could find another
address's block.

## The GPU renderer

OpenGL or Vulkan, at 1 to 8 times the console's resolution (`src/gpu`, on Arqulators' gfx). The machine still draws its
own pictures, so states, netplay and what a program reads back are the same with any renderer. Beside that it keeps what
each was drawn from (`struct VbScene`), and the GPU draws it again larger. Affine worlds get sharper, by steps in between the
console's dots and lines; the rest looks the same. Dots a program put in the picture itself come from the machine's own.

At 1x every dot is the same as the machine's: `gputest` checks that, on 122 of 122 games and test programs with Vulkan (1,200
frames, one in 7 looked at) and in 9,000 scenes made at random, a third of them changing while they're drawn, half with
OpenGL. It costs more than the software picture, not less: on the RK3566, three games run at 166 to 305 frames a second with OpenGL at
1x and 2x, and at about 70 at 4x.

## The link port

Link Mode (`libretro/link.c`, on Arqulators' cable and second console) has two consoles in one core. A byte is sent as its
transfer starts and is there 1,400 clocks later; the console that waits for the clock answers with its own, and both have
the other's when the last bit is through, at 3,200 clocks. The two control lines take 1,400 clocks as well, where the
wire takes next to none. `linktest` swaps 1,240 bytes each way between two consoles, on x86, AArch64 and ARMv7, the same
every time. Two programs for two players find each other and swap 170 to 300 bytes in 60 seconds, nearly
all of them answered. The two consoles run in step here, which real ones never do, so a button both players press in the same
frame would have both start as the one with the clock, and neither hear the other: for player 2 it comes a frame later
(`linkPad`). In one of the two, players who press within 17 frames of each other still both end up waiting for the other's clock.
That's the program: its two copies choose the same part and send at once, and it ends so whatever byte is
received. Only the 11 programs that were dark at one moment were watched for this, so others may use the port too. With Link Mode on, 106 of 106 programs of the library replay
their states exactly. On a fast handheld (not the RK3566) two consoles run at 190 to 200 frames a second. States hold both consoles, and two copies of the app play it over netplay on one machine. Turning it on needs
a new start or a reset. The second console's battery RAM is kept as `game.2.srm`
in the save folder, read when it starts and written when it has changed; not over netplay, where that console may be somebody else's. One console on each device isn't
done: an answer is due within 160 us, which no network makes.

The Rumble Pack (`src/vb/rumble.c`) knows its bytes and the driver chip's effects by the names in its data sheet; how strong and long
each feels is a reading of those names, not measured, and it hasn't been felt on a pad.

## Beside other emulators

Looked at on 2026-12-26 for what they offer, not for code: Beetle VB, Red Viper, VUEPort, the MiSTer core, and smaller ones.
Left out on purpose: VR headsets, colour packs and colouring by depth, sound tracks from files, colour consoles that
never were, and a debugger. The picture is always the console's 50 Hz.

## Defaults

- What the picture shows by default: the left eye in red.
- Where the second D-pad goes on a handheld: the right stick, and the face buttons while R2 is held.

## In RetroArch, with achievements

RetroArch 1.22.2 (the flatpak) signs in, knows the two games tried by their hashes and loads their sets (29 and 28), one of them in
Hardcore mode; every address the sets watch is valid. No achievement has been earned in a test. Its sound was recorded for three games
with the same buttons as another core's: the same notes, fades and silences, but 8 dB quieter, so it's 2.5 times as loud now. Over 4,000
frames of each of the library's 106 programs with buttons pressed, the loudest peak was 10,928 before that, 27,320 after.
