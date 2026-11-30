#!/system/bin/sh
# Runs before service.sh. Nothing is started here on purpose -- this stage
# runs before the system is up and a daemon started now can hold up boot.
# It only fixes permissions and records that this stage was reached.

PATH=/system/bin:/system/xbin:/vendor/bin:/sbin:/su/bin:$PATH
export PATH

MOD=/data/adb/modules/hardwarebt_mods
mkdir -p "$MOD/config" "$MOD/webroot" 2>/dev/null

chmod 0755 \
    "$MOD/svc.sh" \
    "$MOD/service.sh" \
    "$MOD/watchdog.sh" \
    "$MOD/bin/arm64-v8a/client.sh" 2>/dev/null

BOOTLOG="$MOD/webroot/boot.log"
echo "[$(date '+%H:%M:%S')] post-fs-data: permissions set" >> "$BOOTLOG" 2>/dev/null
chmod 644 "$BOOTLOG" 2>/dev/null
exit 0
