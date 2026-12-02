#pragma once
// ============================================================
// remote_control.hpp -- "Remote" vs "Normal" control, asked after login
// ============================================================
// Normal: nothing changes at all. The on-device menu is the only thing
// that drives the features, exactly as before. No server, no thread, no
// port -- ix_remote_start() is never called.
//
// Remote: after login the client serves a page and prints a link. Opening
// that link, logging in with the same licence key, and tapping a control
// drives the same variables the on-device menu drives.
//
// The server itself is ix_remote.hpp, ported from InvisibleX's
// jni/src/ix_remote.h. This file is the part that is specific to this
// binary: which controls exist, how to read and write each one, and which
// licence gate each sits behind.
//
// WHY THIS REPLACED THE CONTROL-FILE VERSION
// The first version of this file polled a JSON file that the module's
// WebUI wrote, and avoided opening a port on purpose. It worked, but it
// could only ever be driven from the WebUI on the same device -- there is
// no way for a second phone to write a file under /data/adb on this one.
// "A link another person on the same Wi-Fi can open" cannot be built that
// way, so the transport is now the HTTP server INX already uses for
// exactly this, with INX's two gates kept intact.
//
// WHAT THE PAGE CANNOT DO
// It can press the buttons the operator already has, and nothing else.
// The control list below is the whole schema: there is no field for an
// offset, a key, a session token, a driver choice or any security
// setting, so none of those can be supplied or changed through it. And it
// cannot unlock anything the licence did not -- every control carries the
// same ix_feat_* gate the menu page uses, checked when the state is
// reported and again when a change is applied. A tap asking for aim on a
// licence without aim is dropped, the same as the menu refusing to show
// the page.
//
// The on-device menu keeps working in Remote mode on purpose. Making it
// web-only would mean an unreachable page (Wi-Fi dropped, browser closed,
// phone locked) leaves the session with no control at all.

#include "ix_features.h"
#include "daemon_config.hpp"
#include "ix_remote.hpp"
#include "../src/func/hwbp_aim.hpp"
#include "../src/func/misc.hpp"
#include "../src/ui/cfg.hpp"

#include <atomic>
#include <cstdio>
#include <string>

