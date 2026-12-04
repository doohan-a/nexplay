#!/bin/sh
# What TheSpectrum's USB OTG port could be, for talking to a PC over it: a report only (it changes nothing), run by
# nexplay-start.sh when this file is beside it, into nexplay-log.txt. Whether the board can be a USB device (a "gadget":
# a serial port or a network adapter on the PC's side) depends on its kernel: a device controller (UDC), configfs or the
# g_serial / g_ether modules, and the OTG port's mode.
echo "=== USB OTG probe $(date)"
uname -r
echo "--- device controllers (/sys/class/udc): what a gadget would use"
ls -l /sys/class/udc 2>&1
for u in /sys/class/udc/*; do [ -e "$u" ] && echo "$u: state $(cat "$u/state" 2>/dev/null), speed $(cat "$u/current_speed" 2>/dev/null)"; done
echo "--- the OTG port's mode (device tree dr_mode)"
find /proc/device-tree -name dr_mode 2>/dev/null | while read f; do echo "$f: $(cat "$f" | tr -d '\0')"; done
echo "--- configfs"
grep configfs /proc/filesystems 2>&1
mount | grep configfs
ls /sys/kernel/config 2>&1
echo "--- gadget modules"
find /lib/modules/"$(uname -r)" \( -name 'g_*' -o -name 'usb_f_*' -o -name 'libcomposite*' -o -name '*musb*' -o -name '*sunxi*udc*' \) 2>/dev/null
lsmod 2>&1 | grep -i -E 'gadget|g_|usb_f|composite|musb|udc|otg'
echo "--- the kernel's own options"
{ zcat /proc/config.gz 2>/dev/null || cat "/boot/config-$(uname -r)" 2>/dev/null; } | grep -E 'CONFIG_USB_(GADGET|G_SERIAL|ETH|CONFIGFS|LIBCOMPOSITE|MUSB|SUNXI|OTG|F_)' | head -40
echo "--- the kernel's messages about it"
dmesg 2>/dev/null | grep -i -E 'musb|otg|udc|gadget|g_serial|g_ether|rndis' | tail -20
echo "--- gadget serial ports, USB network interfaces"
ls /dev/ttyGS* 2>&1
ls /sys/class/net 2>&1
echo "--- Android's USB gadget (/sys/class/android_usb): what it can be (f_*) and what it is now"
for a in /sys/class/android_usb/*; do
	[ -e "$a" ] || continue
	echo "$a:"; ls "$a" 2>&1 | tr '\n' ' '; echo
	for k in enable state functions idVendor idProduct iManufacturer iProduct iSerial bDeviceClass; do
		[ -e "$a/$k" ] && echo "  $k = $(cat "$a/$k" 2>/dev/null | tr '\n' ' ')"
	done
	for fdir in "$a"/f_*; do [ -e "$fdir" ] && echo "  $(basename "$fdir"): $(ls "$fdir" 2>/dev/null | tr '\n' ' ')"; done
done
[ -e /sys/class/android_usb/android0/f_acm/acm_transports ] && echo "acm_transports = $(cat /sys/class/android_usb/android0/f_acm/acm_transports)"
[ -e /sys/class/android_usb/android0/f_rndis/ethaddr ] && echo "rndis ethaddr = $(cat /sys/class/android_usb/android0/f_rndis/ethaddr)"
ls -l /sys/devices/platform/sunxi_usb_udc 2>&1 | head -20
cat /sys/devices/platform/sunxi_usb_udc/otg_role 2>/dev/null; ls /sys/devices/platform/sunxi_usb_udc/ 2>/dev/null | tr '\n' ' '; echo
echo "--- the USB buses (host side)"
ls /sys/bus/usb/devices 2>&1
echo "=== end of probe"
