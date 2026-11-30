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
};

inline int map_driver_name(const std::string& name) {
    if (name == "paradise") return 3;   // driver_selection::Paradise
    if (name == "bing")     return 2;   // driver_selection::Bing
    if (name == "ditkpm")   return 7;   // driver_selection::DitPro
    // "auto", "sodium", "kma", "ldg", "rthook", or anything else this
    // binary never implemented a backend for: Paradise, same default
    // module-inxmods itself marks "recommended".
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
        return p;
    }();
    return parsed;
}

// True only when config.json exists and parsed -- i.e. this binary is
// being run under the inx_mods daemon rather than by hand. Used to log
// which path was taken, not to change any behaviour by itself.
inline bool running_under_daemon() { return get().loaded; }

} // namespace daemon_config
