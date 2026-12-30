#!/bin/sh
# The three drivers usb-net.sh loads (mii.ko, usbnet.ko, cdc_ether.ko), for THESpectrum's own kernel (firmware 1.0.0's:
# Linux 3.4.39). Run on Linux (or WSL), in a folder of its own, with gcc, make, flex, bison, bc and python3:
#   sh build-modules.sh LINUX COMPILER- [CRCS]
#     LINUX      Allwinner's kernel source: github.com/allwinner-zh/linux-3.4-sunxi, unpacked on a case-sensitive disk
#     COMPILER-  the prefix of Linaro's GCC 4.6.3 (2012.02), which the console's kernel was built with:
#                .../bin/arm-linux-gnueabi- (launchpad.net/linaro-toolchain-binaries, gcc-linaro-arm-linux-gnueabi-2012.02)
#     CRCS       "function checksum" a line, as the console's kernel exports them; without it, those of this build
# kernel-config beside this has the settings, found by comparing those checksums: Allwinner's Android ones for the H3,
# less tracing, SPI, thermal, PHYLIB, NETDEVICES, MD, HIDRAW, DEBUG_BUGVERBOSE and DETECT_HUNG_TASK, with page poisoning.
# Every function these three call then has the console's checksum, so its kernel takes them.
set -e
L=$(cd "$1" && pwd); export ARCH=arm CROSS_COMPILE="$2"; H=$(cd "$(dirname "$0")" && pwd); O=$PWD/kernel; M=$PWD/modules
mkdir -p "$O" "$M"; cp "$H/kernel-config" "$O/.config"
yes "" | make -C "$L" O="$O" oldconfig > /dev/null
if [ -n "$3" ]; then awk '$1 != "?" { printf "0x%s\t%s\tvmlinux\tEXPORT_SYMBOL\n", $2, $1 }' "$3" > "$O/console.symvers"
else make -k -C "$L" O="$O" -j"$(nproc)" vmlinux > kernel.log 2>&1 || true
	find "$O" -name '*.o' ! -name built-in.o | xargs "${CROSS_COMPILE}nm" 2>/dev/null | awk '$3 ~ /^__crc_/ { print "0x" substr($1, length($1) - 7) "\t" substr($3, 7) "\tvmlinux\tEXPORT_SYMBOL" }' | sort -u > "$O/console.symvers"; fi
make -C "$L" O="$O" modules_prepare > /dev/null
cp "$O/console.symvers" "$O/Module.symvers"
cp "$L/drivers/net/mii.c" "$L/drivers/net/usb/usbnet.c" "$L/drivers/net/usb/cdc_ether.c" "$M"
echo 'obj-m := mii.o usbnet.o cdc_ether.o' > "$M/Makefile"
make -C "$L" O="$O" M="$M" modules
for m in mii usbnet cdc_ether; do "${CROSS_COMPILE}strip" --strip-debug "$M/$m.ko"; done
ls -l "$M"/*.ko
