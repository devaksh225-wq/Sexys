#pragma once
// ============================================================
// daemon_config.hpp
// ============================================================
// Bridge from the inx_mods module's non-interactive daemon to this
// binary's two remaining interactive prompts (driver pick, HUD style).
//
// Nothing here changes how client.sh behaves when launched by hand from
// a real terminal: both prompts below already degrade gracefully on
// EOF (fgets()/cin.getline() return immediately when stdin is
// /dev/null, they do not block), so there was never a hang risk. The
// real problem was narrower -- c_driver()'s constructor calls
// std::exit(EXIT_FAILURE) when no driver was chosen, and under the
// daemon (stdin == /dev/null, no TTY) that is exactly what happens on
// every single launch. This file gives the daemon path a way to supply
// a driver choice and a HUD style without ever touching stdin, so the
// interactive prompts stay exactly as they are for manual use and are
// simply skipped when a config file supplies the answer.
//
// Source of truth: the module's own config.json, same file inxlaunch.sh
// writes "driver" into and the WebUI writes "menu_open"/"key" into:
//     /data/adb/modules/inx_mods/webroot/config.json
// Read-only here -- this binary never writes config.json, only reads it.
//
// Driver name strings come from inxlaunch.sh's own menu, not invented:
//   auto, sodium, kma, ldg, paradise, bing, ditkpm, rthook
// hardware_bt only ever implemented four backends (Paradise, TWT, WIND,
// NB9, DitPro -- see driver_selection.hpp); sodium/kma/ldg/rthook have
// no code behind them in this project at all, so they are never mapped
// to a fabricated choice. "auto" and the four unimplemented names all
// fall back to Paradise, the same backend module-inxmods itself labels
// "recommended" -- not a guess, just the project's own stated default,
// applied when the daemon's choice names something this binary doesn't
// have. Anything client.sh does implement (paradise, bing, ditkpm) maps
// to its real numeric driver_selection choice and nothing else.

#include <json.hpp>
#include <cstdio>
#include <fstream>
#include <string>
#include <unistd.h>

namespace daemon_config {

inline const char* config_path() {
    return "/data/adb/modules/inx_mods/webroot/config.json";
}

// Parsed once per process. -1 means "no usable value found" for every
// field below, which the caller treats as "fall through to the
// interactive prompt" -- never as a 0/false value of its own.
struct Parsed {
    bool   loaded = false;   // config.json existed and parsed as an object
    int    driver = -1;      // driver_selection:: numeric choice, or -1
    int    menu_style = -1;  // 0=Bar, 1=Volume, or -1
    std::string key;         // config.json's "key" field, "" if absent/empty
    std::string control_mode;// "normal" | "remote" | "remote_lan", "" if absent (-> Normal)
};

inline int map_driver_name(const std::string& name) {
    if (name == "paradise") return 3;   // driver_selection::Paradise
    if (name == "twt")      return 4;   // driver_selection::TWT
    // Paradise and TWT are the only backends offered now (see
    // driver_selection.hpp). Every other name the panel can send --
    // "auto", and the KPM-style ones this build no longer offers or
    // never implemented at all (bing, ditkpm, sodium, kma, ldg, rthook)
    // -- resolves to Paradise, the backend module-inxmods itself marks
    // "recommended". Nothing is mapped to a backend that is off the list.
    return 3;
}

inline const Parsed& get() {
    static const Parsed parsed = [] {
        Parsed p;
        std::ifstream in(config_path());
        if (!in.good()) return p;   // no config file -- not running under the module
        nlohmann::json j;
        try {
            in >> j;
        } catch (...) {
            return p;   // malformed config.json -- treat as absent, never guess
        }
        if (!j.is_object()) return p;
        p.loaded = true;

        if (j.contains("driver") && j["driver"].is_string()) {
            const std::string drv = j["driver"].get<std::string>();
            if (!drv.empty()) p.driver = map_driver_name(drv);
        }

        if (j.contains("menu_open") && j["menu_open"].is_string()) {
            const std::string style = j["menu_open"].get<std::string>();
            if (style == "volume") p.menu_style = 1;
            else if (style == "bar") p.menu_style = 0;
            // anything else (empty, unrecognised): leave at -1, prompt
        }

        if (j.contains("key") && j["key"].is_string()) {
            p.key = j["key"].get<std::string>();
        }

        // Only the exact string "remote" selects remote control. Any
        // other value, a missing field or a malformed one leaves this
        // empty, which remote::prompt() reads as Normal -- a config
        // typo must not be what puts a build under WebUI control.
        if (j.contains("control_mode") && j["control_mode"].is_string()) {
            const std::string mode = j["control_mode"].get<std::string>();
            if (mode == "remote" || mode == "remote_lan" || mode == "normal")
                p.control_mode = mode;
        }
        return p;
    }();
    return parsed;
}

// True only when config.json exists and parsed -- i.e. this binary is
// being run under the inx_mods daemon rather than by hand. Used to log
// which path was taken, not to change any behaviour by itself.
inline bool running_under_daemon() { return get().loaded; }

// Whether there is a real terminal on stdin.
//
// This is what decides whether the config values below are used at all,
// and it exists because of a real regression: the module's config.json
// lives at a fixed path, so once the inx_mods module was installed the
// file was present even when client.sh was started by hand from a shell
// -- and the config path then swallowed the driver and HUD-style
// questions the binary had always asked. It simply stopped asking.
//
// With this check the rule is about how the process was started, not
// about whether a file happens to exist: launched from a terminal, it
// asks exactly as it always did; launched by the daemon (stdin is
// /dev/null, no tty) it reads config.json and asks nothing, because
// there is nobody there to answer.
inline bool stdin_is_interactive() { return ::isatty(STDIN_FILENO) == 1; }

} // namespace daemon_config
