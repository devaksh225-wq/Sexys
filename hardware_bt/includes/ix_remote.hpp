#pragma once
// ── Remote control ──────────────────────────────────────────
// A small HTTP server inside the binary. After login it serves a page that
// drives the same controls the on-device menu has, so the session can be
// run from a phone browser instead of from the overlay.
//
// Ported from InvisibleX's jni/src/ix_remote.h, which is the reference for
// this feature. The request handling, both gates, the session model, the
// rate limit and the pending-write queue are that file's design. Three
// things are different here, and each for a reason:
//
//   1. Controls are reached through a getter and a setter, not a void* to
//      the variable. INX's menu state is plain globals, so a pointer works
//      there. This binary keeps aim and misc state behind
//      controller().settings() / configure(), which hands out a COPY -- a
//      void* into that copy would write to a dead temporary and the change
//      would never reach the engine. Each control also carries its own
//      licence gate, so a locked feature cannot be driven from the page
//      even though it is listed.
//   2. No /snd/*.wav route: this binary ships no sound data.
//   3. The bind address is a choice, not a constant. See below.
//
// What it exposes, and nothing else:
//   GET  /             the page (remote_page.hpp)
//   GET  /api/session  whether to show the login screen or the controls
//   GET  /api/state    every control with its current value, plus info rows
//   POST /api/login    key=<licence key>   -> sets the session cookie
//   POST /api/logout                        -> drops it
//   POST /api/set      id=<control>&v=<value>
//
// Safety — TWO independent gates, both required
//   Gate 1, the link token: every request must carry ?t=<token>, generated
//     fresh at startup from the kernel CSPRNG (32 bytes). Possession of the
//     link is what gets you as far as the login screen.
//   Gate 2, the licence key: /api/state and /api/set additionally require a
//     session, and a session only exists after POST /api/login presents the
//     SAME licence key this client already verified with the server. So
//     reaching the port, or even stealing the link, is not enough to drive
//     anything.
//
//   * both secrets are compared in constant time, and neither an empty
//     token nor an empty key can ever match
//   * login is rate limited, so the key cannot be brute forced
//   * the Host header is checked, which stops a DNS-rebinding page from
//     talking to this server from its own origin
//   * state-changing requests must be POST, and the session cookie is
//     SameSite=Strict + HttpOnly, so another page cannot drive the
//     controls with an <img> tag and cannot read the cookie
//   * the control list is built from the menu's own variables, so the page
//     can never set something the menu does not already have; every value
//     is range-clamped, rejected if not finite, and re-checked against its
//     licence gate at apply time
//
// Bind address — the one place this is NOT a faithful port
//   INX binds 127.0.0.1 only: on-device browser and nothing else. That is
//   the default here too, and it is the safe answer.
//
//   Scope::Lan binds 0.0.0.0 so another phone on the same Wi-Fi can open
//   the link, which is what makes the "two people, same Wi-Fi" use case
//   work at all -- it cannot work on loopback, because loopback is not
//   reachable from another device by definition. It is opt-in and off
//   unless asked for, because it is a real exposure: every device on that
//   network can then reach the port, and on an untrusted network (public
//   Wi-Fi, a tethered hotspot someone else is on) that includes whoever
//   else is on it. Both gates still apply, so reaching the port still
//   proves nothing -- an attacker needs the 32-byte link token AND the
//   licence key, and gets five tries a minute at the second one. That is
//   the honest trade: the exposure is the port being visible, not the
//   controls being open.
//
// Threading
//   The server runs on its own thread and never writes a control directly.
//   It queues the change, and ix_remote_apply() -- called once per frame
//   from the render thread -- applies it. That keeps every write on the
//   thread that owns these variables.

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/random.h>
#include <unistd.h>
#include <fcntl.h>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "remote_page.hpp"

#define IX_REMOTE_PORT 8787

// ── control table ───────────────────────────────────────────
// Filled by ix_remote_add() from the menu's own variables.
enum IxCtlType { IXC_BOOL, IXC_INT, IXC_FLOAT, IXC_ENUM };

// get/set instead of a void* to the variable: this binary keeps aim and
// misc state behind controller().settings() / configure(), which returns a
// COPY, so a pointer into it would write to a dead temporary. Plain
// function pointers, not std::function -- capture-less lambdas convert to
// these, and there is no allocation on the request path.
//
// gate is the control's licence check (ix_feat_aim / ix_feat_esp /
// ix_feat_exploit, or null for always-allowed). It is consulted when the
// state is reported AND again when a change is applied, so a feature the
// licence locks cannot be driven from the page.
struct IxCtl {
    const char* id;
    const char* page;
    const char* label;
    const char* note;      // optional second line, may be null
    IxCtlType   type;
    float (*get)();
    void  (*set)(float);
    bool  (*gate)();       // null == no licence gate
    float       lo, hi, step;
    const char* unit;      // optional suffix, may be null
    const char* options;   // IXC_ENUM only: JSON array, may be null
};

