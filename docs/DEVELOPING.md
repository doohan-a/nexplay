# nexplay, for developers

| Where | What it is |
| --- | --- |
| `src/nextcore.c`, `.h` | The Next: Z80N, memory, Layer 2, tilemap, sprites, palettes, DMA, AY sound, DivMMC, esxDOS files. |
| `src/nexplay.c` | The player: full screen with SDL2 (opened at run time from the system's `libSDL2-2.0.so.0`), keys, joystick, sound, a menu of a folder's games. |
| `src/crt.c`, `.h` | The CRT picture (OpenGL ES on the console's Mali-400). |
| `src/fbout.c` | The screen without SDL's window, for a console whose SDL2 has no OpenGL (THESpectrum's later firmware, video driver `malifb`): OpenGL ES through the Mali library's own EGL, or the CPU into `/dev/fb0`. `--video mali` or `--video fb` (or that word in `nexplay-video.txt` beside nexplay) tries one on any console. |
| `src/stick.c` | THESpectrum's USB stick, if it drops out while nexplay runs: mounted again when it's back, and what the kernel said about it kept in `nexplay-usb.txt` at the top of the stick. |
| `src/nextpi.c`, `.h` | The Next's Raspberry Pi: runs a Pi program on another of this machine's cores (Linux only). |
| `src/esp.c`, `.h` | The Next's ESP-01 (its WiFi): the AT commands, on this machine's network. |
| `src/pishell.c`, `.h` | The Pi's shell on the UART, for games that send their Pi program over themselves, and for NextZXOS's tape loaders. |
| `src/tape.c`, `.h` | A `.tap` or `.tzx` file as the signal from a tape, for the Pi to play to the Next. |
| `src/pivm.c`, `pivm.h`, `pivm-arm.c` | The Pi's own programs on a PC, Windows or Linux: in a small ARM computer emulated by qemu. `pivm-arm.c` is the first program that computer runs. |
| `src/winport.h` | What nexplay needs of Linux, on Windows. |
| `src/nextmp3.c`, `.h` | The MP3s a game has the Pi play. |
| `src/nexrun.c` | No window: `trace`, `shot` (PPM screenshots), `bench` and `boot` (NextZXOS). |
| `src/nexwin.c` | The older player for Windows (GDI, waveOut, XInput), before nexplay itself ran there. |
| `console/` | What runs on THESpectrum round nexplay: its boot script, its start script, and the USB shell. |
| `install/` | Installing on THESpectrum, the USB stick, and making the package for other people. |
| `tools/` | The console from a PC over USB (`specsh.ps1`, `specdeploy.ps1`, `specfastboot.ps1`), card images, a Z80 disassembler, profiles. |
| `build.sh` | Builds it all with [Zig](https://ziglang.org)'s C compiler. |

## Build

```
ZIG=/path/to/zig sh build.sh
```

(`ZIG` isn't needed if `zig` is on the PATH; `specdeploy.ps1` builds too, and goes by the same.) On Windows, run it in
Git Bash. It gives `build/arm/nexplay` and `build/arm/nexrun` (32-bit ARM Linux, hard float, glibc 2.28 or later),
`build/x86_64/nexplay`, `build/x86/nexplay` and `build/arm64/nexplay` (Linux, glibc 2.28 or later: a Debian PC or board),
`build/nexplay.exe` (Windows, which needs SDL2.dll beside it), `build/pi-qemu/nextpi-arm` (below), `build/nexrun` for this
machine, and on Windows `build/nexwin.exe`.

The package for other people, `build/nexplay-thespectrum.zip`, is made by `install/Make-Package.ps1`: see the end of
[install/README.md](../install/README.md).

The packages for PCs and boards, `build/nexplay-windows-x86_64.zip` and `build/nexplay-linux-*.tar.gz`, are made by:

```
python -I tools/get-pi-parts.py parts      # SDL2.dll, Alpine's qemu, Debian's ARM C library
python -I tools/make-packages.py parts
```

They also need, by hand:

- `build/sdl2`: an SDL2 for each Linux, which `tools/build-sdl2.py` cross-builds with Zig (its top says what it needs), and
  SDL2's `LICENSE.txt`;
- `build/pi-qemu`: `qemu-system-arm.exe`, its DLLs, `COPYING` and `COPYING.LIB` from
  [qemu's Windows installer](https://qemu.weilnetz.de/w64/) (7-Zip unpacks it, nothing need be installed; `SDL3.dll` too,
  which only `SDL2.dll` asks for), and `vmlinuz-lts` from Alpine Linux's
  [armv7 netboot files](https://dl-cdn.alpinelinux.org/alpine/latest-stable/releases/armv7/netboot/).

`pi-qemu` is mostly GPL and LGPL programs. [THIRD-PARTY.md](../THIRD-PARTY.md), which goes in each package, links to their
source and offers it on request: update it when a part's version changes (`make-packages.py` checks Alpine's, Debian's and
SDL's), and keep a copy of the source of what's published, as others' links don't last for ever. To use it with a build, put a package's `pi-qemu` beside the player; a Pi
program that isn't a static build needs its `lib`.

## Test without a window

```
build/nexrun shot game.nex out_dir "300,k:space,200,s:menu"      # screenshots
build/nexrun trace game.nex "300,k:space,200" > a.txt            # a line a frame, to compare two builds
```

Steps: a number runs that many frames, `s:name` saves a screenshot, `k:key` taps a key, `K:key` holds it, `U:key` lets go.

A program that uses the ESP-01 reaches this machine's network from `nexrun` too, and while it has a connection the frames
go by the clock (`NEXRUN_NOWIFI=1`: no ESP). `NEXRUN_DEBUG=1 NEXRUN_UARTLOG=1` prints what goes each way down the UART, a
line at a time, with the Next's own time in milliseconds: the place to look when a program gives up too soon.

`tools/crtshot.c` draws a screenshot through the CRT shader, on Linux or WSL: the pictures in these guides were made
with it.

## NextZXOS

The core boots NextZXOS from System/Next's emulator package (`sn-emulator-*.zip`: `enNextZX.rom`, `enNxtmmc.rom` and
an SD card image), without the FPGA's boot firmware: to its welcome screen, the menu, the Browser and NextBASIC.

In the players, an SD card image (`.img`) with `enNextZX.rom` and `enNxtmmc.rom` beside it is NextZXOS: nexplay's menu
shows it first, as NEXTZXOS (on the stick, say, `ZX-Next-Games/NextZXOS/`: the two ROMs and `cspect-next-1gb.img`),
and nexplay opens it as it does a `.nex`. NextZXOS writes to the image as to a real card, so keep a copy of the
original. Esc (or Home) goes back to nexplay's menu, as from a game.

```
NEXRUN_ROM=enNextZX.rom build/nexrun boot enNxtmmc.rom cspect-next-1gb.img out_dir "200,k:space,150,s:menu"
```

The card's image is read-only unless `NEXRUN_SDWRITE=1` (then NextZXOS writes to it). `NEXRUN_SD2=folder` makes a
folder the Next's second SD card, as the players do with the games folder (the menu's folder, or the one above the
image's: `ZX-Next-Games/NextZXOS/x.img` gives `ZX-Next-Games`). NextZXOS sees it as drive `D:`. `src/vfat.c` builds the card as
NextZXOS reads it. Its MBR, boot sector, FAT and folders (with long names) come from the folder's tree, and a file's
blocks are read from the file. It uses 32K clusters with the free ones first. NextZXOS's writes go to memory first. When the card has been quiet for
2 seconds, and when it's closed, the card's folders and FAT are read back as NextZXOS left them, and new or changed
files (and new folders) are written to the folder. Nothing there is ever deleted. nexrun does this only with
`NEXRUN_SD2WRITE=1`. What this needed: DivMMC's
automap as the hardware has it (nextregs 0xB8-0xBB, the ROM 3-only entry points, the off area), nextreg 0x8E's ROM
bits, the alternate ROM (0x8C), any 128K paging putting the ROM back in slots 0-1, the palette and clip windows read
back, and the card's writes and its CSD.

The Timex screen modes (port 0xFF: the second screen, hi-colour, and the 512x192 hi-res NextZXOS shows text in, 64 or
85 columns) are there. The players draw 640 across while hi-res, the tilemap's 80 columns or Layer 2's 640x256 is on,
so every pixel of them shows (`nx_render_wide`); otherwise, and in `nexrun`, 320
(`NEXRUN_WIDE=1`: `nexrun`'s screenshots as the players draw).

## On THESpectrum, without PCUAE

`install/` puts nexplay on a stock THESpectrum with no PCUAE: one boot script on the console's NAND (over FEL: our own
`sunxi-fel` build, and a rescue system made from THESpectrum's own kernel), and a stick with `nexplay/` and
`ZX-Next-Games/`. The console then boots straight into nexplay. See [install/README.md](../install/README.md);
`install/Make-Package.ps1` makes a zip of it all, with the FEL parts.

## With PCUAE

nexplay can also live on a PCUAE stick, with:

- `Modes/ZEsarUX_Mode/nexplay/`: `nexplay`, `nexrun`, `nexplay-start.sh`, and an empty file `enabled`.
- `Modes/ZEsarUX_Mode/zesarux-launcher.sh`: where it starts ZEsarUX, it starts `nexplay/nexplay-start.sh` instead when
  `nexplay/enabled` is there. Delete `enabled` to have ZEsarUX back.
- `ZX-Next-Games/`: the games. Their files (saves) go in `ZX-Next-Games/saves/`.

`nexplay-log.txt` at the top of the stick says what the player found (video, sound, joysticks, keys it doesn't know)
and its speed every 5 seconds. A file `nexplay/bench` adds speed tests before the menu (of the games it names, a line
each, or of the first game).

### Fast boot (PCUAE left out)

PCUAE's start takes about 45 s to reach nexplay (banners, a copyright screen, fixed waits). `console/S97nexplay`,
put on the console's NAND as `/etc/init.d/S97nexplay` (the one file it adds there), runs before PCUAE's own start
(S98) and the stock menu's (S99): it waits only for the stick, mounts it where PCUAE would (`/tmp/pcu`, `/mnt2`),
hides S98 and S99 for that boot (`/dev/null` bound over them), has the stock launcher (`skyline`, with its menu
`manhattan`) switch the HDMI output on and stops them as soon as the display driver says it is (without them the TV
has no signal), and starts `nexplay-start.sh`: the menu is up about 4.5 s after the kernel starts. It steps aside, and the boot is as before, with no stick, a stick without nexplay, or a
file named `use-pcuae` at the top of the stick; if nexplay won't start (three times within 5 s) it starts the stock
menu. Its log: `nexplay-boot.txt` at the top of the stick.

```
& tools/specfastboot.ps1 -Install -Reboot      # on the NAND, and the console restarted
& tools/specfastboot.ps1                       # is it there; the last boot's log
& tools/specfastboot.ps1 -Remove -Reboot       # off again: PCUAE's boot as before
```

(The console's init takes `reboot` and does nothing: `reboot -f`, after a `sync`.)

### From a PC, over USB

With an empty file `nexplay/usb-serial` (and `usb-serial.sh` beside it), nexplay's start makes THESpectrum's OTG port a
USB serial device with a root shell on it. That port is the main-board USB-A socket, next to HDMI (keep the stick,
keyboard and joysticks on the daughter board's sockets); connect a USB-A to USB-A cable from the PC to it once nexplay
has started (the console still powered from its USB-C socket). Windows sees a COM port; then, from PowerShell:

```
& tools/specsh.ps1 'tail /tmp/pcu/nexplay-log.txt'          # a command
& tools/specsh.ps1 -Put build/arm/nexplay /tmp/pcu/...      # a file there (MD5 checked); -Get, one back
& tools/specdeploy.ps1 -Game ATICATAC.NEX -Wait 30          # build, copy what changed, restart nexplay,
                                                            # play it, then the picture and the speed log
```

nexplay takes commands from `/tmp/nexplay-cmd` (`play /path/game.nex`, `menu`, `restart`, `shot /path/file.ppm`,
`key enter`, `type 10 PRINT "HI"\n`: typed on the Spectrum's keys, `\n` ENTER, `\p` a second's pause; specdeploy's
`-Type`, and nexrun's `T:` step, where `\c` is a comma; `home`, as the Home key; `nav up`, `down`, `left`, `right`,
`enter`, the pause menu's keys); `restart` exits 42 and `nexplay-start.sh` starts it again. `nexplay-relaunch.sh` does that once by hand
for a nexplay from before the start script knew how.
