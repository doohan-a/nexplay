#!/bin/sh
# sunxi-fel.exe for Windows, built from source with Zig's C compiler: linux-sunxi's sunxi-tools v1.4.2 (the last
# release that needs nothing but libusb; GPL-2.0) and libusb 1.0.30 (LGPL-2.1, its WinUSB backend), linked into one
# .exe with no DLLs. Downloads both from GitHub into build/fel/src; the result is build/fel/sunxi-fel.exe.
#   ZIG=/path/to/zig sh install/fel/build-sunxi-fel.sh
set -e
cd "$(dirname "$0")/../.."
ZIG=${ZIG:-zig}
OUT=build/fel; SRC=$OUT/src
mkdir -p $SRC $OUT/obj
cd $SRC
[ -f sunxi-tools-1.4.2.zip ] || curl -sSL -o sunxi-tools-1.4.2.zip https://github.com/linux-sunxi/sunxi-tools/archive/refs/tags/v1.4.2.zip
[ -f libusb-1.0.30.tar.bz2 ] || curl -sSL -o libusb-1.0.30.tar.bz2 https://github.com/libusb/libusb/releases/download/v1.0.30/libusb-1.0.30.tar.bz2
[ -d sunxi-tools-1.4.2 ] || unzip -q sunxi-tools-1.4.2.zip
[ -d libusb-1.0.30 ] || tar xjf libusb-1.0.30.tar.bz2
mkdir -p cfg
cat > cfg/config.h <<'EOF'
/* libusb's config.h for a MinGW-style build with Zig (Windows, WinUSB backend) */
#define DEFAULT_VISIBILITY __attribute__((visibility("default")))
#define ENABLE_LOGGING 1
#define PLATFORM_WINDOWS 1
#define PRINTF_FORMAT(a, b) __attribute__((__format__(__printf__, a, b)))
#define HAVE_STRUCT_TIMESPEC 1
#define _GNU_SOURCE 1
EOF
L=libusb-1.0.30/libusb; S=sunxi-tools-1.4.2; T="-target x86_64-windows-gnu -O2"
O=../obj
for f in core descriptor hotplug io strerror sync os/events_windows os/threads_windows os/windows_common os/windows_winusb os/windows_usbdk; do
	"$ZIG" cc $T -c -Icfg -I$L -o $O/$(basename $f).o $L/$f.c
done
"$ZIG" cc $T -std=gnu99 '-DVERSION="v1.4.2 (nexplay build, libusb 1.0.30)"' -I$S/include -I$S -I$L -o ../sunxi-fel.exe \
	$S/fel.c $S/progress.c $S/soc_info.c $O/*.o -lsetupapi -lole32 -ladvapi32 -lws2_32
rm -f ../sunxi-fel.pdb
cp $S/LICENSE.md ../sunxi-tools-LICENSE.md 2>/dev/null || true
cp libusb-1.0.30/COPYING ../libusb-COPYING 2>/dev/null || true
ls -l ../sunxi-fel.exe
