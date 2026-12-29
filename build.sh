#!/bin/sh
# Builds nexplay with Zig's C compiler (any OS):
#   build/arm/nexplay, build/arm/nexrun   32-bit ARM Linux, hard float, Cortex-A7, glibc 2.28 or later
#                                         (THESpectrum and the other PCUAE boxes)
#   build/x86_64, build/x86, build/arm64  nexplay for Linux on a PC (64 and 32-bit) or an arm64 board (Debian, Ubuntu...),
#                                         glibc 2.28 or later; they need the system's SDL2 (Debian: libsdl2-2.0-0)
#   build/nexplay.exe                     Windows (64-bit); it needs SDL2.dll beside it
#   build/pi-qemu/nextpi-arm              the first program of the ARM computer qemu emulates for the Pi's (pivm.c)
#   build/nexrun(.exe)                    this machine, for tests (nexrun trace / bench)
#   build/nexwin.exe                      on Windows: the older player in a window
# ZIG=/path/to/zig if zig isn't on the PATH.
set -e
cd "$(dirname "$0")"
ZIG=${ZIG:-zig}
ARM="-target arm-linux-gnueabihf.2.28 -mcpu=cortex_a7"
WARN="-Wall -Wno-misleading-indentation"
mkdir -p build/arm
# The core with fixed addresses (clang's static relocation model; Zig asks for position-independent code for this target
# and won't take -fno-pic): its globals (the Z80's registers, the machine's state) are then a movw/movt each, not a load
# from a table and an add of the PC, and on the Cortex-A7 the emulation is about 16% faster (NXModPlayer at 28 MHz needs
# it). The loader puts in the addresses as the program starts.
"$ZIG" cc $ARM -O2 $WARN -c -Xclang -mrelocation-model -Xclang static -o build/arm/nextcore.o src/nextcore.c
"$ZIG" cc $ARM -O2 -s $WARN -o build/arm/nexplay src/nexplay.c src/crt.c src/fbout.c src/stick.c src/nextpi.c src/pivm.c src/pishell.c src/tape.c src/esp.c src/nextmp3.c src/vfat.c build/arm/nextcore.o -ldl -lpthread -lm
"$ZIG" cc $ARM -O2 -s $WARN -o build/arm/nexrun src/nexrun.c src/nextpi.c src/pivm.c src/pishell.c src/tape.c src/esp.c src/vfat.c build/arm/nextcore.o -lpthread
# Linux desktops and boards: the same player, built for their processor
for T in x86_64 x86 arm64; do
  case $T in x86_64) TGT=x86_64-linux-gnu.2.28 ;; x86) TGT=x86-linux-gnu.2.28 ;; arm64) TGT=aarch64-linux-gnu.2.28 ;; esac
  mkdir -p build/$T
  "$ZIG" cc -target $TGT -O2 -s $WARN -o build/$T/nexplay src/nexplay.c src/crt.c src/fbout.c src/stick.c src/nextpi.c src/pivm.c src/pishell.c src/tape.c src/esp.c src/nextmp3.c src/vfat.c src/nextcore.c -ldl -lpthread -lm
done
"$ZIG" cc -O2 $WARN -o build/nexrun$([ -n "$WINDIR" ] && echo .exe) src/nexrun.c src/nextpi.c src/pivm.c src/pishell.c src/tape.c src/esp.c src/nextcore.c src/vfat.c $([ -n "$WINDIR" ] && echo -lws2_32) -lpthread
# Windows
"$ZIG" cc -target x86_64-windows-gnu -O2 -s $WARN -o build/nexplay.exe src/nexplay.c src/crt.c src/nextpi.c src/pivm.c src/pishell.c src/tape.c src/esp.c src/nextmp3.c src/vfat.c src/nextcore.c -lgdi32 -lwinmm -lcomdlg32 -luser32 -lws2_32 -lpthread -Wl,--subsystem,windows
# the ARM computer's first program, for PCs of either kind
mkdir -p build/pi-qemu
"$ZIG" cc -target arm-linux-musleabihf -mcpu=cortex_a7 -static -O2 -s $WARN -o build/pi-qemu/nextpi-arm src/pivm-arm.c src/nextpi.c -lpthread
# on Windows, nexwin too: the player in a window, for trying games on the PC
[ -n "$WINDIR" ] && "$ZIG" cc -O2 $WARN -o build/nexwin.exe src/nexwin.c src/esp.c src/pivm.c src/pishell.c src/tape.c src/nextmp3.c src/nextcore.c src/vfat.c -lgdi32 -lwinmm -lcomdlg32 -luser32 -lws2_32 -lpthread -Wl,--subsystem,windows
ls -l build/arm/nexplay build/arm/nexrun build/x86_64/nexplay build/arm64/nexplay build/x86/nexplay build/nexplay.exe build/pi-qemu/nextpi-arm