struct IxInfoRow { std::string label, value; };

// NOTE: every POSIX socket call below is written as ::name. main.cpp has
// `using namespace std;` in scope, so an unqualified bind() resolves to
// std::bind and the build fails; the same trap applies to the others.

namespace ix_remote {

inline std::vector<IxCtl>      g_ctls;
inline std::vector<IxInfoRow>  g_info;
inline std::mutex              g_infoMtx;

// Pending writes from the server thread, applied on the render thread.
struct Pending { int index; float value; };
inline std::vector<Pending> g_pending;
inline std::mutex           g_pendMtx;

inline std::atomic<bool> g_running{false};
inline std::atomic<bool> g_enabled{false};
inline std::string       g_token;
inline int               g_listenFd = -1;

// ── session / login state ───────────────────────────────────
// A session is created only by POST /api/login presenting the licence key
// the module already verified against the server. The daemon hands us that
// key with ix_remote_set_key() every poll, so it tracks config.json.
struct Session { std::string id; time_t expires; };
inline std::vector<Session> g_sessions;
inline std::mutex           g_sessMtx;

inline std::string g_expectKey;          // verified licence key, or empty
inline std::mutex  g_keyMtx;

inline int    g_loginFails = 0;          // brute-force brake, under g_sessMtx
inline time_t g_lockUntil  = 0;

inline std::atomic<int> g_liveConns{0};  // connection cap, see serve()

static const int IX_SESSION_TTL   = 12 * 60 * 60;  // 12 h
static const int IX_MAX_SESSIONS  = 8;             // phone + a spare tab or two
static const int IX_MAX_FAILS     = 5;
static const int IX_LOCK_SECS     = 60;
static const int IX_MAX_CONNS     = 12;
static const size_t IX_MAX_REQ    = 8192;          // headers + body ceiling

// ── randomness ──────────────────────────────────────────────
// The old token was an LCG seeded with time(nullptr) ^ getpid(). Both halves
// are readable by any app on the device (the pid straight out of /proc, the
// start time to within a second or two), and the LCG is fully determined by
// that seed - so the "secret" token was computable by anything running
// locally, which is precisely the threat it was there to stop. Everything
// secret now comes from the kernel CSPRNG instead.
inline bool rand_bytes(unsigned char* out, size_t n) {
    size_t got = 0;
    while (got < n) {                      // getrandom(2): API 28+, our floor
        const ssize_t r = ::getrandom(out + got, n - got, 0);
        if (r <= 0) break;
        got += (size_t)r;
    }
    if (got == n) return true;

    const int fd = ::open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    got = 0;
    while (got < n) {
        const ssize_t r = ::read(fd, out + got, n - got);
        if (r <= 0) break;
        got += (size_t)r;
    }
    ::close(fd);
    return got == n;
}

inline std::string hex_of(const unsigned char* p, size_t n) {
    static const char* hex = "0123456789abcdef";
    std::string o;
    o.reserve(n * 2);
    for (size_t i = 0; i < n; ++i) { o += hex[p[i] >> 4]; o += hex[p[i] & 0xF]; }
    return o;
}

// Returns "" if the kernel would not give us randomness. Every caller treats
// that as fatal rather than falling back to something guessable.
inline std::string make_secret(size_t bytes = 32) {
    unsigned char b[64];
    if (bytes > sizeof(b)) bytes = sizeof(b);
    if (!rand_bytes(b, bytes)) return std::string();
    const std::string out = hex_of(b, bytes);
    memset(b, 0, sizeof(b));
    return out;
}

inline std::string make_token() { return make_secret(32); }

// Length is not secret; the contents are. An empty string never matches, so
// a server that failed to generate a token cannot be satisfied by simply
// omitting the parameter.
inline bool ct_eq(const std::string& a, const std::string& b) {
    if (a.empty() || b.empty() || a.size() != b.size()) return false;
    unsigned char diff = 0;
    for (size_t i = 0; i < a.size(); ++i)
        diff |= (unsigned char)(a[i] ^ b[i]);
    return diff == 0;
}

inline std::string json_escape(const std::string& s) {
    std::string o;
    o.reserve(s.size() + 8);
    for (char c : s) {
        switch (c) {
            case '"':  o += "\\\""; break;
            case '\\': o += "\\\\"; break;
            case '\n': o += "\\n";  break;
            case '\r': o += "\\r";  break;
            case '\t': o += "\\t";  break;
            default:
                if ((unsigned char)c < 0x20) { char b[8]; snprintf(b, sizeof(b), "\\u%04x", c); o += b; }
                else o += c;
        }
    }
    return o;
}

inline float read_ctl(const IxCtl& c) { return c.get ? c.get() : 0.0f; }

inline bool ctl_allowed(const IxCtl& c) { return !c.gate || c.gate(); }

inline std::string state_json() {
    // Built by appending, never through a fixed-size snprintf: a 512-byte
    // buffer silently truncates mid-string and what reaches the page is
    // then not JSON at all. Every string is escaped for the same reason -
    // one quote anywhere would end the document early.
    std::string j = "{\"controls\":[";
    for (size_t i = 0; i < g_ctls.size(); ++i) {
        const IxCtl& c = g_ctls[i];
        if (i) j += ',';
        char buf[256];
        const char* tname = (c.type == IXC_BOOL)  ? "bool"
                          : (c.type == IXC_ENUM)  ? "enum"
                          : (c.type == IXC_INT)   ? "int" : "float";
        j += "{\"id\":\"";    j += json_escape(c.id ? c.id : "");
        j += "\",\"page\":\"";  j += json_escape(c.page ? c.page : "");
        j += "\",\"label\":\""; j += json_escape(c.label ? c.label : "");
        j += "\",\"type\":\"";  j += tname;
        j += "\",";
        if (c.type == IXC_BOOL) {
            j += std::string("\"value\":") + (read_ctl(c) > 0.5f ? "true" : "false");
        } else {
            snprintf(buf, sizeof(buf), "\"value\":%.3f,\"min\":%.3f,\"max\":%.3f,\"step\":%.3f",
                     read_ctl(c), c.lo, c.hi, c.step);
            j += buf;
        }
        if (c.unit) { j += ",\"unit\":\""; j += json_escape(c.unit); j += "\""; }
        if (c.note) { j += ",\"note\":\""; j += json_escape(c.note); j += "\""; }
        // Each enum carries its own option list, so this file never has
        // to know what the choices are.
        if (c.type == IXC_ENUM && c.options) { j += ",\"options\":"; j += c.options; }
        // Reported so the page can show a locked feature as locked rather
        // than as a control that silently does nothing when tapped.
        if (!ctl_allowed(c)) j += ",\"locked\":true";
        j += '}';
    }
    j += "],\"info\":[";
    {
        std::lock_guard<std::mutex> lk(g_infoMtx);
        for (size_t i = 0; i < g_info.size(); ++i) {
            if (i) j += ',';
            j += "{\"label\":\"" + json_escape(g_info[i].label) +
                 "\",\"value\":\"" + json_escape(g_info[i].value) + "\"}";
        }
    }
    j += "]}";
    return j;
}

inline std::string query_param(const std::string& path, const char* key) {
    const size_t q = path.find('?');
    if (q == std::string::npos) return "";
    std::string k = std::string(key) + "=";
    size_t p = path.find(k, q);
    while (p != std::string::npos) {
        const char prev = path[p - 1];
        if (prev == '?' || prev == '&') break;
        p = path.find(k, p + 1);
    }
    if (p == std::string::npos) return "";
    p += k.size();
    size_t e = path.find('&', p);
    std::string raw = path.substr(p, e == std::string::npos ? std::string::npos : e - p);
    // percent-decode
    std::string out;
    for (size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == '%' && i + 2 < raw.size()) {
            out += (char)strtol(raw.substr(i + 1, 2).c_str(), nullptr, 16);
            i += 2;
        } else if (raw[i] == '+') out += ' ';
        else out += raw[i];
    }
    return out;
}

