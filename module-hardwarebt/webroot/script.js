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

    // ---------------- Remote control ----------------
    // The client polls control.json and applies what changed; it also
    // writes status.json back, which is what this page reads to show
    // live state. Written root-owned 0644 on purpose: the client
    // refuses a control file that is group- or world-writable, or a
    // symlink, so a loose mode here means the file is ignored rather
    // than trusted (see remote_control.hpp).
    const CONTROL = `${MOD}/webroot/control.json`;

    function rcInputs() { return Array.from(document.querySelectorAll('[data-rc]')); }

    function setPath(obj, path, value) {
        const [group, key] = path.split('.');
        if (!obj[group]) obj[group] = {};
        obj[group][key] = value;
    }

    function readPath(obj, path) {
        const [group, key] = path.split('.');
        return (obj && obj[group]) ? obj[group][key] : undefined;
    }

    function syncRangeLabels() {
        rcInputs().forEach(el => {
            if (el.type !== 'range') return;
            const out = document.querySelector(`[data-out="${el.dataset.rc}"]`);
            if (out) out.textContent = Math.round(Number(el.value));
        });
    }

    function buildControl() {
        const out = {};
        rcInputs().forEach(el => {
            const path = el.dataset.rc;
            if (el.type === 'checkbox')   setPath(out, path, el.checked);
            else if (el.type === 'range') setPath(out, path, Number(el.value));
            else if (el.tagName === 'SELECT') setPath(out, path, parseInt(el.value, 10));
        });
        return out;
    }

    async function applyRemote() {
        const payload = JSON.stringify(buildControl(), null, 2);
        const script =
            `F=${shQuote(CONTROL)}; printf '%s' ${shQuote(payload)} > "$F" && ` +
            `chown 0:0 "$F" 2>/dev/null; chmod 0644 "$F"`;
        await run(script);
    }

    // Pull what the client reports and reflect it in the controls, so
    // the page shows reality (including anything changed from the
    // on-device menu) rather than whatever was last typed here.
    async function refreshRemote() {
        let st = null;
        try {
            const res = await fetch(`status.json?t=${Date.now()}`, { cache: 'no-store' });
            if (res.ok) st = await res.json();
        } catch (e) { st = null; }

        const card  = document.getElementById('remote-card');
        const pill  = document.getElementById('remote-state');
        const note  = document.getElementById('remote-note');

        if (!st) {
            pill.textContent = 'no client';
            pill.className = 'pill pill-unknown';
            note.textContent = 'No status from the client yet. Start it, and pick Remote at startup or save Remote above.';
            card.classList.add('locked');
            return;
        }

        const remote = st.mode === 'remote';
        pill.textContent = remote ? 'remote' : 'normal';
        pill.className = `pill ${remote ? 'pill-running' : 'pill-stopped'}`;
        card.classList.toggle('locked', !remote);
        note.textContent = remote
            ? 'Client is in Remote mode; Apply takes effect within about a second.'
            : 'Client is in Normal mode, so it ignores this page. Save Remote above and restart it.';

        rcInputs().forEach(el => {
            const v = readPath(st, el.dataset.rc);
            if (v === undefined) return;
            if (el.type === 'checkbox')   el.checked = !!v;
            else if (el.type === 'range') el.value = Number(v);
            else if (el.tagName === 'SELECT') el.value = String(v);
        });
        syncRangeLabels();

        // Grey out groups the licence does not allow, so a toggle that
        // cannot take effect is visibly unavailable instead of appearing
        // to fail. The client enforces this regardless of the UI.
        if (st.allowed) {
            rcInputs().forEach(el => {
                const group = el.dataset.rc.split('.')[0];
                const key = (group === 'misc') ? 'exploit' : group;
                if (st.allowed[key] === false) el.disabled = true;
            });
        }
    }

    document.getElementById('apply-rc-btn').addEventListener('click', async () => {
        await applyRemote();
        setTimeout(refreshRemote, 1200);
    });
    document.getElementById('refresh-rc-btn').addEventListener('click', refreshRemote);
    rcInputs().forEach(el => el.addEventListener('input', syncRangeLabels));

    document.getElementById('save-mode-btn').addEventListener('click', async () => {
        const mode = document.getElementById('mode-select').value;
        await setConfigField('control_mode', mode);
        await run(`/system/bin/sh ${MOD}/svc.sh restart`);
        refreshStatus();
        setTimeout(refreshRemote, 2500);
    });

    refreshStatus();
    refreshRemote();
    setInterval(refreshStatus, 10000);
    setInterval(refreshRemote, 5000);
});
