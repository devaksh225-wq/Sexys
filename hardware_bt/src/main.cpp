#include "ui/bar.hpp"
// ============================================
// main.cpp - Full Code (Player Counter + Control System)
// ============================================
#include "Login.h"
#include "driver.h"
#include "Android_draw/draw.h"
#include "ui/styles/styles.h"
#include "ui/menu.hpp"
#include "other/memory.hpp"
#include "game/data.hpp"
#include "func/esp.hpp"
#include "func/silent.hpp"
#include "func/hwbp_aim.hpp"   // target-bone sync after cfg::load_config()
#include "remote_control.hpp"  // Remote/Normal control, asked after login
#include "func/volume_key.hpp"
#include "game/ServerOffsets.hpp"
#include "daemon_config.hpp"
#include "ui/cfg.hpp"
#include "protect/security.hpp"
#include <cstdio>
#include <string>
#include <thread>
#include <chrono>
#include <cstdlib>
#include <unistd.h>
#include <android/log.h>
#include <sys/stat.h>
#include <cstring>
#include <imgui.h>

#define LOG(...) ((void)0)

static Authentication g_auth;

// ============================================
// Enemy Counter Draw
// ============================================
static void DrawEnemyCounter() {
    // Replaced by KernelSRC Dynamic Island pill in bar::render()
}


// ============================================
// Launch target
// ============================================
// MAX INDIA is the only target now, so there is nothing to ask: its
// offsets are applied automatically at startup. The other Free Fire
// package profiles and their offset tables were removed from
// VersionProfiles.hpp entirely.
static bool select_version() {
    if(!versions::Apply(1)){std::puts("Initialization failed.");return false;}
    std::printf("Target: %s - %s  [%s]\n",
        versions::selected->label,versions::selected->version,versions::selected->package);
    return true;
}

// Asked right after driver selection, same CLI prompt style as
// select_version()/driver_selection::prompt(): which shape the top-of-
// screen HUD pill uses -- Bar (the existing horizontal pill) or Volume
// (a vertical rounded slider look). Stored in cfg::hud::counter_style
// for bar::render() to branch on; deliberately not persisted to the
// saved config file (see cfg.hpp), so this is asked fresh every launch.
static void select_counter_style() {
    // Asked whenever there is a terminal to ask on -- that is the old
    // behaviour, restored. config.json's "menu_open" is used only when
    // the process has no tty (started by the module daemon with stdin on
    // /dev/null), where there is nobody to answer. Checking for the
    // terminal rather than for the file is the point: the module's
    // config.json sits at a fixed path, so once the module was installed
    // the file existed even for a hand-started run and the question
    // stopped being asked at all.
    const int fromConfig = daemon_config::get().menu_style;
    if (fromConfig >= 0 && !daemon_config::stdin_is_interactive()) {
        cfg::hud::counter_style = fromConfig;
        std::printf("HUD style (from module config): %s\n",
            fromConfig == 1 ? "Volume" : "Bar");
        return;
    }
    std::puts("\nHUD style:");
    std::puts("  1) Bar    (horizontal pill, top-center)");
    std::puts("  2) Volume (vertical slider, top-center)");
    char line[64];
    while (true) {
        std::printf("Style [1-2]: "); std::fflush(stdout);
        if (!std::fgets(line, sizeof(line), stdin)) { cfg::hud::counter_style = 0; return; }
        if (!std::strchr(line, '\n') && !std::feof(stdin)) {
            int c; while ((c = std::getchar()) != '\n' && c != EOF) {}
            std::puts("Enter 1 or 2.");
            continue;
        }
        char* p = line;
        while (*p == ' ' || *p == '\t') ++p;
        if (*p == '1') { cfg::hud::counter_style = 0; return; }
        if (*p == '2') { cfg::hud::counter_style = 1; return; }
        std::puts("Enter 1 or 2.");
    }
}

static bool launch_target() {
    // Package is selected from the compiled profile table, never shell input.
    const std::string command=std::string("monkey -p ")+versions::selected->package+
        " -c android.intent.category.LAUNCHER 1 >/dev/null 2>&1";
    if(std::system(command.c_str())!=0){
        std::fprintf(stderr,"Unable to launch %s. Check that the selected version is installed.\n",versions::selected->package);
        return false;
    }
    return true;
}

static void delete_client_sh() {
    // Disabled self-deletion so the binary persists in /data/local/tmp/
    /*
    std::this_thread::sleep_for(std::chrono::seconds(3));
    std::string targetPath = SEC_STR("/data/local/tmp/client.sh");
    struct stat st;
    if (stat(targetPath.c_str(), &st) == 0) {
        remove(targetPath.c_str());
    }
    system(SEC_STR("sleep 2; rm -f /data/local/tmp/client.sh >/dev/null 2>&1 &").c_str());
    */
}