// ── sessions ────────────────────────────────────────────────
inline void prune_sessions_locked(time_t now) {
    for (size_t i = 0; i < g_sessions.size(); ) {
        if (g_sessions[i].expires <= now) g_sessions.erase(g_sessions.begin() + i);
        else ++i;
    }
}

inline bool session_valid(const std::string& sid) {
    if (sid.empty()) return false;
    const time_t now = time(nullptr);
    std::lock_guard<std::mutex> lk(g_sessMtx);
    prune_sessions_locked(now);
    for (const Session& s : g_sessions)
        if (ct_eq(s.id, sid)) return true;
    return false;
}

// "" on failure. Callers distinguish lock-out from a wrong key via the
// locked flag, so the page can say which it was without leaking anything
// about the key itself.
inline std::string session_create(const std::string& key, bool& lockedOut) {
    lockedOut = false;
    const time_t now = time(nullptr);

    std::string expect;
    { std::lock_guard<std::mutex> lk(g_keyMtx); expect = g_expectKey; }

    std::lock_guard<std::mutex> lk(g_sessMtx);
    if (now < g_lockUntil) { lockedOut = true; return std::string(); }

    // No verified key on file means nobody is logged into the module yet,
    // so there is nothing to log in against - fail closed.
    if (expect.empty() || !ct_eq(key, expect)) {
        if (++g_loginFails >= IX_MAX_FAILS) {
            g_loginFails = 0;
            g_lockUntil  = now + IX_LOCK_SECS;
        }
        return std::string();
    }

    g_loginFails = 0;
    const std::string sid = make_secret(32);
    if (sid.empty()) return std::string();      // no randomness, no session

    prune_sessions_locked(now);
    if (g_sessions.size() >= (size_t)IX_MAX_SESSIONS)
        g_sessions.erase(g_sessions.begin());   // oldest out
    g_sessions.push_back({sid, now + IX_SESSION_TTL});
    return sid;
}

