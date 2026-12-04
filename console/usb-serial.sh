#!/bin/sh
# A command line on TheSpectrum from a PC, over the USB OTG port: Android's USB gadget switched to a serial port ("acm":
# a COM port on Windows, no driver to install), with a shell kept on its end (/dev/ttyGS0), raw, no echo, so a program
# on the PC can send commands and read what they print. Root, and no password: anyone with a cable in that port has
# the console, which is what it's for. Run by nexplay-start.sh when a file named "usb-serial" is beside it; it lasts
# until the console restarts. Delete "usb-serial" to have the port as it was.
G=/sys/class/android_usb/android0
T=/dev/ttyGS0
PIDF=/tmp/usb-serial.pid
echo "=== USB serial $(date)"
if [ ! -d "$G" ]; then echo "no Android USB gadget ($G)"; exit 1; fi
# what's on the USB buses now (in case the OTG port has something of the console's own on it as a host)
for u in /sys/bus/usb/devices/*; do [ -e "$u/product" ] && echo "usb $(basename "$u"): $(cat "$u/manufacturer" 2>/dev/null) / $(cat "$u/product" 2>/dev/null)"; done
# the OTG port a device, not a host (Allwinner's otg_role: 0 none, 1 host, 2 device; reading usb_device does the same)
U=/sys/devices/platform/sunxi_usb_udc
if [ -e $U/otg_role ]; then
	echo "otg_role was $(cat $U/otg_role)"
	# (the key and the console's own sockets must not be on this port: with the key on it, it went with the switch)
	echo 2 > $U/otg_role 2>/dev/null
	cat $U/usb_device > /dev/null 2>&1        # (reading it is what makes the switch, on Allwinner's kernel)
	sleep 1
	echo "otg_role now $(cat $U/otg_role)"
fi
FORCE=1
# the gadget: off, the serial function on its own, on again (as Android does it)
if [ -n "$FORCE" ] || [ "$(cat $G/functions 2>/dev/null)" != "acm" ] || [ "$(cat $G/enable 2>/dev/null)" != "1" ]; then
	echo 0 > $G/enable
	[ -e $G/f_acm/instances ] && echo 1 > $G/f_acm/instances
	echo 0 > $G/bDeviceClass 2>/dev/null
	echo "TheSpectrum" > $G/iManufacturer 2>/dev/null
	echo "nexplay serial" > $G/iProduct 2>/dev/null
	echo acm > $G/functions
	echo 1 > $G/enable
fi
echo "gadget: enable $(cat $G/enable), functions $(cat $G/functions), state $(cat $G/state 2>/dev/null)"
sleep 3
echo "3 s on: state $(cat $G/state 2>/dev/null), otg_role $(cat /sys/devices/platform/sunxi_usb_udc/otg_role 2>/dev/null)"
dmesg 2>/dev/null | grep -i -E 'udc|otg|gadget|usb0|vbus|android|acm|role' | tail -25
ls -l $T 2>&1
# the shell on it, once (and again whenever it ends: the PC closing the port, an "exit")
if [ -f $PIDF ] && kill -0 "$(cat $PIDF)" 2>/dev/null; then echo "shell already there ($(cat $PIDF))"; exit 0; fi
(
	while true; do
		stty -F $T raw -echo 2>/dev/null
		cd /tmp/pcu 2>/dev/null
		cat $T | sh > $T 2>&1                 # (through a pipe: not interactive, so no prompt and nothing echoed)
		sleep 1
	done
) > /dev/null 2>&1 &
echo $! > $PIDF
echo "shell on $T ($(cat $PIDF))"