namespace remote {

// Loopback and Lan are both "Remote"; they differ only in where the
// listener can be reached from. Kept as one enum so active() stays a
// single check everywhere else.
enum class Mode { Normal = 0, Remote = 1, RemoteLan = 2 };

inline std::atomic<int>& mode_slot() {
    static std::atomic<int> slot{static_cast<int>(Mode::Normal)};
    return slot;
}
inline Mode mode()   { return static_cast<Mode>(mode_slot().load(std::memory_order_acquire)); }
inline bool active() { return mode() != Mode::Normal; }
inline bool lan()    { return mode() == Mode::RemoteLan; }

// ------------------------------------------------------------
// Asked after login: Normal, Remote, or Remote over Wi-Fi
// ------------------------------------------------------------
// Same rule as the driver and HUD-style questions: with a terminal on
// stdin it asks, and with no tty (the module daemon starts the client
// with stdin on /dev/null) it takes config.json's "control_mode"
// instead, because there is nobody there to answer.
//
// Default is Normal in every ambiguous case -- an EOF, a missing field, a
// typo, or any value other than the exact strings below. An unanswered
// question must not be what puts a build under remote control, and it
// certainly must not be what opens a port to the network.
inline Mode prompt() {
    auto commit = [](Mode m) {
        mode_slot().store(static_cast<int>(m), std::memory_order_release);
        return m;
    };

    if (!daemon_config::stdin_is_interactive()) {
        const std::string& fromConfig = daemon_config::get().control_mode;
        if (fromConfig == "remote_lan") return commit(Mode::RemoteLan);
        if (fromConfig == "remote")     return commit(Mode::Remote);
        return commit(Mode::Normal);
    }

    std::puts("\nControl:");
    std::puts("  1) Normal  (on-device menu only)");
    std::puts("  2) Remote  (link on this device only)");
    std::puts("  3) Remote  (link on this Wi-Fi -- another phone can open it)");
    char line[64];
    while (true) {
        std::printf("Control [1-3]: ");
        std::fflush(stdout);
        if (!std::fgets(line, sizeof(line), stdin)) break;   // EOF -> Normal
        const char* p = line;
        while (*p == ' ' || *p == '\t') ++p;
        if (*p == '1') return commit(Mode::Normal);
        if (*p == '2') return commit(Mode::Remote);
        if (*p == '3') return commit(Mode::RemoteLan);
        std::puts("Invalid choice; enter 1, 2 or 3.");
    }
    return commit(Mode::Normal);
}

// ------------------------------------------------------------
// The control list
// ------------------------------------------------------------
// Every entry is a getter, a setter and a licence gate. Getters and
// setters are capture-less lambdas so they convert to plain function
// pointers -- no allocation, and nothing captured that could dangle.
//
// The aim and misc getters/setters go through controller().settings() and
// configure() rather than touching a variable, because those engines hand
// out a COPY of their settings. Writing into that copy would change
// nothing; configure() is what publishes it.
namespace detail {

inline void register_controls() {
    ix_remote_clear();

    // ── Aim ────────────────────────────────────────────────
    ix_remote_add("aimbot", "Aim", "Aimbot", IXC_BOOL,
        []{ return hwbp_aim::controller().settings().x ? 1.0f : 0.0f; },
        [](float v){ auto s = hwbp_aim::controller().settings();
                     s.x = (v > 0.5f);
                     hwbp_aim::controller().configure(s); },
        ix_feat_aim);

    ix_remote_add("silent_collider", "Aim", "Silent Collider", IXC_BOOL,
        []{ return hwbp_aim::controller().settings().y ? 1.0f : 0.0f; },
        [](float v){ auto s = hwbp_aim::controller().settings();
                     s.y = (v > 0.5f);
                     hwbp_aim::controller().configure(s); },
        ix_feat_aim);

    ix_remote_add("draw_fov", "Aim", "Draw FOV Circle", IXC_BOOL,
        []{ return hwbp_aim::controller().settings().draw_fov ? 1.0f : 0.0f; },
        [](float v){ auto s = hwbp_aim::controller().settings();
                     s.draw_fov = (v > 0.5f);
                     hwbp_aim::controller().configure(s); },
        ix_feat_aim);

    // Target bone. Writes cfg::aim::target_position as well, because
    // func/silent.hpp reads that one rather than the engine's copy --
    // exactly what the menu does when the selector moves.
    ix_remote_add("bone", "Aim", "Target Bone", IXC_ENUM,
        []{ return (float)hwbp_aim::controller().settings().bone; },
        [](float v){ int b = (int)(v + 0.5f);
                     if (b < 0 || b > 4) return;      // malformed, not clamped
                     auto s = hwbp_aim::controller().settings();
                     s.bone = b;
                     hwbp_aim::controller().configure(s);
                     cfg::aim::target_position = b; },
        ix_feat_aim, 0.0f, 4.0f, 1.0f, nullptr, nullptr,
        R"([{"label":"Head","value":0},{"label":"Neck","value":1},)"
        R"({"label":"Chest","value":2},{"label":"Body","value":3},)"
        R"({"label":"Legit","value":4}])");

    ix_remote_add("fov", "Aim", "FOV", IXC_FLOAT,
        []{ return hwbp_aim::controller().settings().fov; },
        [](float v){ auto s = hwbp_aim::controller().settings();
                     s.fov = v;
                     hwbp_aim::controller().configure(s); },
        ix_feat_aim, 10.0f, 2000.0f, 5.0f, "px");

    ix_remote_add("range", "Aim", "Range", IXC_FLOAT,
        []{ return hwbp_aim::controller().settings().range; },
        [](float v){ auto s = hwbp_aim::controller().settings();
                     s.range = v;
                     hwbp_aim::controller().configure(s); },
        ix_feat_aim, 1.0f, 1000.0f, 1.0f, "m");

    // ── ESP ────────────────────────────────────────────────
    // Plain globals, so these read and write directly.
    #define HWBT_ESP_BOOL(id, label, var)                      \
        ix_remote_add(id, "ESP", label, IXC_BOOL,               \
            []{ return (var) ? 1.0f : 0.0f; },                 \
            [](float v){ (var) = (v > 0.5f); },                \
            ix_feat_esp)

    HWBT_ESP_BOOL("esp_box",       "Box",        cfg::esp::box);
    HWBT_ESP_BOOL("esp_line",      "Line",       cfg::esp::line);
    HWBT_ESP_BOOL("esp_info_bar",  "Info Bar",   cfg::esp::info_bar);
    HWBT_ESP_BOOL("esp_skeleton",  "Skeleton",   cfg::esp::skeleton);
    HWBT_ESP_BOOL("esp_health",    "Health",     cfg::esp::health);
    HWBT_ESP_BOOL("esp_distance",  "Distance",   cfg::esp::distance);
    HWBT_ESP_BOOL("esp_weapon",    "Weapon",     cfg::esp::weapon);
    HWBT_ESP_BOOL("esp_bot_tag",   "Bot Tag",    cfg::esp::bot_tag);
    HWBT_ESP_BOOL("esp_tracer",    "Tracer",     cfg::esp::tracer);
    HWBT_ESP_BOOL("esp_crosshair", "Crosshair",  cfg::esp::crosshair);
    HWBT_ESP_BOOL("esp_fov_circle","FOV Circle", cfg::esp::fov_circle);
    HWBT_ESP_BOOL("esp_name",      "Name",       cfg::esp::name);
    HWBT_ESP_BOOL("esp_head_dot",  "Head Dot",   cfg::esp::head_dot);
    HWBT_ESP_BOOL("esp_visible_chk","Visible Check", cfg::esp::visible_check);
    #undef HWBT_ESP_BOOL

    ix_remote_add("esp_max_range", "ESP", "Max Range", IXC_FLOAT,
        []{ return cfg::esp::max_range; },
        [](float v){ cfg::esp::max_range = v; },
        ix_feat_esp, 1.0f, 1000.0f, 1.0f, "m");

    // ── Misc ───────────────────────────────────────────────
    #define HWBT_MISC_BOOL(id, label, field)                           \
        ix_remote_add(id, "Misc", label, IXC_BOOL,                     \
            []{ return misc::controller().settings().field ? 1.0f : 0.0f; }, \
            [](float v){ auto s = misc::controller().settings();       \
                         s.field = (v > 0.5f);                         \
                         misc::controller().configure(s); },           \
            ix_feat_exploit)

    HWBT_MISC_BOOL("no_reload",   "No Reload",   no_reload);
    HWBT_MISC_BOOL("no_recoil",   "No Recoil",   no_recoil);
    HWBT_MISC_BOOL("ghost_hack",  "Ghost Hack",  ghost_hack);
    HWBT_MISC_BOOL("ghost_float", "Ghost Float", ghost_float);
    #undef HWBT_MISC_BOOL

    // No info rows are published. INX's page shows licence and feature
    // detail there; this build deliberately does not, for the same reason
    // the startup banner no longer reports the offset system or which
    // features are unlocked -- that is not something to put on a page
    // anyone holding the link can load.
}

} // namespace detail

// ------------------------------------------------------------
// Start
// ------------------------------------------------------------
// licenceKey is the key this client already verified with the server. It
// is the page's password: ix_remote_set_key("") means nobody can log in
// at all, which is the right answer whenever the key is not known.
inline void start(const std::string& licenceKey) {
    if (!active()) {
        std::puts("Control: on-device menu");
        return;
    }

    // "N/A" is what getLicenseKey() returns when it has nothing, and it
    // must never become the page's password -- it would be a password
    // anyone could guess. Treated as no key at all.
    const bool haveKey = !licenceKey.empty() && licenceKey != "N/A";
    if (!haveKey) {
        std::puts("Control: remote needs a verified key -- using the on-device menu");
        mode_slot().store(static_cast<int>(Mode::Normal), std::memory_order_release);
        return;
    }

    detail::register_controls();
    ix_remote_set_key(licenceKey);

    const IxRemoteScope scope = lan() ? IxRemoteScope::Lan : IxRemoteScope::Loopback;
    if (!ix_remote_start(scope)) {
        // Port busy (a second instance, or the INX daemon already on
        // 8787) or the kernel refused randomness for the token. Either
        // way there is no usable server, so fall back rather than leave
        // the session believing it has remote control.
        std::puts("Control: remote server could not start -- using the on-device menu");
        mode_slot().store(static_cast<int>(Mode::Normal), std::memory_order_release);
        return;
    }

    const std::string url = ix_remote_url();
    if (url.empty()) {
        // Lan was asked for but the device has no address on a network,
        // so any link printed would point nowhere.
        ix_remote_stop();
        std::puts("Control: no network address for the remote link -- using the on-device menu");
        mode_slot().store(static_cast<int>(Mode::Normal), std::memory_order_release);
        return;
    }

    std::puts("\nControl: remote (the on-device menu still works)");
    std::printf("  Open: %s\n", url.c_str());
    std::puts("  Log in on that page with your licence key.");
    if (lan())
        std::puts("  Reachable from this Wi-Fi. The link and the key are both needed.");
    else
        std::puts("  Reachable from this device only.");
}

// Applied once per frame on the render thread, so the control variables
// are only ever written from the thread that owns them. A no-op in Normal
// mode and whenever nothing is queued.
inline void apply() {
    if (!active()) return;
    ix_remote_apply();
}

} // namespace remote
