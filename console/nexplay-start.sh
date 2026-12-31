#!/bin/sh
# nexplay on THESpectrum: started by the console's S97nexplay (install: nexplay/ at the top of the USB stick),
# or by PCUAE's ZEsarUX mode in place of ZEsarUX when this folder (Modes/ZEsarUX_Mode/nexplay/) has a file named
# "enabled". It shows a menu of the .nex files in ZX-Next-Games at the top of the USB stick (mounted at /tmp/pcu).
# The log, nexplay-log.txt at the top of the stick, says what nexplay found and how fast it runs. If this folder has a
# file named "bench", the log starts with speed tests (before the menu): of the games it names, one a line from
# ZX-Next-Games, or of the first game. With usb-probe.sh here, the log has a report of what the USB OTG port could be.
D=$(cd "$(dirname "$0")" && pwd)       # (this folder, wherever it is on the stick)
GAMES=/tmp/pcu/ZX-Next-Games
LOG=/tmp/pcu/nexplay-log.txt
cd "$D" || exit 1
chmod +x nexplay nexrun nexrun.old 2>/dev/null
{
	echo "=== nexplay $(date) (up $(cut -d" " -f1 /proc/uptime) s)"
	uname -a
	grep -E 'Hardware|CPU part' /proc/cpuinfo | sort -u
	echo "cpu0: $(cat /sys/devices/system/cpu/cpu0/cpufreq/scaling_governor 2>/dev/null) $(cat /sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq 2>/dev/null) kHz"
} > "$LOG" 2>&1
{   # (in the background: the USB serial's set-up waits a few seconds, and nexplay needn't)
	[ -e "$D/usb-probe.sh" ] && sh "$D/usb-probe.sh"   # (what the USB OTG port could be: a report only)
	[ -e "$D/usb-serial" ] && sh "$D/usb-serial.sh"     # (a command line from a PC over the OTG port)
} >> "$LOG" 2>&1 &
if [ -e "$D/net/usb-net.sh" ]; then
	# a USB network adapter: its own log, copied to the stick while it's new (nexplay-net.txt), as it runs on
	sh "$D/net/usb-net.sh" >> /tmp/nexplay-net.txt 2>&1 &
	( for t in 3 5 10 15 30 60 120; do sleep $t; cp /tmp/nexplay-net.txt /tmp/pcu/nexplay-net.txt 2>/dev/null; done; sync ) &
fi
if [ -e "$D/bench" ]; then
	# the games named in it (one a line, from ZX-Next-Games), or the first game: the emulation alone, the CPU at the
	# game's own speed and forced to 14 MHz (50 frames/s is real time; the picture and sound need a little more)
	list=$(grep -v '^[[:space:]]*$' "$D/bench" 2>/dev/null)
	[ -z "$list" ] && list=$(cd "$GAMES" && ls *.nex *.NEX 2>/dev/null | head -1)
	echo "$list" | while read -r g; do
		[ -n "$g" ] || continue
		f="$GAMES/$g"
		{
			echo "--- speed test: $f"
			echo "[as the game sets it]"; NEXRUN_ROM="$D/48.rom" ./nexrun bench "$f" 500 quick
			echo "[14 MHz]"; NEXRUN_SPEED=2 NEXRUN_ROM="$D/48.rom" ./nexrun bench "$f" 500 quick
		} >> "$LOG" 2>&1
	done
fi
while :; do
	cd "$D"                                  # (again: if the stick dropped out and came back, the old one is gone)
	chmod +x nexplay 2>/dev/null
	./nexplay --log "$LOG" "$GAMES" >> "$LOG" 2>&1
	rc=$?
	echo "--- nexplay ended ($rc)" >> "$LOG"
	[ $rc = 42 ] || break                    # (42: asked to restart, from the PC: perhaps a new build)
done
sync
