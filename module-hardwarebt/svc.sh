#!/system/bin/sh
# Service control for Hardware BT: svc.sh start|stop|restart|status
#
# Unlike inx_mods, there is no separate supervisor/overlay split here --
# client.sh does its own auth, offset bridge and overlay in one process,
# so this script starts and watches that one binary directly.
#
# client.sh is launched with stdin=/dev/null (same as every daemon-started
# process on this platform). Its three interactive prompts all already
# degrade gracefully on EOF instead of blocking:
#   - version select:      removed entirely, MAX INDIA only, no prompt left
#   - driver select:       reads config.json's "driver" field first
#                           (daemon_config.hpp); only prompts when that is
#                           empty/unset, which never happens once config.json
#                           has a driver saved
#   - HUD style select:    same -- reads config.json's "menu_open" first
# The one thing stdin=/dev/null cannot answer by itself is the licence key
# prompt, so this script bridges config.json's "key" into the plain key
# store client.sh already checks before ever prompting
# (/data/local/tmp/.inx_key -- see kd_simple_load_key() in Login.h). That
# happens on every start, so a key changed in the WebUI takes effect on the
# next restart without any code on the binary's side needing to change.

PATH=/system/bin:/system/xbin:/vendor/bin:/sbin:/su/bin:$PATH
export PATH

MOD=${HWBT_MOD_DIR:-/data/adb/modules/hardwarebt_mods}
BIN="$MOD/bin/arm64-v8a/client.sh"
CFG="$MOD/webroot/config.json"
PIDFILE="$MOD/config/client.pid"
BOOTLOG="$MOD/webroot/boot.log"
DAEMONLOG="$MOD/webroot/daemon.log"
KEYFILE="/data/local/tmp/.inx_key"

mkdir -p "$MOD/config" "$MOD/webroot" 2>/dev/null

blog() {
    [ -f "$BOOTLOG" ] && [ "$(wc -c < "$BOOTLOG" 2>/dev/null || echo 0)" -gt 50000 ] && : > "$BOOTLOG"
    echo "[$(date '+%H:%M:%S')] svc:$1" >> "$BOOTLOG" 2>/dev/null
    chmod 644 "$BOOTLOG" 2>/dev/null
}

# Bare value for one JSON key, no quotes -- sh + sed only, no jq required
# on the device. Same style as inx_mods' own service.sh jkey().
jkey() {
    tr -d '\t' < "$CFG" 2>/dev/null \
      | sed -n 's/^[[:space:]]*"'"$1"'"[[:space:]]*:[[:space:]]*"\(.*\)"[[:space:]]*,*[[:space:]]*$/\1/p' \
      | head -n 1
}

# Bridge config.json's key into the plain store before every start, so a
# key saved from the WebUI reaches client.sh without touching its stdin.
# Never overwrites the store with an empty value -- a blank config.json
# field must not erase a key that logged in successfully before.
bridge_key() {
    [ -r "$CFG" ] || return 0
    KEY=$(jkey key)
    if [ -n "$KEY" ]; then
        printf '%s' "$KEY" > "$KEYFILE" 2>/dev/null
        chmod 0600 "$KEYFILE" 2>/dev/null
    fi
}

client_pid() {
    p=$(cat "$PIDFILE" 2>/dev/null)
    if [ -n "$p" ] && [ -r "/proc/$p/cmdline" ] &&
       tr '\0' '\n' < "/proc/$p/cmdline" 2>/dev/null | grep -q 'client[.]sh'; then
        echo "$p"; return 0
    fi
    p=$(pgrep -f '[c]lient\.sh' 2>/dev/null | head -n 1)
    [ -n "$p" ] && { echo "$p"; return 0; }
    return 1
}

watchdog_running() { pgrep -f '[w]atchdog\.sh' >/dev/null 2>&1; }

ensure_watchdog() {
    watchdog_running && { blog "watchdog already running"; return 0; }
    ( setsid /system/bin/sh "$MOD/watchdog.sh" </dev/null >/dev/null 2>&1 & ) </dev/null >/dev/null 2>&1
    blog "watchdog started"
}

do_start() {
    if [ ! -f "$BIN" ]; then
        blog "binary missing: $BIN"
        echo "error: binary missing"
        return 1
    fi
    if client_pid >/dev/null; then
        blog "client already running (pid $(client_pid))"
        ensure_watchdog
        echo "started"
        return 0
    fi

    chmod 0755 "$BIN" 2>/dev/null
    chown 0:0 "$BIN" 2>/dev/null
    bridge_key

    : > "$DAEMONLOG" 2>/dev/null
    if command -v setsid >/dev/null 2>&1; then
        ( cd "$MOD/bin/arm64-v8a" && setsid "$BIN" </dev/null >>"$DAEMONLOG" 2>&1 &
          echo $! > "$PIDFILE" ) </dev/null >/dev/null 2>&1
    else
        ( cd "$MOD/bin/arm64-v8a" && nohup "$BIN" </dev/null >>"$DAEMONLOG" 2>&1 &
          echo $! > "$PIDFILE" ) </dev/null >/dev/null 2>&1
    fi
    chmod 644 "$DAEMONLOG" 2>/dev/null

    i=0
    while [ "$i" -lt 10 ]; do
        p=$(client_pid) && { blog "confirmed client pid $p"; ensure_watchdog; echo "started"; return 0; }
        i=$((i + 1))
        sleep 1
    done
    blog "client did NOT come up after 10s; tail of daemon.log: $(tail -c 500 "$DAEMONLOG" 2>/dev/null | tr '\n' ' ')"
    echo "error: client did not start"
    return 1
}

do_stop() {
    pkill -f 'watchdog[.]sh' 2>/dev/null
    p=$(cat "$PIDFILE" 2>/dev/null)
    [ -n "$p" ] && kill -15 "$p" 2>/dev/null
    sleep 1
    pkill -9 -f '[c]lient\.sh' 2>/dev/null
    rm -f "$PIDFILE"
    blog "stopped"
    echo stopped
}

case "$1" in
    start)   do_start ;;
    stop)    do_stop ;;
    restart) do_stop; do_start ;;
    status)  if client_pid >/dev/null; then echo running; else echo stopped; fi ;;
    *)       echo "usage: svc.sh start|stop|restart|status" >&2; exit 2 ;;
esac
exit 0
