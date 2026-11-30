#!/system/bin/sh
# Hardware BT watchdog. Started at boot by service.sh and by the WebUI's
# Start button, both through svc.sh. Keeps client.sh running; client.sh
# writes no heartbeat of its own, so liveness here is a plain process
# check (pidfile, falling back to a cmdline search), same pattern as
# inx_mods' watchdog -- just without the staleness/heartbeat half of it,
# which needs cooperation this binary does not provide.

MOD=/data/adb/modules/hardwarebt_mods
BIN="$MOD/bin/arm64-v8a/client.sh"
PIDFILE="$MOD/config/client.pid"
LOG="$MOD/webroot/watchdog.log"
PIDF="$MOD/config/watchdog.pid"
KEYFILE="/data/local/tmp/.inx_key"
CFG="$MOD/webroot/config.json"
DAEMONLOG="$MOD/webroot/daemon.log"

mkdir -p "$MOD/config"
echo $$ > "$PIDF"
chmod 644 "$PIDF" 2>/dev/null

log() {
    [ -f "$LOG" ] && [ "$(wc -c < "$LOG" 2>/dev/null || echo 0)" -gt 50000 ] && : > "$LOG"
    echo "[$(date '+%H:%M:%S')] $1" >> "$LOG"
    chmod 644 "$LOG" 2>/dev/null
}

jkey() {
    tr -d '\t' < "$CFG" 2>/dev/null \
      | sed -n 's/^[[:space:]]*"'"$1"'"[[:space:]]*:[[:space:]]*"\(.*\)"[[:space:]]*,*[[:space:]]*$/\1/p' \
      | head -n 1
}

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

start_client() {
    [ -f "$BIN" ] || { log "binary missing: $BIN"; return 1; }
    chmod 0755 "$BIN" 2>/dev/null
    chown 0:0 "$BIN" 2>/dev/null
    bridge_key
    if command -v setsid >/dev/null 2>&1; then
        ( cd "$MOD/bin/arm64-v8a" && setsid "$BIN" </dev/null >>"$DAEMONLOG" 2>&1 &
          echo $! > "$PIDFILE" ) </dev/null >/dev/null 2>&1
    else
        ( cd "$MOD/bin/arm64-v8a" && nohup "$BIN" </dev/null >>"$DAEMONLOG" 2>&1 &
          echo $! > "$PIDFILE" ) </dev/null >/dev/null 2>&1
    fi
}

log "watchdog started (pid $$)"

while true; do
    if ! client_pid >/dev/null; then
        start_client && log "client was not running, started it"
    fi
    sleep 5
done