inline void session_drop(const std::string& sid) {
    if (sid.empty()) return;
    std::lock_guard<std::mutex> lk(g_sessMtx);
    for (size_t i = 0; i < g_sessions.size(); ++i) {
        if (ct_eq(g_sessions[i].id, sid)) { g_sessions.erase(g_sessions.begin() + i); return; }
    }
}

// ── request parsing ─────────────────────────────────────────
// Case-insensitive single-header lookup over the raw request text.
inline std::string header_value(const std::string& req, const char* name) {
    const std::string lower = [&]{
        std::string l = req;
        for (char& c : l) c = (char)tolower((unsigned char)c);
        return l;
    }();
    std::string want = std::string("\r\n") + name + ":";
    for (char& c : want) c = (char)tolower((unsigned char)c);

    size_t p = lower.find(want);
    if (p == std::string::npos) return "";
    p += want.size();
    const size_t e = req.find("\r\n", p);
    std::string v = req.substr(p, e == std::string::npos ? std::string::npos : e - p);
    size_t b = v.find_first_not_of(" \t");
    if (b == std::string::npos) return "";
    size_t f = v.find_last_not_of(" \t");
    return v.substr(b, f - b + 1);
}

// Pulls one cookie out of the Cookie header.
inline std::string cookie_value(const std::string& req, const char* name) {
    const std::string ck = header_value(req, "cookie");
    if (ck.empty()) return "";
    const std::string key = std::string(name) + "=";
    size_t p = 0;
    while ((p = ck.find(key, p)) != std::string::npos) {
        const bool atStart = (p == 0);
        const bool afterSep = !atStart && (ck[p - 1] == ' ' || ck[p - 1] == ';');
        if (atStart || afterSep) {
            const size_t v = p + key.size();
            const size_t e = ck.find(';', v);
            return ck.substr(v, e == std::string::npos ? std::string::npos : e - v);
        }
        p += key.size();
    }
    return "";
}

// A page served from an attacker's domain that resolves to 127.0.0.1 would
// otherwise be same-origin with this server as far as the browser cares
// (DNS rebinding). Requiring a loopback Host closes that off.
// DNS-rebinding guard. A Host of a name rather than a literal address is
// what a rebinding page sends, so only literals are accepted.
//
// On loopback that is 127.0.0.1 / localhost, exactly as INX has it. With
// Scope::Lan the device's own address on the network is a legitimate Host
// too, so the rule becomes "the Host must be an IP literal with our port"
// -- a hostname still fails, which is what stops rebinding, while the
// phone typing the LAN address in works.
inline bool g_lanBind = false;   // set by ix_remote_start()

inline bool host_is_allowed(const std::string& req) {
    const std::string h = header_value(req, "host");
    if (h.empty()) return false;

    char want1[64], want2[64];
    snprintf(want1, sizeof(want1), "127.0.0.1:%d", IX_REMOTE_PORT);
    snprintf(want2, sizeof(want2), "localhost:%d", IX_REMOTE_PORT);
    if (h == want1 || h == want2) return true;
    if (!g_lanBind) return false;

    // "<ip>:<port>", port must be ours and the host part must parse as a
    // dotted-quad. inet_pton rejects anything that is not a literal.
    const size_t colon = h.rfind(':');
    if (colon == std::string::npos) return false;
    char portWant[16];
    snprintf(portWant, sizeof(portWant), "%d", IX_REMOTE_PORT);
    if (h.compare(colon + 1, std::string::npos, portWant) != 0) return false;
    const std::string ip = h.substr(0, colon);
    in_addr a{};
    return ::inet_pton(AF_INET, ip.c_str(), &a) == 1;
}

