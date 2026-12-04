#!/bin/sh
# Builds nexplay with Zig's C compiler (any OS):
#   build/arm/nexplay, build/arm/nexrun   32-bit ARM Linux, hard float, Cortex-A7, glibc 2.28 or later
#                                         (THESpectrum and the other PCUAE boxes)
#   build/nexrun(.exe)                    this machine, for tests (nexrun trace / bench)
#   build/nexwin.exe                      on Windows: the player in a window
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
"$ZIG" cc $ARM -O2 -s $WARN -o build/arm/nexplay src/nexplay.c src/crt.c src/nextpi.c src/nextmp3.c build/arm/nextcore.o -ldl -lpthread -lm
"$ZIG" cc $ARM -O2 -s $WARN -o build/arm/nexrun src/nexrun.c src/nextpi.c build/arm/nextcore.o -lpthread
"$ZIG" cc -O2 $WARN -o build/nexrun$([ -n "$WINDIR" ] && echo .exe) src/nexrun.c src/nextpi.c $([ -n "$WINDIR" ] && echo src/nextpi-wsl.c) src/nextcore.c
# (a game's Raspberry Pi program, for nexwin, in WSL: nextpi-wsl.c's Linux half)
[ -n "$WINDIR" ] && "$ZIG" cc -target x86_64-linux-gnu.2.31 -O2 -s $WARN -o build/nextpi-wsl src/nextpi-wsl.c src/nextpi.c -lpthread
# on Windows, nexwin too: the player in a window, for trying games on the PC
[ -n "$WINDIR" ] && "$ZIG" cc -O2 $WARN -o build/nexwin.exe src/nexwin.c src/nextpi-wsl.c src/nextmp3.c src/nextcore.c -lgdi32 -lwinmm -lcomdlg32 -luser32 -Wl,--subsystem,windows
ls -l build/arm/nexplay build/arm/nexrun
