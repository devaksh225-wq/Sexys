#pragma once
#include "../other/vector3.h"
#include <cstdint>
#include <chrono>

// hook.h's own bone enum, ported verbatim (same order/names), so the
// skeleton draw code can be an exact port of hook.h's Ln(a,b) chain.
enum { BONE_HEAD = 0, BONE_CHEST, BONE_HIP, BONE_LSH, BONE_RSH,
       BONE_LHAND, BONE_RHAND, BONE_LFOOT, BONE_RFOOT, BONE_COUNT };

// Skull aim point -- a direct port of hook.h's HwbtHeadWorld(), whose own
// header comment states the problem it exists to fix: "Bullet was
// redirecting but missing head -> aim point was wrong node." On this game
// the head transform can resolve at spine level, and in that case no lift
// applied to it is a head shot -- it is a chest shot with extra height.
// hook.h's answer is to cross-check the head against the chest and
// synthesise the skull from the chest when the head is not actually above
// it. Every constant here is hook.h's, not one of mine:
//   head above chest (> +0.12f)  -> head.Y + 0.05f
//   head at spine level          -> chest.Y + 0.38f
//   chest only                   -> chest.Y + 0.38f
//   head only                    -> head.Y  + 0.20f
// hook.h has two further fallbacks after these (its literal 0x6D8 node,
// then PlayerOffsets::ColliderNode()). They are deliberately NOT ported:
// 0x6D8 is a hook.h build literal and the collider node offset is not
// verified for this build, so either would mean reading an unverified
// offset. A target whose head point stays Zero is skipped by the aim
// features instead -- never a wrong-bone shot.
//
// Pure function of the two bone positions: no driver, no globals, so it is
// checkable away from the game (and is checked -- see the host test in the
// commit that introduced it).
inline Vector3 hwbt_skull_aim_point(const Vector3& head, const Vector3& chest) {
    const bool haveHead  = (head  != Vector3::Zero());
    const bool haveChest = (chest != Vector3::Zero());
    Vector3 out = Vector3::Zero();
    if (haveHead && haveChest) {
        if (head.y > chest.y + 0.12f) { out = head;  out.y += 0.05f; }
        else                          { out = chest; out.y += 0.38f; }
    } else if (haveChest)             { out = chest; out.y += 0.38f; }
    else if (haveHead)                { out = head;  out.y += 0.20f; }
    return out;
}

// ESP PlayerData — screen coords + gameplay metadata.
struct PlayerData {
    uint64_t addr;
    Vector3  Head;        // topo do box (screen)
    Vector3  Toe;         // base do box (screen)
    Vector3  headWorld;   // world pos of head (bone::Head), raw bone pivot
    Vector3  spineWorld;  // world pos of spine (bone::Spine) == hook.h's chest
    Vector3  neckWorld;   // world pos of neck (interpolated)
    Vector3  headAimWorld;// skull aim point, hook.h HwbtHeadWorld() (data.cpp)
    bool     isKnocked;
    bool     isVisible; // Existing avatar flag; not line of sight.
    bool     isBot;
    float    distance;
    int      curHP;
    int      maxHP;
    char     name[36];    // player display name (UTF-8, truncated)
    int      weaponType;  // -1 unknown, 0..N weapon-type enum

    // Full skeleton for hook.h's 9-bone chain, screen-space (already
    // World-to-Screen'd, same as Head/Toe above). skelOk[i] is false
    // when that bone's own transform/position read failed this frame
    // (best-effort, non-rejecting -- a missing limb just isn't drawn,
    // same as hook.h's own ok[b] check).
    Vector3  skelBones[BONE_COUNT];
    bool     skelOk[BONE_COUNT];

    PlayerData()
        : addr(0), Head(Vector3::Zero()), Toe(Vector3::Zero()),
          headWorld(Vector3::Zero()), spineWorld(Vector3::Zero()), neckWorld(Vector3::Zero()),
          headAimWorld(Vector3::Zero()),
          isKnocked(false), isVisible(false), isBot(false), distance(0.f), curHP(0), maxHP(200), weaponType(-1)
    {
        name[0] = 0;
        for (int i = 0; i < BONE_COUNT; i++) { skelBones[i] = Vector3::Zero(); skelOk[i] = false; }
    }

    // Aim point for the selected bone, and the ONLY place that mapping
    // lives: head -> headAimWorld, neck -> neckWorld, chest -> spineWorld.
    // Nothing downstream substitutes a different bone afterwards, so what
    // the operator picks is what both the rotation and the raycast
    // redirect aim at.
    //
    // headAimWorld is hook.h's HwbtHeadWorld() result, computed in
    // data.cpp where both bones are read (see the comment there). It is
    // NOT just headWorld plus a constant: an earlier version of this did
    // exactly that (+0.04f) and that is why head shots connected with
    // the body -- on this game the head transform can resolve at spine
    // level, and a small lift on a spine-level point is still the chest.
    // Neck and chest are returned as-is: they are already inside their
    // own volumes and hook.h applies no correction to them either.
    Vector3 getTargetWorld(int targetPos) const {
        switch (targetPos) {
            case 1:  return neckWorld;
            case 2:  return spineWorld;
            default: return headAimWorld;
        }
    }
};