inline std::string form_field(const std::string& body, const char* key) {
    std::string k = std::string(key) + "=";
    size_t p = 0;
    bool first = true;
    while (p <= body.size()) {
        size_t at = body.find(k, p);
        if (at == std::string::npos) return "";
        if (at == 0 || body[at - 1] == '&') { first = false; p = at + k.size(); break; }
        p = at + 1;
    }
    if (first) return "";
    const size_t e = body.find('&', p);
    std::string raw = body.substr(p, e == std::string::npos ? std::string::npos : e - p);
    std::string out;
    for (size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == '%' && i + 2 < raw.size()) {
            out += (char)strtol(raw.substr(i + 1, 2).c_str(), nullptr, 16);
            i += 2;
        } else if (raw[i] == '+') out += ' ';
        else out += raw[i];
    }
    return out;
}

inline void send_all(int fd, const char* p, size_t n) {
    while (n) {
        const ssize_t w = ::send(fd, p, n, MSG_NOSIGNAL);
        if (w <= 0) return;
        p += w; n -= (size_t)w;
    }
}

// extraHdr, when given, must already end in CRLF (used for Set-Cookie).
//
// The three added headers are not decoration: nosniff stops a browser
// treating a JSON body as script, the CSP keeps the page from loading or
// contacting anything off this server even if markup were ever injected
// into it, and no-referrer stops the ?t=<token> in the URL being handed
// to any other site the page might ever link to.
inline void respond(int fd, const char* status, const char* ctype,
                    const char* body, size_t len,
                    const char* extraHdr = nullptr) {
    char head[640];
    const int hn = snprintf(head, sizeof(head),
        "HTTP/1.1 %s\r\n"
        "Content-Type: %s\r\n"
        "Content-Length: %zu\r\n"
        "Cache-Control: no-store\r\n"
        "X-Content-Type-Options: nosniff\r\n"
        "Referrer-Policy: no-referrer\r\n"
        "Content-Security-Policy: default-src 'none'; img-src 'self' data:; "
        "media-src 'self'; style-src 'unsafe-inline'; script-src 'unsafe-inline'; "
        "connect-src 'self'; form-action 'none'; base-uri 'none'\r\n"
        "Connection: close\r\n"
        "%s\r\n",
        status, ctype, len, extraHdr ? extraHdr : "");
    if (hn > 0) send_all(fd, head, (size_t)hn);
    if (len) send_all(fd, body, len);
}

inline void respond_json(int fd, const char* status, const std::string& j,
                         const char* extraHdr = nullptr) {
    respond(fd, status, "application/json", j.data(), j.size(), extraHdr);
}

// Reads the whole request: headers, then exactly Content-Length bytes of
// body, both under IX_MAX_REQ. The old single recv() of 2048 could return a
// partial request on any split packet, which with a POST body means losing
// the key the user just typed.
inline bool read_request(int fd, std::string& req, std::string& body) {
    char buf[2048];
    req.clear(); body.clear();

    size_t hdrEnd = std::string::npos;
    while (req.size() < IX_MAX_REQ) {
        const ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
        if (n <= 0) break;
        req.append(buf, (size_t)n);
        hdrEnd = req.find("\r\n\r\n");
        if (hdrEnd != std::string::npos) break;
    }
    if (hdrEnd == std::string::npos) return false;

    const size_t bodyAt = hdrEnd + 4;
    body = req.substr(bodyAt);
    req.resize(bodyAt);

    size_t want = 0;
    const std::string cl = header_value(req, "content-length");
    if (!cl.empty()) {
        const long v = strtol(cl.c_str(), nullptr, 10);
        if (v > 0) want = (size_t)v;
        if (want > IX_MAX_REQ) return false;
    }
    while (body.size() < want) {
        const ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
        if (n <= 0) break;
        body.append(buf, (size_t)n);
        if (body.size() > IX_MAX_REQ) return false;
    }
    if (body.size() > want) body.resize(want);
    return true;
}

