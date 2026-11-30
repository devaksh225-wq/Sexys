#!/system/bin/sh
# Module removal. The watchdog has to go first: it restarts client.sh
# every 5s, so stopping only client.sh leaves the watchdog running until
# reboot, re-launching a binary that is about to be gone.

MOD=/data/adb/modules/hardwarebt_mods

pkill -f '[w]atchdog\.sh' 2>/dev/null

PID=$(cat "$MOD/config/client.pid" 2>/dev/null)
[ -n "$PID" ] && kill -15 "$PID" 2>/dev/null
sleep 1
pkill -9 -f '[c]lient\.sh' 2>/dev/null

echo "Hardware BT stopped"
exit 0
