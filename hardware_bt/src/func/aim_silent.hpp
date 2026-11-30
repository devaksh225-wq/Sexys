#pragma once
// Aim Silent — ported from hook.h's UpdateSilentAimFast().
//
// What it does, in hook.h's own terms: read the local player's aiming-info
// object, take the shot's origin out of it, work out the delta from that
// origin to the target's head, and arm a hardware WRITE watchpoint on the
// direction field inside that same object so the game's own store lands
// with our delta instead of its own. The aim never moves; only the stored
// direction does, and it is the game itself that writes it.
//
// Field mapping from hook.h to this project's verified MAX INDIA offsets:
//   hook.h PlayerOffsets::HitObjInfo()   -> Offsets::aimInfo  (0xE58)
//   hook.h PlayerOffsets::AmmoBase()     -> Offsets::startPos (0x4C)
//   hook.h PlayerOffsets::SilentAimDir() -> Offsets::SilentAimDir
//   hook.h BoneOffsets::Head()           -> Offsets::Head     (0x6A8)
//
// aimInfo and startPos are already proven in this project: hwbp_aim's
// local_origin() reads the firing-ray origin through exactly that pair.
// raycast (0x40) is the direction field of the same struct -- it sits
// immediately before startPos (0x40 + sizeof(Vector3) == 0x4C), it is in
// the profile's "Aim & SilentAim" block marked "current working MAX
// INDIA", and it is the only field there no code had used yet. hook.h's
// SilentAimDir is server-driven (ix_rt().P.SilentAimDir, default 0), so
// there is no number to copy from it -- this identification comes from
// this project's own verified profile, not from a guess at hook.h's value.
//
// The aim point is the operator's selected bone, taken from
// PlayerData::getTargetWorld() -- the head case carries hook.h's
// HwbtHeadWorld() skull correction, applied once, there.
// The direction is the raw delta, NOT normalized -- hook.h's.
//
// Breakpoint-only, no fallback: if the watchpoint will not arm, the frame
// is skipped and the direction field is left exactly as the game wrote
// it. A direct store here is the one visible out-of-band write the
// watchpoint exists to avoid, so it is not present as a safety net.
#include "../other/memory.hpp"
#include "../game/Offsets.h"
#include "../game/data.hpp"
#include "../game/math.hpp"
#include "hwbp_aim.hpp"
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>

namespace aim_silent {

struct Settings {
    bool enabled = false;
};

struct Status {
    bool armed = false;
    std::string text = "OFF";
};

class Controller {
public:
    static Controller& instance() { static Controller c; return c; }

    void configure(const Settings& settings) {
        std::lock_guard<std::mutex> lock(mutex_);
        settings_ = settings;
    }
    Settings settings() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return settings_;
    }
    Status status() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return status_;
    }

