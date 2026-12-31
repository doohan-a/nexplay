# Playing with nexplay

Put your `.nex` games in `ZX-Next-Games` on the stick; a game that comes with its own folder can keep it. For NextZXOS,
see [install/README.md](../install/README.md).

## Keys

Letters and digits, SPACE, ENTER, Shift as CAPS SHIFT, Ctrl as SYMBOL SHIFT (THESpectrum's own
SYMBOL SHIFT comes through as Ctrl), Backspace as DELETE, and the arrows as the Spectrum's cursor keys (CAPS + 5 to 8).
A PC keyboard's punctuation keys and number pad type what's on them, unless a game's `.keys` file says otherwise. Shift with a digit is still CAPS SHIFT and the digit (Shift+1 is EDIT),
so for the symbols on the Spectrum's digits use Ctrl: Ctrl+8 is `(`, Ctrl+P is `"`.
A joystick is the Kempston joystick (its buttons all fire); for a game that wants keys instead, its `.keys` file says so (below). Esc, Home (THESpectrum's key on the back) and F5 pause the game: it stops where it is, and a menu over its picture
changes its CPU speed and the display (scanlines, scaling, CRT curve, RF noise), at once; Home again goes on from where
it stopped, with the changes, and QUIT GAME goes back to the games (a game opened by itself: the ones in its folder). In NextZXOS there's SOFT RESET too: it starts NextZXOS again, to get out of a game that has no way out. A USB mouse is the Kempston mouse.

## Games' files, ROMs and speed

A game's folder is its SD card: the root is the folder the `.nex` is in, and a program can list it, go into its folders and open files there by name (NextSIDplayer's `pt3` folder, say). Programs that call the Spectrum's ROM (those made with NextBuild, as NextSIDplayer) need `48.rom`, the Sinclair 48K ROM (ZEsarUX has it), beside `nexplay`, beside the game, or named by `NEXT_ROM`; NextZXOS's own ROM 3 (`enNextZX.rom`) needs NextZXOS round it and doesn't do.

The CTC timers and their interrupts are there (NextSID's sound uses them). It says it is core 3.03.00, and has that core's zxnDDMA blitter (rectangles, fills, a transparent colour, Layer 2 X,Y, physical addresses: Vortex needs it).

The CPU runs at the speed a program sets (nextreg 0x07), 3.5 MHz until it does, as the Next; `speed` in a game's `.keys` file forces one, and on a PC F3 goes round them (shown in the window's title).

## The menu

