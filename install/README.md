# nexplay on THESpectrum: installing it

This puts nexplay on a stock THESpectrum so that the console boots straight into it, in about 6 seconds. Two things
are needed:

1. **One small file on the console**, `/etc/init.d/S97nexplay`, its boot script. It's added once, over the console's
   FEL mode (below). It is the only change to the console; take it off again and the console is exactly as it was.
2. **A USB stick** with nexplay and your games on it. Without the stick (or with a file named `nexplay-off` at its top),
   the console boots its own menu as before.

The scripts, the player and the FEL tool are in this package. A few files it needs are other people's and aren't ours to
pass on, so the scripts fetch them for you from where they're published, and check them (`Get-Parts.ps1`):

- **The boot files for FEL mode**, from PCUAE's FEL kit for THESpectrum (a 72 MB download). PCUAE's page opens in your
  browser; click its download button, and the script takes the three files it needs out of what you saved. You don't run
  PCUAE's setup, and PCUAE isn't installed.
- **`48.rom`**, the Sinclair 48K ROM, from the Fuse emulator's source on GitHub. Some games need it.

You can fetch them beforehand, so you aren't waiting for a download with the console open:

```
powershell -ExecutionPolicy Bypass -File install\Get-Parts.ps1
```

nexplay's source is at https://github.com/doohan-a/nexplay, under the GNU GPL, version 3 (`LICENSE`).

## Thanks

This only exists because **PCUAE** (Project Carousel USB Anniversary Edition) by **Spannernick** and co, and
**TheC64 community**'s FEL-mode rescue boot, showed that these consoles could be opened up, started in FEL mode and
given a boot script of their own. The H3 boot parts (`fes1.fex`, `u-boot.fex`) and the rescue system are TheC64
community's builds, as PCUAE packages them; `sunxi-fel` is [linux-sunxi](https://linux-sunxi.org)'s. Thank you all. (`fel\THIRD-PARTY.txt`
says what each part is and where it comes from.) And to **apewo**, whose notes improved the FEL and driver steps below.

## What you need

- A Windows PC, and a **USB-A to USB-A cable** from it to the console: the same flat plug at both ends, as below. (A
  cable from the PC to the console's USB-C socket only powers it: the PC sees nothing.)
- The console's usual power, on its USB-C socket.
- A small Phillips screwdriver.
- A USB stick formatted **FAT32**.

<img src="images/usb-a-to-a-cable.jpg" width="450" alt="A USB-A to USB-A cable: the same flat USB plug at both ends">

## 1. The stick

First find out which **drive letter** Windows gave your stick:

1. Plug the stick into the PC and open **File Explorer** (Windows key + E), then **This PC**.
2. Look for the stick under *Devices and drives*. Its letter is in brackets after its name, such as `USB Drive (E:)`.
3. If you're not sure which one it is, unplug the stick and see which drive disappears, then plug it back in.

`E:` below is only an example: **put your own stick's letter in its place**. If yours is `F:`, the command ends in
`-Drive F:`. Check it before you press Enter, so the files don't go onto another drive.

```
powershell -ExecutionPolicy Bypass -File install\Prepare-Stick.ps1 -Drive E:
```

That makes two folders on the stick, `nexplay` (the player) and `ZX-Next-Games`. Copy your `.nex` games into `ZX-Next-Games` (a game that
comes with its own folder can keep it). Add `-UsbShell` for a root shell over USB from a PC (for development, with
`tools\specsh.ps1`); leave it off otherwise. Run it again after a new build to update the player.

**NextZXOS**, the Spectrum Next's own system (its menu, the file browser and NextBASIC), is optional: add `-NextZXOS` to
the command above. It downloads the official emulator package from the Spectrum Next's site (69 MB) and puts it on the
stick (1.1 GB, so it takes 5 to 10 minutes), and it's then first in nexplay's menu. Running it again never replaces a
NextZXOS that's already there: what you've saved is inside its card image. Inside NextZXOS, the stick's
`ZX-Next-Games` folder is drive `D:`, so you can open your games from the Browser too. What you save on `D:` goes into
that folder on the stick a couple of seconds after NextZXOS has finished writing, but a file you delete or rename there stays
on the stick under its old name.

**A network, for games that use the Next's WiFi**, is optional too: plug a USB network adapter into another of the three USB
sockets on the Home button's side, with a cable to your router, before you switch on. nexplay's drivers for it are on the stick,
in `nexplay\net`. So far they're for the console's **firmware 1.0.0** only, and tried with one adapter, an ASIX **AX88179B**; others
with the standard "CDC Ethernet" mode may work. `nexplay-net.txt` at the top of the stick says how it went: *connected* is good.
To do without it, delete `nexplay\net`.

## 2. The console, in FEL mode

1. Switch the console off and unplug everything.

2. Turn it over and undo the **five screws**, which are down in the holes the arrows show.

   <img src="images/screws.jpg" width="600" alt="The underside of the console, with arrows to the five screw holes: one at the top, one on each side, and two at the bottom corners">

3. Turn it the right way up, holding the two halves together, and lift the top (the keyboard) gently. It's attached by
   ribbon cables: fold it back without pulling them.

4. Find the **FEL button**: a tiny push button at the bottom right of the main board (the one with the black heatsink),
   beside the screw.

   <img src="images/fel-button.jpg" width="600" alt="The open console, with an arrow to the FEL button at the bottom right corner of the main board">

   <img src="images/fel-button-close-up.jpg" width="400" alt="The FEL button close up, just left of the screw in the board's corner">

5. Plug one end of the USB-A to USB-A cable into the PC, and have the console's power (USB-C, 5V DC) ready. Don't connect
   either to the console yet: **the USB-A cable alone can power it**, and FEL mode only starts if the button is already
   down when the power arrives.

6. **Press the FEL button and hold it down.** Still holding it:
   - plug the USB-A cable into the console's USB socket **next to the TV (HDMI) socket** (the other three USB sockets don't
     work for this);
   - straight after, plug in its power, so it doesn't have to run from the PC alone;
   - keep holding for about 5 seconds more, then let go.

   <img src="images/cable-socket.jpg" width="700" alt="The back of the console, with an arrow to the USB socket on its own, just left of the TV socket">