inline void handle(int fd) {
    std::string req, body;
    if (!read_request(fd, req, body)) { ::close(fd); return; }

    // request line: METHOD PATH HTTP/1.1
    const size_t sp1 = req.find(' ');
    if (sp1 == std::string::npos) { ::close(fd); return; }
    const size_t sp2 = req.find(' ', sp1 + 1);
    if (sp2 == std::string::npos) { ::close(fd); return; }
    const std::string method = req.substr(0, sp1);
    const std::string path   = req.substr(sp1 + 1, sp2 - sp1 - 1);

    static const char* kDeny = "{\"ok\":false}";

    // DNS-rebinding guard, before anything else looks at the request.
    if (!host_is_allowed(req)) {
        respond_json(fd, "403 Forbidden", kDeny);
        ::close(fd);
        return;
    }

    // ── Gate 1: the link token ──────────────────────────────
    if (!ct_eq(query_param(path, "t"), g_token)) {
        respond_json(fd, "403 Forbidden", kDeny);
        ::close(fd);
        return;
    }

    const std::string bare = path.substr(0, path.find('?'));
    const std::string sid  = cookie_value(req, "ix_sess");
    const bool        authed = session_valid(sid);

    // ── login / logout ──────────────────────────────────────
    if (bare == "/api/login") {
        if (method != "POST") {
            respond_json(fd, "405 Method Not Allowed", kDeny);
            ::close(fd); return;
        }
        const std::string key = form_field(body, "key");
        bool locked = false;
        const std::string newSid = session_create(key, locked);
        if (newSid.empty()) {
            // Deliberately says nothing about the key itself beyond
            // right/wrong, and the same for a locked-out attempt.
            const std::string j = locked
                ? std::string("{\"ok\":false,\"locked\":true}")
                : std::string("{\"ok\":false}");
            respond_json(fd, locked ? "429 Too Many Requests" : "401 Unauthorized", j);
            ::close(fd); return;
        }
        // HttpOnly: script cannot read it, so an injected script cannot
        // exfiltrate the session. SameSite=Strict: another site cannot make
        // the browser send it. Max-Age matches the server-side expiry.
        char ck[256];
        snprintf(ck, sizeof(ck),
                 "Set-Cookie: ix_sess=%s; Path=/; Max-Age=%d; HttpOnly; SameSite=Strict\r\n",
                 newSid.c_str(), IX_SESSION_TTL);
        respond_json(fd, "200 OK", "{\"ok\":true}", ck);
        ::close(fd); return;
    }

    if (bare == "/api/logout") {
        if (method != "POST") {
            respond_json(fd, "405 Method Not Allowed", kDeny);
            ::close(fd); return;
        }
        session_drop(sid);
        respond_json(fd, "200 OK", "{\"ok\":true}",
                     "Set-Cookie: ix_sess=; Path=/; Max-Age=0; HttpOnly; SameSite=Strict\r\n");
        ::close(fd); return;
    }

    // The page itself is public behind the token - it IS the login screen.
    // It only ever renders controls after /api/state succeeds.
    if (bare == "/" || bare == "/index.html") {
        if (method != "GET") {
            respond_json(fd, "405 Method Not Allowed", kDeny);
            ::close(fd); return;
        }
        respond(fd, "200 OK", "text/html; charset=utf-8",
                IX_REMOTE_PAGE, strlen(IX_REMOTE_PAGE));
        ::close(fd); return;
    }

    // Tells the page whether to show the login screen or the controls,
    // without handing out anything either way.
    if (bare == "/api/session") {
        bool haveKey;
        { std::lock_guard<std::mutex> lk(g_keyMtx); haveKey = !g_expectKey.empty(); }
        std::string j = std::string("{\"ok\":true,\"authed\":") + (authed ? "true" : "false") +
                        ",\"module_logged_in\":" + (haveKey ? "true" : "false") + "}";
        respond_json(fd, "200 OK", j);
        ::close(fd); return;
    }

    // ── Gate 2: everything below needs the licence-key session ──
    if (!authed) {
        respond_json(fd, "401 Unauthorized", "{\"ok\":false,\"login\":true}");
        ::close(fd); return;
    }

    if (bare == "/api/state") {
        if (method != "GET") {
            respond_json(fd, "405 Method Not Allowed", kDeny);
            ::close(fd); return;
        }
        respond_json(fd, "200 OK", state_json());
    } else if (bare == "/api/set") {
        // POST only. As a GET this was a CSRF primitive: any page in the
        // device's browser could flip a control with an <img src=...> if it
        // ever learned the token. A cross-site POST cannot carry the
        // SameSite=Strict cookie, so it fails Gate 2 instead.
        if (method != "POST") {
            respond_json(fd, "405 Method Not Allowed", kDeny);
            ::close(fd); return;
        }
        const std::string id = form_field(body, "id");
        const std::string v  = form_field(body, "v");
        int found = -1;
        for (size_t i = 0; i < g_ctls.size(); ++i)
            if (id == g_ctls[i].id) { found = (int)i; break; }

        // strtof + isfinite, not atof. "nan"/"inf" parse happily, and a NaN
        // passes BOTH clamp comparisons in ix_remote_apply() (every compare
        // against NaN is false), so it used to land straight in a live
        // control - a NaN FOV or pull range corrupts the maths downstream,
        // and (int)(NaN + 0.5f) is undefined outright.
        char*  endp  = nullptr;
        const float parsed = v.empty() ? 0.0f : strtof(v.c_str(), &endp);
        const bool  okNum  = !v.empty() && endp && *endp == '\0' && std::isfinite(parsed);

        if (found < 0 || !okNum) {
            respond_json(fd, "400 Bad Request", kDeny);
        } else {
            {
                std::lock_guard<std::mutex> lk(g_pendMtx);
                g_pending.push_back({found, parsed});
            }
            respond_json(fd, "200 OK", "{\"ok\":true}");
        }
    } else {
        respond(fd, "404 Not Found", "text/plain", "", 0);
    }
    ::close(fd);
}