private:
    // Self-starting singleton, same shape as misc::Controller: the worker
    // runs from construction and idles cheaply while the toggle is off, so
    // nothing has to be wired into main().
    Controller() { worker_ = std::thread([this] { loop(); }); }
    ~Controller() { running_.store(false); if (worker_.joinable()) worker_.join(); }

    void set_status(bool armed, const char* text) {
        std::lock_guard<std::mutex> lock(mutex_);
        status_.armed = armed;
        status_.text = text;
    }

    static bool finite3(const Vector3& v) {
        return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
    }

    // Full teardown. Only for the cases where the feature genuinely
    // should not be armed at all: toggled off, no driver, out of match,
    // unsupported backend.
    void release(const char* text) {
        if (armed_) {
            if (driver) driver->silent_bp_disarm();
            armed_ = false;
        }
        note(text);
        set_status(false, text);
    }

    // Everything transient goes through here instead: no target this poll,
    // an aim-info pointer caught mid-swap, an origin that read as zero.
    // The armed watchpoint is LEFT IN PLACE.
    //
    // This was the bug that made Aim Silent do nothing. The loop runs every
    // millisecond, and it used to call release() whenever a target was not
    // in the FOV that instant -- so on DitPro and TWT it was uninstalling
    // and reinstalling the watchpoint on every thread hundreds of times a
    // second, and the moment a shot actually resolved the point was as
    // likely as not to be absent. Holding costs nothing: the override is
    // only ever consumed when the game itself writes the direction field.
    void hold(const char* text) {
        note(text);
        set_status(armed_, text);
    }

    // One line to the terminal whenever the state changes, never repeated.
    // The menu carries no status text any more, so without this there is
    // no way to see why Aim Silent is not arming.
    void note(const char* text) {
        if (!text || text == last_note_) return;
        last_note_ = text;
        std::fprintf(stderr, "[Aim Silent] %s\n", text);
    }

    // Same selection the aim engine uses -- same player snapshot, same
    // view matrix, same FOV radius and range from its own settings, same
    // eligibility filters, and the same head-collider-then-head-bone
    // preference. Aim Silent and the aim features therefore never
    // disagree about which enemy is the target.
    // aim settings are read by the caller and passed in: taking
    // hwbp_aim's mutex while holding data::players_mutex would nest two
    // unrelated locks in an order nothing else uses.
    bool select_target(const hwbp_aim::Settings& aim, Vector3& headWorld, const char*& why) const {
        std::lock_guard<std::mutex> lock(data::players_mutex);
        const data::TouchFrame frame = data::touchFrame;
        float best_radius = aim.fov;
        bool found = false;
        for (const auto& player : data::players) {
            if (!player.addr || player.curHP <= 0 || !player.isVisible ||
                player.isKnocked || player.distance > aim.range) continue;
            // The operator's selected bone, exactly as Aimbot and
            // Silent Collider use it: head -> hook.h's HwbtHeadWorld()
            // skull point, neck -> neck, chest -> chest. Reading
            // player.headWorld directly here was the old behaviour and
            // it meant Aim Silent ignored the selector and aimed at a
            // raw head pivot that can sit at spine level on this game
            // (see data.cpp) -- which is why its shots registered on the
            // body. Offsets::HedColider is a pointer field in hook.h,
            // not a transform, so there is no collider position to
            // prefer here either.
            const Vector3 head = player.getTargetWorld(aim.bone);
            if (!finite3(head) || head == Vector3::Zero()) continue;
            const Vector3 screen = WorldToScreenPoint(frame.view, head);
            if (!finite3(screen) || screen.x < 1 || screen.y < 1 ||
                screen.x >= g_sw || screen.y >= g_sh) continue;
            const float radius = std::hypot(screen.x - g_sw * 0.5f, screen.y - g_sh * 0.5f);
            if (radius >= best_radius) continue;
            best_radius = radius;
            headWorld = head;
            found = true;
        }
        if (!found) why = "Waiting for target in FOV";
        return found;
    }

    void loop() {
        while (running_.load()) {
            const Settings settings = this->settings();

            if (!settings.enabled || !driver || !data::inMatch.load()) {
                release(settings.enabled ? "Waiting for match" : "OFF");
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
                continue;
            }
            if (!driver->silent_bp_supported()) {
                release("Unsupported on this driver");
                std::this_thread::sleep_for(std::chrono::milliseconds(250));
                continue;
            }

            const uint64_t local = data::localPlayerAddr.load();
            if (!local || local <= 0x10000ULL) {
                release("Waiting for local player");
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
                continue;
            }

            // aimInfo is the object both the origin and the direction live
            // in; it is replaced as the player's aim state changes, which is
            // why the watched address is re-resolved every poll rather than
            // cached.
            const uint64_t aimInfo = rpm<uint64_t>(local + Offsets::aimInfo);
            if (!aimInfo || aimInfo <= 0x10000ULL) {
                hold("Waiting for aim info");
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                continue;
            }

            Vector3 headWorld = Vector3::Zero();
            const char* why = "No target in FOV";
            const auto aim = hwbp_aim::controller().settings();
            if (!select_target(aim, headWorld, why)) {
                hold(why);
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                continue;
            }

            const Vector3 origin = rpm<Vector3>(aimInfo + Offsets::startPos);
            if (!finite3(origin) || origin == Vector3::Zero()) {
                hold("Waiting for shot origin");
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                continue;
            }

            // No lift applied here. The selected-bone point already
            // carries hook.h's correction for the head case (and must
            // carry none for neck/chest) -- adding one again here was a
            // double correction that pushed head shots above the skull
            // and neck/chest shots off their own volume.
            const Vector3 target = headWorld;

            // Raw delta, not normalized -- hook.h writes it exactly so.
            const float dir[3] = {
                target.x - origin.x,
                target.y - origin.y,
                target.z - origin.z
            };
            if (!std::isfinite(dir[0]) || !std::isfinite(dir[1]) || !std::isfinite(dir[2])) {
                hold("Invalid direction");
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                continue;
            }

            // Offsets::SilentAimDir: the server's value when the panel
            // sent one, otherwise the profile's raycast field it defaults
            // to. Either way this is no longer a hardcoded guess.
            const uintptr_t dirAddr = static_cast<uintptr_t>(aimInfo) + Offsets::SilentAimDir;

            // One-time sanity check on the field identification itself.
            // Offsets::raycast (0x40) is believed to be the direction field
            // -- the position is reasoned from the profile, not copied from
            // hook.h (whose SilentAimDir is server-driven), so it is worth
            // proving rather than assuming. A direction vector read live
            // from a firing player is finite and has a sane magnitude; a
            // field that is actually something else usually reads as zero,
            // non-finite, or absurdly large. Report-only: this never
            // changes the address or blocks arming.
            if (!field_checked_) {
                const Vector3 probe = rpm<Vector3>(dirAddr);
                const float len = std::sqrt(probe.x * probe.x + probe.y * probe.y + probe.z * probe.z);
                if (!finite3(probe)) {
                    std::fprintf(stderr, "[Aim Silent] direction field at aimInfo+0x%lx read non-finite"
                                         " -- Offsets::raycast may not be the direction field\n",
                                 (unsigned long)Offsets::raycast);
                    field_checked_ = true;
                } else if (len > 0.0001f) {
                    std::fprintf(stderr, "[Aim Silent] direction field at aimInfo+0x%lx looks like a vector"
                                         " (%.3f, %.3f, %.3f) len=%.3f\n",
                                 (unsigned long)Offsets::raycast, probe.x, probe.y, probe.z, len);
                    field_checked_ = true;
                }
                // All-zero is inconclusive while not firing, so leave the
                // check pending and look again next poll.
            }
            if (driver->silent_bp_arm(dirAddr, dir)) {
                armed_ = true;
                note(driver->silent_bp_stage());
                set_status(true, driver->silent_bp_stage());
            } else {
                // No fallback write. The arm failed, so this poll is skipped
                // and the game's own direction stands. The stage string says
                // which step failed and is printed once.
                armed_ = driver->silent_bp_armed();
                note(driver->silent_bp_stage());
                set_status(armed_, driver->silent_bp_stage());
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        release("OFF");
    }

    mutable std::mutex mutex_;
    Settings settings_{};
    Status status_{};
    std::atomic<bool> running_{true};
    bool armed_ = false;
    const char* last_note_ = nullptr;
    bool field_checked_ = false;
    std::thread worker_;
};

inline Controller& controller() { return Controller::instance(); }

} // namespace aim_silent
