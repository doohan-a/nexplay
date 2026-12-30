#!/bin/sh
# A USB network adapter on THESpectrum, for nexplay's WiFi (its ESP-01 uses the console's own network). Run in the
# background by nexplay-start.sh when this folder (nexplay/net/ on the stick) is there; what it says goes in the log.
# The console's system has no drivers for one: mii.ko, usbnet.ko and cdc_ether.ko here are Linux 3.4.39's, built to match
# its kernel (tools: usbnet/build-modules.sh), and loaded from the stick: nothing on the console changes.
# It works with an adapter that has the standard "CDC Ethernet" mode: ASIX's AX88179A/B, whose third mode it is, and those
# that have only that. If loading the drivers ever stops the console, the next start sees "trying" here and leaves them.
N=$(cd "$(dirname "$0")" && pwd)
S=${NEXNET_SYS:-/sys}
say() { echo "[$(cut -d' ' -f1 /proc/uptime)] net: $*"; }

# (nexplay has started again: the first one's still at it)
if pidof nexnet > /dev/null; then say "running already"; exit 0; fi

# the adapter, if there's one (up to 5 s: it may still be starting)
find_it() {
	for d in "$S"/bus/usb/devices/*; do
		[ -e "$d/idVendor" ] || continue
		id="$(cat "$d/idVendor"):$(cat "$d/idProduct")"
		[ "$id" = 0b95:1790 ] && { A=$d; return 0; }
		for i in "$d"/*:*; do
			[ "$(cat "$i/bInterfaceClass" 2>/dev/null)$(cat "$i/bInterfaceSubClass" 2>/dev/null)" = 0206 ] && { A=$d; return 0; }
		done
	done
	return 1
}
i=0; A=
until find_it; do i=$((i + 1)); [ $i -ge 10 ] && { say "no USB network adapter"; exit 0; }; sleep 0.5; done
say "adapter $id ($(cat "$A/product" 2>/dev/null), version $(cat "$A/bcdDevice" 2>/dev/null)), in mode $(cat "$A/bConfigurationValue") of $(cat "$A/bNumConfigurations")"

if [ "$(uname -r)" != 3.4.39 ]; then say "its drivers are for Linux 3.4.39, not $(uname -r)"; exit 1; fi
# (tried only with firmware 1.0.0's kernel: a file named "any-firmware" here tries them on another)
case "$(uname -v)" in
*"Aug 1 23:31:06 UTC 2024"*) ;;
*) if [ ! -e "$N/any-firmware" ]; then say "its drivers are for firmware 1.0.0, and this is another ($(uname -v)): not loaded"; exit 1; fi ;;
esac
if [ -e "$N/trying" ]; then say "the drivers stopped the console last time, so they weren't loaded (delete nexplay/net/trying to try again)"; exit 1; fi
echo "loading the network drivers" > "$N/trying"; sync
for m in mii usbnet cdc_ether; do
	grep -q "^$m " /proc/modules && continue
	if ! e=$(insmod "$N/$m.ko" 2>&1); then say "$m.ko wasn't loaded: $e"; dmesg | tail -4; rm -f "$N/trying"; sync; exit 1; fi
done
say "drivers loaded"

# ASIX: its standard mode is the third (the first is ASIX's own, the second NCM)
if [ "$id" = 0b95:1790 ]; then
	if [ "$(cat "$A/bNumConfigurations" | tr -d ' ')" -lt 3 ]; then say "this ASIX adapter has no standard mode"; rm -f "$N/trying"; sync; exit 1; fi
	[ "$(cat "$A/bConfigurationValue")" = 3 ] || echo 3 > "$A/bConfigurationValue"
fi
i=0; F=
while [ -z "$F" ] && [ $i -lt 20 ]; do
	for f in "$S"/class/net/*; do
		case "$(readlink -f "$f/device/driver" 2>/dev/null)" in */cdc_ether) F=${f##*/} ;; esac
	done
	[ -z "$F" ] && sleep 0.25; i=$((i + 1))
done
if [ -z "$F" ]; then say "no network interface came of it"; dmesg | tail -12; rm -f "$N/trying"; sync; exit 1; fi
say "interface $F"
# (the test is over once it's run for a few seconds; not many, or switching off soon after looks like a crash)
( sleep 3; rm -f "$N/trying"; sync ) &
# (run from /tmp: the stick can drop out for a moment)
cp "$N/nexnet" /tmp/nexnet; chmod +x /tmp/nexnet
( sleep 12; say "after 12 s: carrier $(cat "$S/class/net/$F/carrier" 2>/dev/null), $(cat "$S/class/net/$F/operstate" 2>/dev/null)"; dmesg | grep -i "usb\|eth\|cdc" | tail -12 ) &
/tmp/nexnet "$F"
say "nexnet ended ($?)"
dmesg | tail -12
