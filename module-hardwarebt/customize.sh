#!/system/bin/sh

ui_print "Hardware BT"
ui_print "Setting up files..."

set_perm_recursive "$MODPATH" 0 0 0755 0644
for f in \
    "$MODPATH/bin/arm64-v8a/client.sh" \
    "$MODPATH/service.sh" \
    "$MODPATH/watchdog.sh" \
    "$MODPATH/svc.sh"
do
    [ -f "$f" ] && set_perm "$f" 0 0 0755
done

# Keep an existing key/driver/menu_open on update, same reasoning as
# inx_mods' customize.sh: the zip ships config.json blank, and installing
# over a live config wipes the saved key and driver on every update unless
# the live file is carried forward first.
LIVECFG=/data/adb/modules/hardwarebt_mods/webroot/config.json
NEWCFG="$MODPATH/webroot/config.json"
if [ -s "$LIVECFG" ] && [ -f "$NEWCFG" ] &&
   [ "$(head -c 1 "$LIVECFG")" = "{" ] &&
   [ "$(tr -d ' \t\r\n' < "$LIVECFG" | tail -c 1)" = "}" ] &&
   grep -q '"key"' "$LIVECFG"; then
    cp "$LIVECFG" "$NEWCFG" && chmod 644 "$NEWCFG"
    ui_print "- Kept your key, driver and HUD style"
fi

ui_print "Done"

LIVE=/data/adb/modules/hardwarebt_mods
if [ -d "$LIVE" ] && [ -f "$LIVE/svc.sh" ]; then
    chmod 0755 "$LIVE/svc.sh" "$LIVE/watchdog.sh" 2>/dev/null
    /system/bin/sh "$LIVE/svc.sh" stop  >/dev/null 2>&1
    /system/bin/sh "$LIVE/svc.sh" start >/dev/null 2>&1
    ui_print "Service restarted - no reboot needed"
else
    ui_print "Reboot to start"
fi
