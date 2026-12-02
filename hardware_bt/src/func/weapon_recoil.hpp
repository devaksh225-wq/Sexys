#pragma once
// ============================================================
// weapon_recoil.hpp -- zero the active weapon's recoil/spread float
// ============================================================
// One implementation of hook.h's IxUpdateNoRecoil chain, in a header with
// no dependencies beyond memory access and the offsets, so both of its
// callers can use it without either including the other:
//
//   * func/misc.hpp         -- the Misc "No Recoil" toggle
//   * func/hwbp_aim.hpp     -- Silent Collider, which needs it on whether
//                              or not that toggle is set (see below)
//
// WHY SILENT COLLIDER NEEDS THIS
// Silent Collider redirects the game's own raycast at the instant the game
// casts it. What it does not control is what the game does to that shot
// afterwards, and this game widens the shot while the player is moving --
// which is why the reported behaviour was "standing still every bullet
// hits, moving and firing the bullets go wide". The redirect was landing
// correctly in both cases; the movement spread was then applied on top of
// it. Zeroing the weapon component's recoil float is what takes that out,
// so movement stops making a difference.
//
// This is not an alternate aiming path. The aim itself stays
// breakpoint-only with no fallback: this write touches the weapon's
// recoil value, not the aim rotation and not the ray direction, and it
// cannot aim or redirect anything on its own.
//
// The chain and the written value are hook.h's, unchanged:
//     local -> InventoryManager -> Item -> WeaponComponent -> NoRecoil = 0
// Every link is validated before it is followed, so a half-built
// inventory (loading screen, weapon swap, dead player) is skipped rather
// than written through a null.

#include "../other/memory.hpp"
#include "../game/Offsets.h"

#include <cstdint>

namespace weapon {

inline bool plausible_ptr(uint64_t p) { return p && p > 0x10000ULL; }

// Returns true only when the write actually reached the recoil float, so
// a caller can tell "suppressed" from "nothing to suppress yet".
inline bool zero_recoil(uint64_t local) {
    if (!plausible_ptr(local)) return false;
    // Offsets::NoRecoil unset means this build was given no value for it
    // (the offsets come from the licence); writing at local+0 would hit
    // the player object's own header.
    if (!Offsets::InventoryManager || !Offsets::Item ||
        !Offsets::WeaponComponent  || !Offsets::NoRecoil) return false;

    const uint64_t invMgr = rpm<uint64_t>(local + Offsets::InventoryManager);
    if (!plausible_ptr(invMgr)) return false;
    const uint64_t activeItem = rpm<uint64_t>(invMgr + Offsets::Item);
    if (!plausible_ptr(activeItem)) return false;
    const uint64_t wcomp = rpm<uint64_t>(activeItem + Offsets::WeaponComponent);
    if (!plausible_ptr(wcomp)) return false;

    return wpm<float>(wcomp + Offsets::NoRecoil, 0.0f);
}

} // namespace weapon