// [SMOOTHNESS/STABILITY] The loop used to call handle() inline, so exactly
// one request was in flight at a time and each socket carried a 3s receive
// timeout. A browser opens several connections per page and fires state
// polls alongside them, so the page felt laggy under normal use - and one
// connection that opened and then said nothing stalled EVERY other request
// behind it for the full 3 seconds. Each connection now gets its own
// short-lived thread, capped at IX_MAX_CONNS so a flood cannot spawn
// threads without bound; past the cap the newest connection is dropped
// immediately rather than queueing behind the others.
inline void serve() {
    while (g_running.load(std::memory_order_acquire)) {
        sockaddr_in cli{};
        socklen_t cl = sizeof(cli);
        const int fd = ::accept(g_listenFd, (sockaddr*)&cli, &cl);
        if (fd < 0) {
            if (!g_running.load(std::memory_order_acquire)) break;
            continue;
        }
        if (!g_running.load(std::memory_order_acquire)) { ::close(fd); break; }

        // Belt and braces against the bind: on loopback anything that is
        // not 127.0.0.1 has no business here at all. With Scope::Lan the
        // peer is expected to be another device, so the address is not a
        // gate -- the token and the licence key are.
        if (!g_lanBind && cli.sin_addr.s_addr != ::htonl(INADDR_LOOPBACK)) {
            ::close(fd); continue;
        }

        timeval tv{}; tv.tv_sec = 3;
        ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

        if (g_liveConns.load(std::memory_order_acquire) >= IX_MAX_CONNS) {
            ::close(fd);
            continue;
        }
        g_liveConns.fetch_add(1, std::memory_order_acq_rel);
        std::thread([fd]{
            handle(fd);                      // closes fd on every path
            g_liveConns.fetch_sub(1, std::memory_order_acq_rel);
        }).detach();
    }
}

} // namespace ix_remote

// Register one control. Called from remote_control.hpp, where the getters
// and setters that reach this binary's state live.
inline void ix_remote_add(const char* id, const char* page, const char* label,
                          IxCtlType type, float (*get)(), void (*set)(float),
                          bool (*gate)() = nullptr,
                          float lo = 0, float hi = 1, float step = 1,
                          const char* unit = nullptr, const char* note = nullptr,
                          const char* options = nullptr) {
    ix_remote::g_ctls.push_back({id, page, label, note, type, get, set, gate,
                                 lo, hi, step, unit, options});
}

inline void ix_remote_clear() { ix_remote::g_ctls.clear(); }

inline void ix_remote_set_info(const std::vector<IxInfoRow>& rows) {
    std::lock_guard<std::mutex> lk(ix_remote::g_infoMtx);
    ix_remote::g_info = rows;
}

// The licence key the module already verified with the server. The daemon
// calls this every poll from config.json's "key", so logging out of the
// module (which clears/invalidates it) also stops anyone logging in here.
// Passing "" means "nobody is logged into the module", and that fails every
// remote login closed.
inline void ix_remote_set_key(const std::string& key) {
    using namespace ix_remote;
    std::lock_guard<std::mutex> lk(g_keyMtx);
    if (g_expectKey == key) return;
    g_expectKey = key;
    // The key changed (new licence, or the module logged out), so every
    // session minted against the old one has to go.
    std::lock_guard<std::mutex> sk(g_sessMtx);
    g_sessions.clear();
    g_loginFails = 0;
    g_lockUntil  = 0;
}

// The device's own address on the Wi-Fi, for building a link another
// phone can open. Skips loopback and anything that is down, and takes the
// first ordinary IPv4 it finds. Returns "" when there is no such address
// (no Wi-Fi, or data only), and the caller then says so rather than
// printing a link that cannot resolve to anything.
inline std::string ix_remote_lan_ip() {
    ifaddrs* list = nullptr;
    if (::getifaddrs(&list) != 0 || !list) return std::string();
    std::string found;
    for (ifaddrs* it = list; it; it = it->ifa_next) {
        if (!it->ifa_addr || it->ifa_addr->sa_family != AF_INET) continue;
        if (!(it->ifa_flags & IFF_UP)) continue;
        if (it->ifa_flags & IFF_LOOPBACK) continue;
        const sockaddr_in* a = (const sockaddr_in*)it->ifa_addr;
        char buf[INET_ADDRSTRLEN] = {0};
        if (!::inet_ntop(AF_INET, &a->sin_addr, buf, sizeof(buf))) continue;
        found = buf;
        break;
    }
    ::freeifaddrs(list);
    return found;
}

