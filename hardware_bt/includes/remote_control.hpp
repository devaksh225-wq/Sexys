#pragma once
// ============================================================
// remote_control.hpp -- "Remote" vs "Normal" control, asked after login
// ============================================================
// Normal: nothing changes at all. The on-device menu is the only thing
// that drives the features, exactly as before.
//
// Remote: the module's WebUI drives them as well. The client polls a
// control file the WebUI writes and applies what changed, and writes a
// status file back so the WebUI can show what is actually live.
//
// WHY A FILE AND NOT A SOCKET
// The obvious way to build "remote control" is to listen on a port.
// This does not, deliberately. A listener in this process would be a
// second, unauthenticated way in: anything on the device (any app, any
// adb shell, anything that can reach localhost) could drive the
// features, it would survive as an open port for the life of the
// process, and it would be visible to anything scanning the device.
// Instead the WebUI -- which already runs as root through KernelSU's
// exec bridge -- writes a file inside the module directory, and this
// process reads it. /data/adb is root-only, so the transport inherits
// root-only access instead of granting network access to anyone.
//
// WHAT THE CONTROL FILE IS NOT ALLOWED TO DO
// It carries feature toggles and nothing else. It cannot supply or
// change an offset, a key, a session token, or any security setting,
// because nothing here reads those fields -- they are not in the
// schema. And it cannot unlock anything the licence did not: every
// group below is gated on the same ix_feat_* check the menu uses, so a
// control file asking for aim on a licence without aim is ignored, the
// same as the menu refusing to show the page. Remote mode is a second
// way to press the buttons the operator already has, not a way around
// the gate.
//
// The file is treated as untrusted input even though only root can
// write it: ownership and permissions are verified before it is parsed
// (see trustworthy()), every value is range-checked, and anything
// malformed or unknown is ignored while the last good state stands.

#include "ix_features.h"
#include "daemon_config.hpp"
#include "../src/func/hwbp_aim.hpp"
#include "../src/func/misc.hpp"
#include "../src/ui/cfg.hpp"

#include <json.hpp>
#include <sys/stat.h>
#include <unistd.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <string>
#include <thread>

