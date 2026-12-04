# Atic Atac Next v1.0b

It works: the loading artwork, the story (with its sampled sound), the title menu (Knight, Wizard, Serf, Define Keys)
and the game itself, the knight moving room to room. In `nexrun` (headless): Enter at about frame 1500 skips the
story, Enter again starts, and the joystick moves.

## How it was fixed

JNext (github.com/jorgegv/jnext, a C++ Next emulator) got the game going in its issue #84 and PR #100; three things
it found, all from the Next's core (`zxnext.vhd`), were missing here:

1. **DivMMC's ROM is the Next's SRAM page 0x08, and config mode reaches it.** The game puts the machine into config mode
   (nextreg 0x03 = x7), sets nextreg 0x04 = 0x04 (the SRAM's 16K bank 4: pages 0x08 and 0x09 at 0x0000-0x3FFF) and writes
   `JP (IY)` at 0x0066 of DivMMC's ROM. Each NMI then pages DivMMC in, runs that, and goes on to the game's sample
   player through IY.
2. **DivMMC comes before the MMU** in 0x0000-0x3FFF, whatever slots 0 and 1 hold (zxnext.vhd's order: boot ROM,
   Multiface, DivMMC, Layer 2, MMU, config mode, ROM). 0x0000-0x1FFF is read-only (the ROM, or bank 3 with MAPRAM),
   and bank 3 at 0x2000 too, with MAPRAM.
3. **A stackless NMI** (nextreg 0xC0 bit 3) still takes SP down by 2 but writes nothing there; the address goes to
   nextregs 0xC2/0xC3, and RETN goes back to what's in them by then and puts SP back up by 2.

And, as a real NextZXOS 2.06 boot leaves it, MAPRAM starts off (port 0xE3 = 0x00); DivMMC's ROM starts as
NextZXOS's `enNxtmmc.rom` has it at 0x0066 (`push af / pop af / retn`); esxDOS is still done at RST 8 by nextcore.

The sample player writes to the Next's DACs (ports 0x0F and 0x4F, nextreg 0x08 bit 3 on), so those are emulated too:
the four DACs, each write kept with its time in the frame and played back at that time.

Dark rooms (the room table's bit 3: the code at A4E0 sets 0xF93F to 0x1F, written to nextreg 0x15 each frame at D6B3)
use layer mode 7 with nextreg 0x68 = 0x10: Layer 2 plus the ULA, minus 5 on each channel (zxnext.vhd). The ULA holds
the lantern's grey hexagon, scrolled with nextregs 0x26/0x27 to follow the knight: where it's black, the room is 5
steps darker; where it's grey (5), the room shows as it is. nextcore draws modes 6 and 7 as the core does; before
that, they came out as "ULA, Layer 2, sprites", which showed the hexagon as plain grey on black. (`nexrun`'s
`P:F93F=1F` step, a byte poked, makes the room the knight is in dark, for trying it.)

The story's picture is 53 sprites; its text is Layer 2 (320x256, bank 0x2B), drawn a slice at a time (1245) and
scrolled up with nextreg 0x17. On the lines in the table at 11BD the main loop (10FE) waits for each line in turn
and sets nextreg 0x70's palette offset: 7 down to 0 over lines 0x32-0x40 and 0 up to 7 over 0xBE-0xCA, fading the
text in and out at the window's edges. nextcore keeps nextreg 0x70 as each line ends and draws each row with its
own; drawn with the frame's last value (7), the text didn't show at all.

Palettes: the game shows the second ULA, Layer 2 and sprite palettes in play (nextreg 0x43 = 0x0E, the tilemap's
by 0x6B bit 4), and the inventory (Enter) loads its own colours into the first Layer 2 palette (0x43 = 0x10). With
one palette per layer the room came back in the inventory's colours; nextcore now keeps both. The inventory's
tilemap map is in bank 7 (nextreg 0x6E = 0xDB: bit 7), which nextcore read from bank 5: the olive blocks over it.

JNext also found its SD card had no gap byte (Nac) between a read command's R1 and the 0xFE data token; the game's
reader clocks one byte there. nextcore's card already has it.

## How the game works

- The `.nex` (111 MB) is 48K of program and banks 5, 2, 0; the rest is data. Its header asks for the file to be kept
  open (handle written to 0xBFFE). The game re-opens it by name, then `DISK_FILEMAP` (esxDOS 0x85) and reads the SD
  card itself on the SPI ports (CMD18 / CMD12 streams). `ATICATAC.CFG` must be beside it.
- Checks: core 3.02 or later (nextregs 0x01, 0x0E), NextZXOS 2.02 or later (`M_DOSVERSION`).
- Interrupts stay off (DI) for the whole game. Its clock is the copper: `MOVE 02,04` every 2048 copper cycles, a DivMMC
  NMI (nextreg 0x02 bit 2) at about 13.7 kHz, each one a sample.

## Other emulators

- ZEsarUX 13 (NextZXOS 2.06H booted from its own `tbblue.mmc`, made bigger with `tools/fatgrow.mjs`): the game
  stops with its "ESXDOS API ERROR".
- CSpect: per JNext, the game shows its artwork, then its own "SD CARD CMD ERROR".

## Tools

`nexrun` steps: a number (frames), `s:name` (picture), `w:file.wav` (the sound from then on), `k:`/`K:`/`U:` (keys),
`j:`/`J:`/`N:` (joystick), `t:` (instruction trace), `m:`/`d:` (memory), `g:` (paging), `c:` (copper), `v:` (DivMMC's
128K), `r:` (CPU state); `NEXRUN_DEBUG=1` (what isn't emulated, NMIs, SD commands); `tools/z80dis.mjs`.
For SD images: `fatadd.mjs` (add files to FAT32), `fatfix83.mjs` (short names from long ones), `fatcat.mjs` (copy a
file out), `fatgrow.mjs` (a bigger FAT16 copy, files added). ZEsarUX's remote protocol: `--enable-remoteprotocol
--remoteprotocol-port 10000`, then `get-io-ports`, `set-memory-zone 2|3` + `hexdump`, `send-keys-event 144 1`.