![nexplay's menu](images/menu.png)

Up and down pick a game, and Enter or fire plays it. Left and right on a game set its CPU speed (AUTO: what the game asks
for). The display settings are under the games, and the last line, SHUT DOWN (press it twice), switches the console off (on a PC it is QUIT).

Home, in a game, pauses it, with the same settings to hand:

![The pause menu over RainSPI](images/pause.png)

## The picture

Left, right or Enter change these at once, in either menu. They're kept in `nexplay-settings.txt` beside nexplay.

| Setting | |
| --- | --- |
| SCANLINES | Off, light, medium or strong: the edges of each of the Next's 256 lines darkened, evenly at any size. |
| SCALING | Fit (as big as the screen allows, sharp), whole steps (every pixel the same size), or smooth. |
| CRT CURVE | Flat, light or strong: the bulge of an old TV's screen, darker towards the corners. |
| RF NOISE | Off, light or heavy: an aerial lead's static, wobbling lines and bleeding colours. |

Close up, the same corner of [RainSPI](https://matrixlyn.itch.io/rainspi) (by 4bitStudio):

![The same close-up with everything off, smooth scaling, medium scanlines and heavy RF noise](images/look-close-up.png)

[Multara](https://multaragames.itch.io/multara) with the strong CRT curve, then with medium scanlines and heavy RF noise
as well:

| Curve | Curve, scanlines and noise |
| :---: | :---: |
| ![Multara with a strong CRT curve](images/look-curve.jpg) | ![Multara with curve, scanlines and noise](images/look-all.jpg) |

## In the pictures

| | |
| :---: | :---: |
| ![Multara's title screen](images/multara-title.png) | ![Atic Atac's title screen](images/atic-atac-title.png) |
| [Multara](https://multaragames.itch.io/multara), by MultaraGames | [Atic Atac Remake](https://9bitcolor.itch.io/atic-atac-next), by 9bitcolor |
| ![RainSPI's village, with a light CRT curve and scanlines](images/rainspi.jpg) | ![NextZXOS's Browser](images/nextzxos-browser.png) |
| [RainSPI](https://matrixlyn.itch.io/rainspi), by 4bitStudio | [NextZXOS](https://www.specnext.com/latestdistro/): the Browser |

## Music players

**[NXModPlayer](https://github.com/em00k/NXModPlayer)** plays Amiga MODs (the player by em00k, its MOD engine by 9bitcolor). It
comes with NextZXOS, some MODs with it, and has to be started from there: in the Browser, go to `apps`, `audio`,
`NXModPlayer`, and choose `nxmodplayer.nex`. Started from nexplay's own menu it doesn't work.

![NXModPlayer playing Jarresque](images/nxmodplayer.png)

**[NextSID](https://github.com/em00k/NextSID)** makes SID-like sounds on the Next's AY chips (the engine by 9bitcolor). There
are two programs, and both start from nexplay's menu. NextSID Interface, by 9bitcolor, has its tunes built in.
NextSIDplayer, by em00k, plays PT3 files from its `pt3` folder: copy its whole folder to the stick, and plug in a USB mouse
to choose them.

| NextSID Interface | NextSIDplayer |
| :---: | :---: |
| ![NextSID Interface](images/nextsid-interface.png) | ![NextSIDplayer](images/nextsidplayer.png) |

## A game's own keys

`game.keys` beside `game.nex` (not `.cfg`: some games bring their own), a line a key:

```
left = 5                 # a PC key = Spectrum keys (several with +), or kempston:up/down/left/right/fire
joy_up = kempston:up     # the joystick: joy_up, joy_down, joy_left, joy_right, joy_button0 to joy_button31
joy_button1 = x
# (a game played with Q A O P and SPACE: joy_up = q, joy_down = a, joy_left = o, joy_right = p, joy_button0 = space)
quit = f10               # another key for the pause menu (as Home)
pi = rainspi spiserve    # the Raspberry Pi's program and its arguments (below), or shell, or none
wifi = off               # no WiFi for this game (below)
speed = 3.5              # the CPU at 3.5, 7, 14 or 28 MHz whatever the game asks for (a game made for 3.5 MHz that runs too fast)
```

PC keys by name: `a`-`z`, `0`-`9`, `enter`, `escape`, `backspace`, `tab`, `space`, `left`, `right`, `up`, `down`,
`home`, `end`, `f1`-`f10`, `lshift`, `rshift`, `lctrl`, `rctrl`, `lalt`, `ralt`, `minus`, `equals`, `comma`,
`period`, `slash`. `none` takes a key's binding away.

## Raspberry Pi programs

Some programs for the KS2 and KS3 Nexts do their work on the Next's Pi Zero, which writes straight into the Next's memory
over SPI ([RainSPI](https://matrixlyn.itch.io/rainspi), by 4bitStudio: the Pi works out a storm, the Z80 only copies the changes in). nexplay runs the Pi's own
program, unchanged, on one of the cores it leaves free: put it beside the `.nex` with the same name and no extension
(`RainSPI.nex`, `rainspi`: a folder as it's downloaded) and start the `.nex`. It is run with `spiserve`; a `pi =` line in
the `.keys` file names another program or other arguments. No installing, and none of the `.bas` loaders.

What it has: the SPI link (memory, block RAM and nextregs, when nextreg 0xA0 bit 1 is on), and its sound, through `aplay`.
And its MP3s: `mpg123 ... song.mp3`, sent to the Pi's shell over the UART, plays the `song.mp3` in the game's folder, and
`pkill mpg123` stops it (`nextmp3.c`, with the machine's own libmpg123; RainSPI's opening logo).
Some games carry their Pi program inside the `.nex` instead: they log in to the Pi's shell, send it over and start it. For
those, put `pi = shell` in the game's `.keys` file, or start nexplay with `--pi-shell` (every game, and NextZXOS). It is
off otherwise, as such a game can then run a program of its own on your machine. The shell is only what those games need
(`pishell.c`): NextPi's version, `nextpi-file_receive -nbn`, and running and stopping what was sent; nothing goes to the
machine's own shell. While its program runs, the serial line is that program's own.

NextZXOS's tape loaders work with that shell too: the `.tzx` one, which always needs the Pi, and the `.tap` one's "Load using
Pi audio" (I in its menu, for games with a loader of their own). The Pi plays the tape into the Next's tape input
(`tape.c`), at whichever speed the menu says. While a game listens to it, nexplay runs as fast as the machine can, so
minutes of tape take seconds on a PC. F9 turns the tape's sound on and off (it starts off): what you hear is snippets of it,
as it's going by many times faster than it sounds. Most `.tap` games don't need any of this and load at once with it off.
Not there: compressed recordings in a `.tzx` (CSW with Z-RLE); the log says so if it meets one.

The Pi's programs are 32-bit ARM. THESpectrum and other ARM boards run them as they are. On a PC, the Windows and 64-bit
Linux packages run them in a small ARM computer that qemu emulates (`pi-qemu`, beside nexplay), started when a game needs it
(about a second): SPI, sound and the serial line all work there. As it has no way to the PC's disk or network, the shell
above is always on with it; `pi = none` in the `.keys` file turns the Pi off.

A Linux PC without `pi-qemu` runs them through its own qemu: `sudo apt install qemu-user libc6-armhf-cross` (the second for
those that aren't static builds; or point `QEMU_LD_PREFIX` at a folder with an ARM system's `lib`). A program then has the
serial line and sound, but not the SPI link.

What it hasn't: the older GPIO link, the rest of the Pi's shell (any other line is only logged), and SPI's commands for pausing and resetting the Z80. Outside `pi-qemu` it runs as nexplay
does, as root on THESpectrum: only use Pi programs you trust. The log's "Pi:" lines say what it did, and
`/tmp/nexplay-pi/log.txt` what it printed. To test on a Linux PC: `NEXRUN_PI=program nexrun shot ...`, with the Pi's
program built for that PC.

## WiFi

A program that uses the Next's WiFi (its ESP-01, by AT commands down the UART) gets this machine's own network
connection, whatever it is: TCP and UDP, up to five connections. There is nothing to set up. It says it has joined a network
called `nexplay`, and any name and password a program gives it will do. `127.0.0.1` is this machine, so a server under
test can run beside nexplay.

A game can so reach what this machine can, the internet and the home network, as on a real Next: `wifi = off` in its
`.keys` file stops it. A THESpectrum has no network of its own: with a USB network adapter
it has one ([the install guide](../install/README.md#1-the-stick) says which), and without it a program finds the ESP, but can't connect.

What it hasn't: SSL, being a server, the ESP's own access point, and the UART's interrupts and flow control. It is there for
a program that talks to the ESP itself. SPUN, NextZXOS's package
manager, works.

## If there's no picture on THESpectrum

Consoles with later firmware have an SDL2 without OpenGL. There nexplay uses the console's Mali graphics library directly,
and if that doesn't work, it draws without OpenGL (no curve or noise). It chooses by itself. To make it use one of them,
put a text file `nexplay-video.txt` with one word in it in the stick's `nexplay` folder:

- `mali`: the Mali library directly
- `fb`: without OpenGL
- `sdl`: only the way it has always worked

Delete the file to have it choose again. If nexplay still won't start, `nexplay-log.txt` at the top of the stick says why:
please put it in an [issue](https://github.com/doohan-a/nexplay/issues).

## On a Windows PC

Unpack `nexplay-windows-x86_64.zip` anywhere and start `nexplay.exe`: it asks for a game, or, with a folder called `games`
beside it, shows the menu of what's in there. Or drop a `.nex` on it, or a NextZXOS card image. It runs in a window
(`--full`, or F11, for the full screen; it remembers which). F1 lets the mouse go and a click takes it, F2 picks another game,
F3 changes the CPU's speed, F9 turns the sound of a loading tape on or off. If something goes wrong, `nexplay-log.txt` beside it says what.

## On a Linux PC or board

nexplay isn't tied to THESpectrum: it's an SDL2 program, so it runs on Debian, Ubuntu, Raspberry Pi OS and the like
(glibc 2.28 or later). From [Releases](https://github.com/doohan-a/nexplay/releases), take the package for the machine's
processor: `nexplay-linux-x86_64.tar.gz` for a PC, `-x86` for a 32-bit one, `-arm64` for a 64-bit ARM board, `-armhf` for a 32-bit one (a
Raspberry Pi 2 or later). Each has its own SDL2, used when the system has none, but `-x86`, which needs the
system's. For the CRT look it needs OpenGL, or on a board OpenGL ES 2 (Debian: `sudo apt install libgles2`); without it the picture is drawn plainly. Then:

```
tar xzf nexplay-linux-x86_64.tar.gz && cd nexplay
./nexplay --window ~/games/vortex.nex
./nexplay ~/games
```

Esc, Home or F5 pauses a game (and leaves the menu); F1, F3, F9 and F11 are as on Windows. On an ARM board the menu's shut-down item
really switches the machine off, as on the console.