// The link to open. Empty when the server is not running or has no token,
// so there is never a link printed that cannot work.
//
// On loopback this is the 127.0.0.1 form, same as INX. With Scope::Lan it
// is the device's Wi-Fi address, because that is the only form another
// phone can reach -- a 127.0.0.1 link pasted into a second device points
// that device at itself.
inline std::string ix_remote_url() {
    using namespace ix_remote;
    if (!g_running.load(std::memory_order_acquire) || g_token.empty())
        return std::string();
    std::string host = "127.0.0.1";
    if (g_lanBind) {
        const std::string lan = ix_remote_lan_ip();
        if (lan.empty()) return std::string();
        host = lan;
    }
    char url[256];
    snprintf(url, sizeof(url), "http://%s:%d/?t=%s",
             host.c_str(), IX_REMOTE_PORT, g_token.c_str());
    return std::string(url);
}

inline bool ix_remote_enabled() {
    return ix_remote::g_enabled.load(std::memory_order_acquire);
}

inline const std::string& ix_remote_token() { return ix_remote::g_token; }

// Applies whatever the page changed. Called once per frame on the render
// thread, so the control variables are only ever written from one thread.
inline void ix_remote_apply() {
    using namespace ix_remote;
    std::vector<Pending> todo;
    {
        std::lock_guard<std::mutex> lk(g_pendMtx);
        if (g_pending.empty()) return;
        todo.swap(g_pending);
    }
    for (const Pending& p : todo) {
        if (p.index < 0 || (size_t)p.index >= g_ctls.size()) continue;
        const IxCtl& c = g_ctls[(size_t)p.index];
        if (!c.set) continue;
        // Re-checked here, not only when the state was reported: the
        // licence can lapse between the page loading and a tap arriving,
        // and the queue is applied a frame later than the request.
        if (!ctl_allowed(c)) continue;
        float v = p.value;
        if (!std::isfinite(v)) continue;    // belt and braces; /api/set also checks
        if (c.type != IXC_BOOL) {           // clamp to the menu's own range
            if (v < c.lo) v = c.lo;
            if (v > c.hi) v = c.hi;
        }
        c.set(v);
    }
}

// Where the listener is reachable from. Loopback is the default and the
// safe answer; Lan is what makes a second phone on the same Wi-Fi able to
// open the link at all, and is opt-in. See the note at the top of the file.
enum class IxRemoteScope { Loopback = 0, Lan = 1 };

// Starts the server. Safe to call repeatedly.
inline bool ix_remote_start(IxRemoteScope scope = IxRemoteScope::Loopback) {
    using namespace ix_remote;
    if (g_running.load(std::memory_order_acquire)) return true;

    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return false;
    int one = 1;
    ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));

    const bool lan = (scope == IxRemoteScope::Lan);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port   = ::htons(IX_REMOTE_PORT);
    addr.sin_addr.s_addr = lan ? ::htonl(INADDR_ANY)        // reachable on the Wi-Fi
                               : ::htonl(INADDR_LOOPBACK);  // 127.0.0.1 only
    if (::bind(fd, (sockaddr*)&addr, sizeof(addr)) != 0) { ::close(fd); return false; }
    if (::listen(fd, 8) != 0) { ::close(fd); return false; }

    // No token, no server. ct_eq() refuses an empty secret, so starting
    // without one would answer 403 to everything anyway - but failing here
    // makes that explicit instead of looking like a broken page, and means
    // there is never a listener up with no usable gate.
    const std::string tok = make_token();
    if (tok.empty()) { ::close(fd); return false; }

    g_listenFd = fd;
    g_token    = tok;
    g_lanBind  = lan;
    g_running.store(true, std::memory_order_release);
    g_enabled.store(true, std::memory_order_release);
    std::thread(serve).detach();
    return true;
}

// Turning "Remote Control" off in the module used to leave this server
// listening for the life of the daemon, still answering to the same token.
// Now it actually stops: the listener is closed (which wakes the accept
// loop), every session is dropped, and the token is cleared so even a
// saved link is dead. Starting again mints a brand-new token and link.
inline void ix_remote_stop() {
    using namespace ix_remote;
    // exchange() both reads and clears, so a second call is a no-op.
    if (!g_running.exchange(false)) { g_enabled.store(false, std::memory_order_release); return; }
    g_enabled.store(false, std::memory_order_release);

    if (g_listenFd >= 0) {
        ::shutdown(g_listenFd, SHUT_RDWR);
        ::close(g_listenFd);
        g_listenFd = -1;
    }
    g_lanBind = false;
    {
        std::lock_guard<std::mutex> lk(g_sessMtx);
        g_sessions.clear();
        g_loginFails = 0;
        g_lockUntil  = 0;
    }
    g_token.clear();
}
