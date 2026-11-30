#pragma once
// Aim Collider -- hardware-breakpoint port of hook.h's collider lock.
//
// hook.h does this, in its own terms:
//     HedColider    = Read<uintptr_t>(enemy + ColliderNode());
//     colliderField = enemy + AimCollider();
//     PdHwbpArmCollider(pd, colliderField, HedColider);
// i.e. it puts a write watchpoint on the enemy's aim-collider POINTER
// field and, at the instant the game stores into it, replaces the pointer
// (x0) with that enemy's own head-collider object. The game's own write
// still happens -- it just lands with our pointer, so nothing is written
// out of band.
//
// Offsets in this project (both deliberately kept out of the server-fed
// set, so they hold their verified static values):
//     ColliderNode() -> Offsets::HedColider    (0x740)  -- read a POINTER
//     AimCollider()  -> Offsets::Colider_Field (0x80)   -- field to watch
// HedColider is a pointer read out of the enemy, NOT a bone transform.
//
// Re-arm condition is hook.h's: a new enemy, or a new collider value, or
// nothing armed yet. Everything else is pushed as a register-value update
// on the existing watchpoint rather than a reinstall.
//
// No fallback. hook.h falls back to a direct Write<uintptr_t>() when the
// arm fails; that is the out-of-band write the watchpoint exists to avoid,
// so it is not reproduced -- a failed arm skips the frame and the game's
// own pointer stands.
#include "../other/memory.hpp"
#include "../game/Offsets.h"
#include "../game/data.hpp"
#include "../game/math.hpp"
#include "hwbp_aim.hpp"
#include <atomic>
#include <chrono>
#include <cmath>
#include <mutex>
#include <string>
#include <thread>

namespace aim_collider {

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
    // Self-starting singleton, same shape as misc:: and aim_silent::.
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

    void release(const char* text) {
        if (armed_) {
            if (driver) driver->collider_bp_disarm();
            armed_ = false;
        }
        last_enemy_ = 0;
        last_collider_ = 0;
        set_status(false, text);
    }

    // Same target choice as the aim engine and Aim Silent: same snapshot,
    // same view matrix, same FOV/range and eligibility filters, so the
    // features never disagree about which enemy is being worked on.
    // Returns the enemy's object address, which is what both offsets below
    // are applied to.
    uint64_t select_enemy(const hwbp_aim::Settings& aim) const {
        std::lock_guard<std::mutex> lock(data::players_mutex);
        const data::TouchFrame frame = data::touchFrame;
        float best_radius = aim.fov;
        uint64_t best = 0;
        for (const auto& player : data::players) {
            if (!player.addr || player.curHP <= 0 || !player.isVisible ||
                player.isKnocked || player.distance > aim.range) continue;
            // Selected-bone point, same as every other aim feature, so
            // all of them agree on which enemy is nearest the crosshair.
            // player.headWorld is the raw bone pivot and can sit at spine
            // level on this game (see data.cpp).
            const Vector3 head = player.getTargetWorld(aim.bone);
            if (!finite3(head) || head == Vector3::Zero()) continue;
            const Vector3 screen = WorldToScreenPoint(frame.view, head);
            if (!finite3(screen) || screen.x < 1 || screen.y < 1 ||
                screen.x >= g_sw || screen.y >= g_sh) continue;
            const float radius = std::hypot(screen.x - g_sw * 0.5f, screen.y - g_sh * 0.5f);
            if (radius >= best_radius) continue;
            best_radius = radius;
            best = player.addr;
        }
        return best;
    }

    void loop() {
        while (running_.load()) {
            const Settings settings = this->settings();

            if (!settings.enabled || !driver || !data::inMatch.load()) {
                release(settings.enabled ? "Waiting for match" : "OFF");
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
                continue;
            }
            if (!driver->collider_bp_supported()) {
                release("Unsupported on this driver");
                std::this_thread::sleep_for(std::chrono::milliseconds(250));
                continue;
            }
            if (!Offsets::Colider_Field || !Offsets::HedColider) {
                release("Collider offsets unavailable");
                std::this_thread::sleep_for(std::chrono::milliseconds(250));
                continue;
            }

            const auto aim = hwbp_aim::controller().settings();
            const uint64_t enemy = select_enemy(aim);
            if (!enemy) {
                release("Waiting for target in FOV");
                std::this_thread::sleep_for(std::chrono::milliseconds(8));
                continue;
            }

            // The head-collider object for THIS enemy. A pointer, read
            // fresh every poll: hook.h re-arms whenever it changes.
            const uint64_t head_collider = rpm<uint64_t>(enemy + Offsets::HedColider);
            if (!head_collider || head_collider <= 0x10000ULL) {
                set_status(armed_, "Waiting for head collider");
                std::this_thread::sleep_for(std::chrono::milliseconds(8));
                continue;
            }

            const uintptr_t field = static_cast<uintptr_t>(enemy) + Offsets::Colider_Field;

            // hook.h's need_rearm: new enemy, new collider value, or
            // nothing armed. Otherwise the value is simply refreshed.
            const bool rearm = (enemy != last_enemy_) ||
                               (head_collider != last_collider_) ||
                               !armed_;

            if (driver->collider_bp_arm(field, head_collider)) {
                armed_ = true;
                last_enemy_ = enemy;
                last_collider_ = head_collider;
                set_status(true, driver->collider_bp_stage());
            } else {
                // No fallback write: the frame is skipped and the game's
                // own collider pointer stands.
                armed_ = driver->collider_bp_armed();
                set_status(armed_, driver->collider_bp_stage());
            }
            (void)rearm;   // the driver re-installs only when `field` moves

            // 8ms: on the per-thread backends every tick pushes a register
            // override to each watched thread, and the collider pointer
            // only has to be current when the game resolves aim. Matches
            // Aim Silent's cadence and the ~12ms player-data refresh.
            std::this_thread::sleep_for(std::chrono::milliseconds(8));
        }
        release("OFF");
    }

    mutable std::mutex mutex_;
    Settings settings_{};
    Status status_{};
    std::atomic<bool> running_{true};
    bool armed_ = false;
    uint64_t last_enemy_ = 0;
    uint64_t last_collider_ = 0;
    std::thread worker_;
};

inline Controller& controller() { return Controller::instance(); }

} // namespace aim_collider
