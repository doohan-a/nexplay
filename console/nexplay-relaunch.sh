#!/bin/sh
# nexplay started again by hand from the USB serial link, once, when the one running is from before nexplay-start.sh
# restarted it on request: its start script paused (so it doesn't hand the console back to PCUAE), the old nexplay
# stopped, the new one run as nexplay-start.sh runs it (again on exit 42), and at the end the old start script let go
# on, so it ends as ever. Run detached: setsid sh nexplay-relaunch.sh &
D=/tmp/pcu/Modes/ZEsarUX_Mode/nexplay
LOG=/tmp/pcu/nexplay-log.txt
GAMES=/tmp/pcu/ZX-Next-Games
NP=$(pidof nexplay | awk '{print $1}')
[ -n "$NP" ] || { echo "no nexplay running" >> $LOG; exit 1; }
OLD=$(awk '/^PPid/{print $2}' /proc/$NP/status)
echo "--- relaunch: nexplay $NP, its start script $OLD" >> $LOG
kill -STOP $OLD
kill $NP
i=0; while kill -0 $NP 2>/dev/null && [ $i -lt 30 ]; do sleep 0.2; i=$((i + 1)); done
kill -9 $NP 2>/dev/null
cd $D || exit 1
while :; do
	chmod +x nexplay 2>/dev/null
	./nexplay --log "$LOG" "$GAMES" >> "$LOG" 2>&1 < /dev/null
	rc=$?
	echo "--- nexplay ended ($rc)" >> "$LOG"
	[ $rc = 42 ] || break
done
kill -CONT $OLD