// ============================================
// Main
// ============================================
int main() {
    // 1. Initialize Security Subsystem (anti-trace, anti-dump, golden hash, watchdog)
    sec::Security::Init();

    // 2. Authenticate session
    if (!g_auth.run()) {
        return 0;
    }

    // Account info for the menu's Info page -- read once, right after
    // the server round-trip in g_auth.run() succeeds.
    cfg::account::license_key  = g_auth.getLicenseKey();
    cfg::account::seller_name  = g_auth.getSellerName();
    cfg::account::expiry_date  = g_auth.getExpiryDate();
    cfg::account::status       = g_auth.getStatus();
    cfg::account::days_remain  = g_auth.getDaysRemain();
    cfg::account::remain_secs  = g_auth.getRemainSeconds();
    cfg::account::devices_used = g_auth.getDevicesUsed();
    cfg::account::devices_max  = g_auth.getMaxDevices();

    // Bind this project's own security subsystem to the real login that
    // just happened. sec::Security::IsSessionAuthenticated() was always
    // false before this -- nothing ever called AuthenticateSession() for
    // the new Authentication class -- so every run fell into the branch
    // below, nullified Offsets::, and printed "Cannot apply version
    // offsets." (and, downstream, broke HWBPY, which reads those same
    // offsets). getSessionToken() returns the server-issued token only
    // when g_auth.run() actually authenticated, so this call is exactly
    // as strict as the check it feeds.
    sec::Security::AuthenticateSession(g_auth.getSessionToken());

    if (!sec::Security::IsSessionAuthenticated()) {
        sec::Security::TriggerTamperAction();
        Offsets::Nullify();
    }

    // Asked right after login, before anything else is set up: is the
    // on-device menu the only thing that drives the features, or is a
    // remote page serving them too (and if so, reachable from this
    // device only or from the Wi-Fi). Only the answer is taken here --
    // the server is started further down, once the controllers and the
    // offsets are up, because the page must not be able to touch a
    // control before the thing behind it exists.
    remote::prompt();

    if(!select_version())return 1;

    // Static profile is loaded; now let the server's offset set override
    // whatever it supplied. Additive -- anything the panel does not send
    // keeps the profile value (see game/ServerOffsets.hpp).
    server_offsets::apply_and_report();

    static c_driver drv;
    driver = &drv;

    select_counter_style();
    // Bar style: the menu opens and closes by tapping the pill (the
    // click region in bar.cpp, unchanged).
    // Volume style: the physical Volume Up key opens and closes it
    // instead, and the widget carries no tap target (see
    // func/volume_key.hpp). Printed either way so it is obvious from
    // the terminal which control is live -- and if no KEY_VOLUMEUP
    // device could be opened, bar.cpp keeps a tap region as a fallback
    // so the menu is never unreachable.
    if (cfg::hud::counter_style == 1) {
        const bool attached = volume_key::start();
        std::printf(attached
            ? "Menu control: Volume Up key\n"
            : "Menu control: no KEY_VOLUMEUP device found -- falling back to tapping the widget\n");
    } else {
        std::puts("Menu control: tap the bar");
    }

    screen_config();
    int max_size = (displayInfo.height > displayInfo.width
                    ? displayInfo.height : displayInfo.width);
    int min_size = (displayInfo.height < displayInfo.width
                    ? displayInfo.height : displayInfo.width);

    g_sw = static_cast<float>(max_size);
    g_sh = static_cast<float>(min_size);
    native_window_screen_x = max_size;
    native_window_screen_y = min_size;

    if (!initGUI_draw(native_window_screen_x, native_window_screen_y, true)) {
        return -1;
    }

    if(!launch_target())return 1;
    touch::init(max_size, min_size, (uint8_t)displayInfo.orientation);
    std::thread(delete_client_sh).detach();

    game::init();
    data::thread_start();
    silent::thread_start();

    // 🟢 Load saved configuration from /data/local/tmp/neoFF.c
    cfg::load_config();

    // The saved target-bone pick lives in cfg (aim_target_position) and
    // was only ever read by func/silent.hpp; the HWBP engine kept its own
    // settings.bone, which nothing restored at startup. So after a
    // relaunch the two disagreed -- silent used the saved pick while the
    // engine and the menu were back on Head. It matters more now that
    // Body and Legit are two of the choices, so the engine is handed the
    // saved value here, once, right after the config is read.
    {
        auto& aim_engine = hwbp_aim::controller();
        auto aim_settings = aim_engine.settings();
        if (aim_settings.bone != cfg::aim::target_position) {
            aim_settings.bone = cfg::aim::target_position;
            aim_engine.configure(aim_settings);
        }
    }

    // Remote mode only: registers the controls, starts the server and
    // prints the link. The licence key this client already verified is
    // the page's password -- see remote_control.hpp. In Normal mode this
    // opens no port and starts no thread at all.
    remote::start(g_auth.getLicenseKey());

    static uint32_t s_frame_ticker = 0;

    while (true) {
        if ((++s_frame_ticker % 300) == 0) {
            sec::Security::DistributedCheck(2);
        }

        auto frame_start = std::chrono::steady_clock::now();

        // Whatever the remote page changed since the last frame, applied
        // here so every control variable is only ever written from this
        // thread. No-op in Normal mode and when nothing is queued.
        remote::apply();
        drawBegin();
        bool run = game::valid();
        ui::menu::render();

        // Enemy counter
        DrawEnemyCounter();

        drawEnd();
        int target_fps = cfg::settings::get_target_fps();
        if (target_fps > 0) {
            int64_t target_us = 1000000 / target_fps;
            auto frame_end = std::chrono::steady_clock::now();
            int64_t elapsed_us = std::chrono::duration_cast<std::chrono::microseconds>(
                frame_end - frame_start).count();
            if (elapsed_us < target_us) {
                usleep(static_cast<useconds_t>(target_us - elapsed_us));
            }
        } else {
            usleep(1000);
        }
    }
    return 0;
}