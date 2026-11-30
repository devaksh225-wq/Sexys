document.addEventListener('DOMContentLoaded', () => {
    const MOD = '/data/adb/modules/hardwarebt_mods';
    const CFG = `${MOD}/webroot/config.json`;
    const EXEC_TIMEOUT_MS = 20000;

    function shQuote(s) {
        return "'" + String(s).replace(/'/g, "'\\''") + "'";
    }

    // Same ksu.exec bridge pattern as module-inxmods' webroot/script.js:
    // callback-based, with a timeout so a bridge that never calls back
    // rejects instead of hanging the page forever.
    function ksuExec(command) {
        return new Promise((resolve, reject) => {
            if (typeof ksu !== 'object' || typeof ksu.exec !== 'function') {
                reject('KernelSU exec not available');
                return;
            }
            let timer = null;
            const cb = `cb_${Date.now()}_${Math.floor(Math.random() * 1000)}`;
            const finish = (fn, value) => {
                if (timer !== null) { clearTimeout(timer); timer = null; }
                delete window[cb];
                fn(value);
            };
            window[cb] = (code, out, err) => finish(resolve, { code: Number(code), out: out || '', err: err || '' });
            timer = setTimeout(() => {
                if (window[cb]) finish(reject, `timed out after ${EXEC_TIMEOUT_MS / 1000}s`);
            }, EXEC_TIMEOUT_MS);
            try {
                ksu.exec(command, '{}', cb);
            } catch (e) {
                finish(reject, e);
            }
        });
    }

    async function run(command) {
        const r = await ksuExec(command);
        return r;
    }

    // Sets one string field in config.json with sed -- no jq on device.
    // Adds the key if it is missing, replaces it in place if present.
    async function setConfigField(field, value) {
        const v = shQuote(String(value));
        const script =
            `CFG=${shQuote(CFG)}; V=${v}; ` +
            `if grep -q '"${field}"' "$CFG" 2>/dev/null; then ` +
            `  sed -i "s#\\"${field}\\"[[:space:]]*:[[:space:]]*\\"[^\\"]*\\"#\\"${field}\\": \\"$V\\"#" "$CFG"; ` +
            `else ` +
            `  sed -i "s#^}#    , \\"${field}\\": \\"$V\\"\\n}#" "$CFG"; ` +
            `fi; chmod 644 "$CFG"`;
        return run(script);
    }

    function showStatusPill(text, cls) {
        const el = document.getElementById('status-pill');
        el.textContent = text;
        el.className = `pill pill-${cls}`;
    }

    async function refreshStatus() {
        try {
            const r = await run(`/system/bin/sh ${MOD}/svc.sh status`);
            const out = (r.out || '').trim();
            if (out === 'running') showStatusPill('Running', 'running');
            else showStatusPill('Stopped', 'stopped');
        } catch (e) {
            showStatusPill('Unknown', 'unknown');
        }
    }

    document.getElementById('save-key-btn').addEventListener('click', async () => {
        const key = document.getElementById('key-input').value.trim().toUpperCase();
        if (!key) return;
        await setConfigField('key', key);
        await run(`/system/bin/sh ${MOD}/svc.sh restart`);
        refreshStatus();
    });

    document.getElementById('save-driver-btn').addEventListener('click', async () => {
        const driver = document.getElementById('driver-select').value;
        await setConfigField('driver', driver);
        await run(`/system/bin/sh ${MOD}/svc.sh restart`);
        refreshStatus();
    });

    document.getElementById('save-menu-btn').addEventListener('click', async () => {
        const menu = document.getElementById('menu-select').value;
        await setConfigField('menu_open', menu);
        await run(`/system/bin/sh ${MOD}/svc.sh restart`);
        refreshStatus();
    });

    document.getElementById('start-btn').addEventListener('click', async () => {
        await run(`/system/bin/sh ${MOD}/svc.sh start`);
        refreshStatus();
    });
    document.getElementById('stop-btn').addEventListener('click', async () => {
        await run(`/system/bin/sh ${MOD}/svc.sh stop`);
        refreshStatus();
    });
    document.getElementById('restart-btn').addEventListener('click', async () => {
        await run(`/system/bin/sh ${MOD}/svc.sh restart`);
        refreshStatus();
    });

    document.querySelectorAll('.log-tab').forEach(btn => {
        btn.addEventListener('click', async () => {
            const name = btn.dataset.log;
            try {
                const res = await fetch(`${name}?t=${Date.now()}`, { cache: 'no-store' });
                document.getElementById('log-view').textContent = res.ok ? await res.text() : '(empty)';
            } catch (e) {
                document.getElementById('log-view').textContent = '(could not read log)';
            }
        });
    });

    refreshStatus();
    setInterval(refreshStatus, 10000);
});
