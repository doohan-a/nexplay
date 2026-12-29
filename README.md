<h1><img src="docs/images/logo.svg" width="465" alt="nexplay"></h1>

ZX Spectrum Next games and software running on Retro Games **The Spectrum**. Switch the console on and, about 6 seconds after its red light comes
on, you're in a menu of your Next games (`.nex` files). It can run **NextZXOS**, the Next's own system, too. Generally we see about 48-50 fps for most games and software that I've tried.

nexplay is a Next emulator written in C for the console's small processor, with a bunch scripts to install it.

| | |
| :---: | :---: |
| ![nexplay's menu of games](docs/images/menu.png) | ![RainSPI: a rainy street at night](docs/images/rainspi-street.png) |
| The menu | [RainSPI](https://matrixlyn.itch.io/rainspi), by 4bitStudio |
| ![Multara: an isometric board with heroes and foes](docs/images/multara.png) | ![Atic Atac: the knight and some monsters in a castle room](docs/images/atic-atac.png) |
| [Multara](https://multaragames.itch.io/multara), by MultaraGames | [Atic Atac Remake](https://9bitcolor.itch.io/atic-atac-next), by 9bitcolor |
| ![NextZXOS's menu](docs/images/nextzxos.png) | ![Multara with scanlines, the CRT curve and RF noise](docs/images/look-all.jpg) |
| [NextZXOS](https://www.specnext.com/latestdistro/) | Multara with scanlines, CRT curve and RF noise on |
| ![NXModPlayer playing an Amiga MOD: its pattern, level meters and scopes](docs/images/nxmodplayer.png) | ![NextSID Interface playing a tune: waveforms over a blue portrait](docs/images/nextsid-interface.png) |
| [NXModPlayer](https://github.com/em00k/NXModPlayer), by em00k and 9bitcolor | [NextSID Interface](https://github.com/em00k/NextSID), by 9bitcolor and em00k |

The games and music players aren't part of nexplay: they're their authors' own, at the links. There's more on
[how the picture can look](docs/PLAYING.md#the-picture).

## What it does

- Layer 2, tilemap, sprites, the Z80N at 3.5 to 28 MHz, DMA, AY sound, sampled sound, and the mouse and joystick.
- The Home key on the back pauses a game: change its speed or the picture, then carry on.
- Scanlines, smooth or whole-step scaling, and a CRT picture with a curve and RF noise.
- Your own keys and joystick buttons for each game.
- Programs for the Next's Raspberry Pi, such as RainSPI, with the Pi's part on one of the console's spare cores.

It's an emulator still being worked on: not every Next program runs but alot do already!

## Install it

You need a Windows PC, a FAT32 USB stick, a USB-A to USB-A cable and a small screwdriver. The console is opened once, to
press a button inside, and one small file is added to it. Without the stick it starts its own menu as before, and the
file can be taken off again.

1. Download `nexplay-thespectrum.zip` from [Releases](https://github.com/doohan-a/nexplay/releases) and unzip it (or
   [build it](docs/DEVELOPING.md)).
2. Follow the **[install guide](install/README.md)**.

You do this at your own risk.

On a **Windows PC**, there's nothing to install: unpack `nexplay-windows-x86_64.zip` from Releases and start `nexplay.exe`. See
[Playing](docs/PLAYING.md#on-a-windows-pc).

On a **Linux PC or board** (Debian, Ubuntu, Raspberry Pi OS...), nor there: unpack
`nexplay-linux-x86_64.tar.gz` (or `-x86`, `-arm64`, `-armhf`) from Releases and run `./nexplay --window game.nex`. See
[Playing](docs/PLAYING.md#on-a-linux-pc-or-board).

## More

- [Playing](docs/PLAYING.md): keys, joysticks, a game's own settings, Raspberry Pi programs.
- [Developing](docs/DEVELOPING.md): the source, building, and working on the console from a PC.


## Thanks

To **PCUAE** (Spannernick and co) and **TheC64 community**, who showed how these consoles can be opened up;
[linux-sunxi](https://linux-sunxi.org) for `sunxi-fel`; [JNext](https://github.com/jorgegv/jnext), whose findings got
Atic Atac Next going; and the Spectrum Next team.

nexplay isn't connected with Retro Games Ltd, SpecNext Ltd, Amstrad or Sky.

## Licence

[GNU GPL, version 3](LICENSE). The packages also carry other people's work: qemu, the Linux kernel, the GNU C library, SDL2,
sunxi-tools and the libraries they use. **[THIRD-PARTY.md](THIRD-PARTY.md)** lists it all, with each one's licence and a link to
its source, and says how to ask for a copy of the source.
