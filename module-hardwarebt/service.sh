#!/system/bin/sh
# Boot entry (late_start service). Starts right away -- client.sh launches
# the game itself (monkey -p ...), so there is nothing to wait for. A
# second attempt runs in the background once boot has fully completed, in
# case anything at late_start stopped the first one surviving. svc.sh is
# idempotent, so a second call with client.sh already up changes nothing.

PATH=/system/bin:/system/xbin:/vendor/bin:/sbin:/su/bin:$PATH
export PATH

MOD=/data/adb/modules/hardwarebt_mods
SVC="$MOD/svc.sh"
BOOTLOG="$MOD/webroot/boot.log"

mkdir -p "$MOD/config" "$MOD/webroot" 2>/dev/null

blog() {
    echo "[$(date '+%H:%M:%S')] boot:$1" >> "$BOOTLOG" 2>/dev/null
    chmod 644 "$BOOTLOG" 2>/dev/null
}

: > "$BOOTLOG" 2>/dev/null
blog "service.sh ran (boot_completed=$(getprop sys.boot_completed), uid=$(id -u 2>/dev/null))"

chmod 0755 "$SVC" "$MOD/watchdog.sh" "$MOD/bin/arm64-v8a/client.sh" 2>/dev/null

OUT=$(/system/bin/sh "$SVC" start 2>&1)
blog "first start: $OUT"

(
    i=0
    while [ "$i" -lt 60 ]; do
        [ "$(getprop sys.boot_completed)" = "1" ] && break
        i=$((i + 1))
        sleep 2
    done
    OUT2=$(/system/bin/sh "$SVC" start 2>&1)
    blog "post-boot check: $OUT2"
) </dev/null >/dev/null 2>&1 &

echo "Hardware BT service started"
exit 0