The console is now in FEL mode (the screen stays black). Leave both cables in.

## 3. Install

With the console in FEL mode:

```
powershell -ExecutionPolicy Bypass -File install\Install-TheSpectrum.ps1
```

It finds the console, loads the rescue system into the console's RAM (a small Linux with a shell over USB), waits for its USB serial port, mounts the console's system partition, adds `S97nexplay`, checks
it (MD5, and a syntax check by the console's own shell), unmounts and syncs. It takes about a minute.

**The first time**, Windows has no driver for FEL mode. The script notices, offers to download **Zadig** (from its
author's GitHub releases) and starts it: choose **Options > List All Devices**, pick the device with USB ID
**1F3A EFE8** (it may be called "Unknown Device"), make sure **WinUSB** is selected, click **Install Driver**, close
Zadig, and the script carries on. You won't need to do this again.

**The serial port** comes next, once the rescue system is running. Windows normally sets it up by itself. If it doesn't, the
script says so, shows the device's USB ID and offers Zadig again. This time pick the device with **that** ID, press the small
arrows until the box beside them says **USB Serial (CDC)**, and click **Install Driver**. Leave the console on while you do.

**Windows may show two new drives and offer to format them. Click Cancel: never format them.** They're the console's own
storage, which the rescue system shares with the PC.

When it says *Done*: switch the console off, unplug the PC and put the case back together. Plug the stick into one of the
**three USB sockets on the Home button's side**, such as the one below, not the one the cable was in, and switch it on.

<img src="images/stick-socket.jpg" width="700" alt="The back of the console, with an arrow to the third USB socket from the Home button">

## Taking it off

The same, with `-Uninstall`: the console boots its own menu again, as it was. (On a console already running nexplay
with the USB shell on, `tools\specfastboot.ps1 -Remove -Reboot` does it over the USB-A cable, with no FEL.)

## If something goes wrong

- **Nothing found in FEL mode:** check it's the USB-A to USB-A cable, in the socket next to the TV (HDMI) one. Then unplug
  **both** cables from the console, as either one can power it, and do step 6 again: button first, then the cables. If the TV
  shows the console starting, the button wasn't down in time.
- **The boot files don't arrive:** download the kit yourself from PCUAE's THESpectrum downloads page, then run
  `Get-Parts.ps1 -From "the file"`.
- **The rescue system's serial port doesn't appear:** with the console still on, open Device Manager. A new device under
  *Other devices* has no driver: start Zadig (if the script downloaded it, it's beside the script) and give it
  **USB Serial (CDC)**, as in step 3. When a port such as *COM5* shows under *Ports (COM & LPT)*, go on from there, with your
  own number:

  ```
  powershell -ExecutionPolicy Bypass -File install\Install-TheSpectrum.ps1 -SkipFel -Port COM5
  ```

  If there's no new device at all, unplug both cables and start again from step 2.
- **The console boots but the TV says "no signal":** switch the TV on first, then the console.
- **nexplay doesn't start:** after three tries the console starts its own menu. `nexplay-boot.txt` and
  `nexplay-log.txt` at the top of the stick say what happened.
- The install changes nothing until the very end, and then only that one file. If it stops part way, run it again.

## Building the package (for nexplay's developers)

```
sh build.sh                                   # build\arm\nexplay, nexrun
sh install/fel/build-sunxi-fel.sh             # build\fel\sunxi-fel.exe, from source (downloads sunxi-tools, libusb)
powershell -ExecutionPolicy Bypass -File install\Make-Package.ps1
```

The result is `build\nexplay-thespectrum.zip`, with nothing in it that isn't ours or free to pass on.

`-Private` makes `nexplay-thespectrum-private.zip` instead, for your own use, **not for publishing**: the boot files and
`48.rom` are in it, and a rescue system made from THESpectrum's own firmware, which shows Windows no drives
(`node install/rescue/make-rescue.mjs nanda.img build/rescue/nexplay-rescue.img`; `nanda.img` is a console's boot
partition, `dd if=/dev/nanda` with the USB shell).