namespace remote {

enum class Mode { Normal = 0, Remote = 1 };

inline std::atomic<int>& mode_slot() {
    static std::atomic<int> slot{static_cast<int>(Mode::Normal)};
    return slot;
}
inline Mode mode() { return static_cast<Mode>(mode_slot().load(std::memory_order_acquire)); }
inline bool active() { return mode() == Mode::Remote; }

inline const char* control_path() {
    return "/data/adb/modules/hardwarebt_mods/webroot/control.json";
}
inline const char* status_path() {
    return "/data/adb/modules/hardwarebt_mods/webroot/status.json";
}

// ------------------------------------------------------------
// Asked after login: Remote or Normal
// ------------------------------------------------------------
// Same rule as the driver and HUD-style questions: with a terminal on
// stdin it asks, and with no tty (the module daemon starts the client
// with stdin on /dev/null) it takes config.json's "control_mode"
// instead, because there is nobody there to answer. Default is Normal
// in every ambiguous case -- an unanswered question must not be what
// switches a build into remote control.
inline Mode prompt() {
    if (!daemon_config::stdin_is_interactive()) {
        const std::string& fromConfig = daemon_config::get().control_mode;
        const Mode m = (fromConfig == "remote") ? Mode::Remote : Mode::Normal;
        mode_slot().store(static_cast<int>(m), std::memory_order_release);
        return m;
    }

    std::puts("\nControl:");
    std::puts("  1) Normal (on-device menu only)");
    std::puts("  2) Remote (WebUI drives it too)");
    char line[64];
    while (true) {
        std::printf("Control [1-2]: ");
        std::fflush(stdout);
        if (!std::fgets(line, sizeof(line), stdin)) break;   // EOF -> Normal
        const char* p = line;
        while (*p == ' ' || *p == '\t') ++p;
        if (*p == '1') { mode_slot().store(static_cast<int>(Mode::Normal), std::memory_order_release); return Mode::Normal; }
        if (*p == '2') { mode_slot().store(static_cast<int>(Mode::Remote), std::memory_order_release); return Mode::Remote; }
        std::puts("Invalid choice; enter 1 or 2.");
    }
    mode_slot().store(static_cast<int>(Mode::Normal), std::memory_order_release);
    return Mode::Normal;
}

// ------------------------------------------------------------
// Control-file trust check
// ------------------------------------------------------------
// Only a root-owned, non-symlink, regular file that no one but root can
// write is parsed. lstat (not stat) is deliberate: it reports on the
// path itself, so a symlink planted at that path is seen as a symlink
// and rejected rather than quietly followed to wherever it points.
// Group- and world-writable are refused too, so loosening the mode on
// the module directory does not silently become a way in.
inline bool trustworthy(const char* path) {
    struct stat st{};
    if (::lstat(path, &st) != 0)      return false;
    if (!S_ISREG(st.st_mode))         return false;   // symlink, dir, fifo, ...
    if (st.st_uid != 0)               return false;   // must be root-owned
    if (st.st_mode & (S_IWGRP | S_IWOTH)) return false;
    return true;
}

namespace detail {

template <typename T>
inline T clampv(T v, T lo, T hi) { return std::max(lo, std::min(hi, v)); }

inline bool get_bool(const nlohmann::json& o, const char* key, bool& out) {
    if (!o.contains(key) || !o[key].is_boolean()) return false;
    out = o[key].get<bool>();
    return true;
}

// Aim group. Gated on the licence's aim feature, same as the menu page.
inline void apply_aim(const nlohmann::json& j) {
    if (!j.contains("aim") || !j["aim"].is_object()) return;
    if (!ix_feat_aim()) return;
    const auto& a = j["aim"];

    auto s = hwbp_aim::controller().settings();
    bool b = false;
    if (get_bool(a, "aimbot", b))          s.x = b;
    if (get_bool(a, "silent_collider", b)) s.y = b;
    if (get_bool(a, "draw_fov", b))        s.draw_fov = b;
    // bone: 0 Head, 1 Neck, 2 Chest, 3 Body, 4 Legit. Anything outside
    // that is dropped rather than clamped -- a request for bone 9 is a
    // malformed request, not a request for Legit.
    if (a.contains("bone") && a["bone"].is_number_integer()) {
        const int bone = a["bone"].get<int>();
        if (bone >= 0 && bone <= 4) {
            s.bone = bone;
            cfg::aim::target_position = bone;   // func/silent.hpp reads this one
        }
    }
    if (a.contains("fov") && a["fov"].is_number())
        s.fov = clampv(a["fov"].get<float>(), 10.f, 2000.f);
    if (a.contains("range") && a["range"].is_number())
        s.range = clampv(a["range"].get<float>(), 1.f, 1000.f);
    hwbp_aim::controller().configure(s);
}

// ESP group. Gated on the licence's ESP feature.
inline void apply_esp(const nlohmann::json& j) {
    if (!j.contains("esp") || !j["esp"].is_object()) return;
    if (!ix_feat_esp()) return;
    const auto& e = j["esp"];

    get_bool(e, "box",       cfg::esp::box);
    get_bool(e, "line",      cfg::esp::line);
    get_bool(e, "info_bar",  cfg::esp::info_bar);
    get_bool(e, "skeleton",  cfg::esp::skeleton);
    get_bool(e, "health",    cfg::esp::health);
    get_bool(e, "distance",  cfg::esp::distance);
    get_bool(e, "weapon",    cfg::esp::weapon);
    get_bool(e, "bot_tag",   cfg::esp::bot_tag);
    get_bool(e, "tracer",    cfg::esp::tracer);
    get_bool(e, "crosshair", cfg::esp::crosshair);
    get_bool(e, "fov_circle",cfg::esp::fov_circle);
    get_bool(e, "name",      cfg::esp::name);
    get_bool(e, "head_dot",  cfg::esp::head_dot);
    if (e.contains("max_range") && e["max_range"].is_number())
        cfg::esp::max_range = clampv(e["max_range"].get<float>(), 1.f, 1000.f);
}

// Misc group. Gated on the licence's exploit feature, same as the menu's
// Misc page.
inline void apply_misc(const nlohmann::json& j) {
    if (!j.contains("misc") || !j["misc"].is_object()) return;
    if (!ix_feat_exploit()) return;
    const auto& m = j["misc"];

    auto s = misc::controller().settings();
    get_bool(m, "no_reload",   s.no_reload);
    get_bool(m, "no_recoil",   s.no_recoil);
    get_bool(m, "ghost_hack",  s.ghost_hack);
    get_bool(m, "ghost_float", s.ghost_float);
    misc::controller().configure(s);
}

inline void write_status() {
    const auto aim  = hwbp_aim::controller().settings();
    const auto misc_s = misc::controller().settings();

    nlohmann::json j;
    j["mode"] = active() ? "remote" : "normal";
    j["aim"] = {
        {"aimbot", aim.x}, {"silent_collider", aim.y},
        {"bone", aim.bone}, {"fov", aim.fov}, {"range", aim.range},
        {"draw_fov", aim.draw_fov}
    };
    j["esp"] = {
        {"box", cfg::esp::box}, {"line", cfg::esp::line},
        {"info_bar", cfg::esp::info_bar}, {"skeleton", cfg::esp::skeleton},
        {"health", cfg::esp::health}, {"distance", cfg::esp::distance},
        {"weapon", cfg::esp::weapon}, {"bot_tag", cfg::esp::bot_tag},
        {"tracer", cfg::esp::tracer}, {"crosshair", cfg::esp::crosshair},
        {"fov_circle", cfg::esp::fov_circle}, {"name", cfg::esp::name},
        {"head_dot", cfg::esp::head_dot}, {"max_range", cfg::esp::max_range}
    };
    j["misc"] = {
        {"no_reload", misc_s.no_reload}, {"no_recoil", misc_s.no_recoil},
        {"ghost_hack", misc_s.ghost_hack}, {"ghost_float", misc_s.ghost_float}
    };
    // Which groups the licence actually allows, so the WebUI can grey out
    // what it cannot turn on instead of appearing to fail silently.
    j["allowed"] = {
        {"aim", ix_feat_aim()}, {"esp", ix_feat_esp()}, {"exploit", ix_feat_exploit()}
    };

    // Written to a temp file in the same directory and renamed over the
    // real one, so the WebUI never reads a half-written file.
    const std::string tmp = std::string(status_path()) + ".tmp";
    {
        std::ofstream out(tmp, std::ios::trunc);
        if (!out.good()) return;
        out << j.dump(2);
    }
    ::chmod(tmp.c_str(), 0644);
    if (::rename(tmp.c_str(), status_path()) != 0) ::unlink(tmp.c_str());
}

inline void poll_loop() {
    time_t last_mtime = 0;
    off_t  last_size  = -1;
    bool   warned     = false;
    int    status_ticks = 0;

    while (true) {
        struct stat st{};
        const bool present = (::lstat(control_path(), &st) == 0);

        if (present && !trustworthy(control_path())) {
            if (!warned) {
                warned = true;
                // No detail about what failed -- that is a hint for
                // whoever planted it. The operator can see the file.
                std::puts("Remote: control file rejected.");
            }
        } else if (present) {
            warned = false;
            // Only re-read when it actually changed, so the on-device
            // menu stays usable in Remote mode: between WebUI edits
            // nothing is pushed back over what was set locally.
            if (st.st_mtime != last_mtime || st.st_size != last_size) {
                last_mtime = st.st_mtime;
                last_size  = st.st_size;
                nlohmann::json j;
                bool ok = false;
                try {
                    std::ifstream in(control_path());
                    if (in.good()) { in >> j; ok = j.is_object(); }
                } catch (...) {
                    ok = false;   // malformed: keep the last good state
                }
                if (ok) {
                    apply_aim(j);
                    apply_esp(j);
                    apply_misc(j);
                    write_status();
                    status_ticks = 0;
                }
            }
        }

        // Refresh status every ~3s even with no control change, so the
        // WebUI reflects what the on-device menu did too.
        if (++status_ticks >= 6) { write_status(); status_ticks = 0; }
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
    }
}

} // namespace detail

// Starts the poller, and only in Remote mode. In Normal mode this does
// nothing at all: no thread, no file reads, no status writes, so the
// control file is inert even if one is sitting there.
inline void start() {
    if (!active()) {
        std::puts("Control: on-device menu");
        return;
    }
    // Remote mode is a module feature: both files live in the module's
    // webroot, which is also what the WebUI serves. Started by hand
    // without the module installed there is no directory to talk
    // through, so say that plainly instead of running a poller that can
    // never see a control file.
    struct stat dir{};
    const char* webroot = "/data/adb/modules/hardwarebt_mods/webroot";
    if (::stat(webroot, &dir) != 0 || !S_ISDIR(dir.st_mode)) {
        std::puts("Control: Remote selected, but the module is not installed -- using the on-device menu");
        mode_slot().store(static_cast<int>(Mode::Normal), std::memory_order_release);
        return;
    }
    detail::write_status();
    static std::thread worker(detail::poll_loop);
    worker.detach();
    std::puts("Control: WebUI (on-device menu still works)");
}

} // namespace remote
