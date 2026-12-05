#pragma once
#include "../other/vector3.h"
#include <cstdint>
#include <chrono>

// hook.h's own bone enum, ported verbatim (same order/names), so the
// skeleton draw code can be an exact port of hook.h's Ln(a,b) chain.
enum { BONE_HEAD = 0, BONE_CHEST, BONE_HIP, BONE_LSH, BONE_RSH,
       BONE_LHAND, BONE_RHAND, BONE_LFOOT, BONE_RFOOT, BONE_COUNT };

// hook.h's ChestRateRand() -- the same xorshift it uses to split Legit
// shots. Inline, so every caller shares one stream rather than each
// translation unit running its own.
inline uint32_t hwbt_chest_rate_rand() {
    static uint32_t s = 0xDEADBEEFu;
    s ^= s << 13; s ^= s >> 17; s ^= s << 5;
    return s;
}

// ESP PlayerData — screen coords + gameplay metadata.
struct PlayerData {
    uint64_t addr;
    Vector3  Head;        // topo do box (screen)
    Vector3  Toe;         // base do box (screen)
    Vector3  headWorld;   // world pos of head (bone::Head)
    Vector3  feetWorld;   // world pos of feet -- box base, in WORLD space
    Vector3  spineWorld;  // world pos of spine (bone::Spine)
    Vector3  neckWorld;   // world pos of neck (interpolated)
    bool     isKnocked;
    bool     isVisible; // Engine avatar visibility flag; not line of sight.
    // False when Offsets::Avatar_IsVisible was never supplied by the
    // licence. The field above is then read from offset 0 of the avatar
    // object -- the low byte of its header, i.e. nothing to do with
    // visibility -- so anything colouring by it must check this first.
    bool     visibleKnown;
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
    // The same bones in WORLD space. ESP re-projects from these on the
    // render thread with a live view matrix, so boxes and skeletons track
    // the camera at frame rate instead of at the scan rate (which is what
    // made them lag and jump whenever the camera moved). skelBones above
    // stays as the scan thread's own projection for anything that still
    // wants a ready-made screen position.
    Vector3  boneWorld[BONE_COUNT];
    bool     skelOk[BONE_COUNT];

    PlayerData()
        : addr(0), Head(Vector3::Zero()), Toe(Vector3::Zero()),
          headWorld(Vector3::Zero()), feetWorld(Vector3::Zero()), spineWorld(Vector3::Zero()), neckWorld(Vector3::Zero()),
          isKnocked(false), isVisible(false), visibleKnown(false), isBot(false), distance(0.f), curHP(0), maxHP(200), weaponType(-1)
    {
        name[0] = 0;
        for (int i = 0; i < BONE_COUNT; i++) { skelBones[i] = Vector3::Zero(); boneWorld[i] = Vector3::Zero(); skelOk[i] = false; }
    }

    // Aim point for the selected bone. Head carries hook.h's literal
    // +0.04f skull lift (UpdateSilentAimFast uses exactly this): the head
    // bone's pivot sits down at the skull/neck joint, so aiming dead on it
    // resolves against the neck/collar volume and registers as a body hit.
    // Neck and chest are returned as-is -- they are already inside their
    // own volumes and need no correction.
    //
    // 3 (Body) and 4 (Legit) are hook.h's two chestRate modes from
    // SilentAimBone(), added beside the original three:
    //   Body  -> the chest, every shot, no head involved at all.
    //   Legit -> hook.h's own split, ChestRateRand() % 100 < 70 means
    //            body, otherwise head. So 70% of shots land body and
    //            30% land head, rolled fresh per call, which is what
    //            makes the mix per-shot rather than a fixed bias.
    // hook.h falls back to the hip when the chest reads Zero. There is no
    // hip world position in this struct, so a Zero chest is returned as
    // Zero and the caller skips that target -- never a wrong-bone shot,
    // and no unverified hip offset read invented to fill the gap.
    Vector3 getTargetWorld(int targetPos) const {
        switch (targetPos) {
            case 1:  return neckWorld;
            case 2:  return spineWorld;
            case 3:  return spineWorld;
            case 4: {
                if ((hwbt_chest_rate_rand() % 100u) < 70u) return spineWorld;
                Vector3 head = headWorld;
                head.y += 0.04f;
                return head;
            }
            default: {
                Vector3 head = headWorld;
                head.y += 0.04f;
                return head;
            }
        }
    }

    // True for the two modes that must also steer Silent Collider's
    // raycast redirect, not just the Aimbot rotation: picking Body or
    // Legit is a statement about where the bullet lands, and the redirect
    // is what decides that. Head/Neck/Chest leave the redirect alone.
    static bool targetModeDrivesCollider(int targetPos) { return targetPos >= 3; }
};
