#include "Panel.h"

#define IMGUI_DEFINE_MATH_OPERATORS
#include "imgui.h"
#include "imgui_internal.h"
#include "NavLens.h"

// Hardware BT state this UI drives.
#include "../../func/hwbp_aim.hpp"
#include "../../func/misc.hpp"
#include "../cfg.hpp"
#include "../../game/data.hpp"
#include "../../game/Offsets.h"
#include "ix_features.h"

#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#include "stb_image.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <system_error>
#include <vector>

namespace panel {
namespace {

constexpr float kWidth = 1040.f, kHeight = 620.f;
constexpr float kSidebar = 228.f, kContent = 246.f, kRight = 1021.f, kGap = 13.f;
constexpr float kTop = 110.f, kBottom = 599.f;
constexpr ImVec2 kCenter(kWidth / 2.f, kHeight / 2.f);
constexpr float kLens = 1620.f;
constexpr float kCorner = 19.f;

alignas(4) constexpr unsigned char kFontMedium[] = {
#include "assets/FontMedium.inc"
};
alignas(4) constexpr unsigned char kFontBold[] = {
#include "assets/FontBold.inc"
};
constexpr unsigned char kArtworkData[] = {
#include "assets/Artwork.inc"
};

struct Theme {
    const char* name;
    const char* english;
    ImU32 accents[3];
    ImU32 dark;
    ImU32 light;
};

constexpr Theme kThemes[] = {
    {"Verdant", "VERDANT", {IM_COL32(118, 223, 187, 255), IM_COL32(50, 193, 138, 255), IM_COL32(28, 147, 104, 255)},
      IM_COL32(28, 55, 51, 255), IM_COL32(211, 233, 221, 255)},
    {"Frost", "FROST", {IM_COL32(165, 204, 250, 255), IM_COL32(117, 164, 234, 255), IM_COL32(83, 112, 209, 255)},
      IM_COL32(36, 51, 77, 255), IM_COL32(218, 230, 248, 255)},
    {"Rose", "ROSE", {IM_COL32(249, 176, 202, 255), IM_COL32(227, 119, 168, 255), IM_COL32(187, 74, 130, 255)},
      IM_COL32(60, 39, 62, 255), IM_COL32(248, 221, 233, 255)},
};

// Five sections instead of the original three. Labels are English because
// these drive Hardware BT's own functions; kPageNames is the large title
// and kPageEnglish the small caps under it in the rail.
constexpr const char* kPageNames[] = {"Home", "Aim", "ESP", "Misc", "Settings"};
constexpr const char* kPageEnglish[] = {"HOME", "AIM", "ESP", "MISC", "SETTINGS"};
constexpr const char* kPageDescriptions[] = {
    "Session status and what is currently active.",
    "Breakpoint aim engine: target bone, FOV and range.",
    "Overlay visuals, player information and visible check.",
    "Weapon and player exploits.",
    "Config file, appearance, themes and runtime status."};
constexpr int kPageCount = (int)(sizeof(kPageNames) / sizeof(kPageNames[0]));
static_assert(kPageCount == 5);

struct Preferences {
    int theme = 0, accent = 1, fps = 90;
    bool light = false, rain = true, artwork = true, edge = true, shadow = true, avatar = true;
    bool perspective = true, motion = false, clickFx = true;
    int menu = 100, font = 100, opacity = 100, sensitivity = 38;
};

struct Rect {
    ImVec2 a, b;
    Rect(float x, float y, float w, float h) : a(x, y), b(x + w, y + h) {}
    bool Contains(ImVec2 p) const {
        return p.x >= a.x && p.x < b.x && p.y >= a.y && p.y < b.y;
    }
    float Width() const { return b.x - a.x; }
    float Height() const { return b.y - a.y; }
};

struct JellyPull {
    ImVec2 anchor{}, nextAnchor{};
    ImVec2 offset{}, velocity{}, pointerStart{}, startingOffset{};
    bool grabbed = false;

    bool Bent() const { return ImLengthSqr(offset) > .012f; }

    ImVec2 Displacement(ImVec2 point) const {
        const float dx = point.x - anchor.x, dy = point.y - anchor.y;
        const float distSq = dx * dx + dy * dy;
        constexpr float kRadiusSq = 300.f * 300.f;
        if (distSq >= kRadiusSq) return {};
        const float t = 1.f - distSq * (1.f / kRadiusSq);
        return offset * (t * t * t);
    }

    ImVec2 Apply(ImVec2 point) const { return point + Displacement(point); }

    ImVec2 Unbend(ImVec2 point) const {
        if (!Bent()) return point;
        ImVec2 guess = point;
        for (int i = 0; i < 10; ++i) guess = point - Displacement(guess);
        return guess;
    }
};

struct Projection {
    ImVec2 origin;
    float scale = 1.f;
    float cy = 1.f, sy = 0.f, cp = 1.f, sp = 0.f;
    float cr = 1.f, sr = 0.f;
    ImVec2 axes{1.f, 1.f};

    ImVec2 Roll(ImVec2 p) const { return {cr * p.x - sr * p.y, sr * p.x + cr * p.y}; }
    ImVec2 ScreenAxes(ImVec2 p) const { return {p.x * axes.x, p.y * axes.y}; }

    ImVec2 Forward(ImVec2 p, float depth = 0.f) const {
        p = p - kCenter;
        const float x = cy * p.x + sy * depth;
        const float z = -sy * p.x + cy * depth;
        const float y = cp * p.y - sp * z;
        const float d = sp * p.y + cp * z;
        return origin + ScreenAxes(Roll({x, y})) * (scale * kLens / (kLens + d));
    }

    ImVec2 Behind(ImVec2 p, float depth) const {
        // The recording offsets the rear glass toward the receding edge.
        const ImVec2 shear = Roll({-2.35f * sy, 2.f * sp + .14f});
        return Forward(p, depth) + ScreenAxes(shear) * (depth * scale);
    }

    ImVec2 Inverse(ImVec2 p) const {
        const ImVec2 screen = (p - origin) / scale;
        const ImVec2 delta(screen.x / axes.x, screen.y / axes.y);
        const ImVec2 q(cr * delta.x + sr * delta.y, -sr * delta.x + cr * delta.y);
        const float ax = kLens * cy + q.x * cp * sy, ay = -q.x * sp;
        const float bx = kLens * sp * sy + q.y * cp * sy, by = kLens * cp - q.y * sp;
        const float det = ax * by - ay * bx;
        return kCenter + ImVec2((q.x * by - q.y * ay) * kLens / det,
                                (ax * q.y - bx * q.x) * kLens / det);
    }

    void TransformRange(ImDrawVert* verts, int count, const JellyPull& deform) const {
        const bool bent = deform.offset.x != 0.f || deform.offset.y != 0.f;
        auto transform = [&](auto project) {
            if (bent) {
                for (int i = 0; i < count; ++i) verts[i].pos = project(deform.Apply(verts[i].pos));
            } else {
                for (int i = 0; i < count; ++i) verts[i].pos = project(verts[i].pos);
            }
        };
        if (sy == 0.f && sp == 0.f && sr == 0.f) {
            const float sx = scale * axes.x, syScale = scale * axes.y;
            transform([&](ImVec2 p) { return ImVec2(origin.x + (p.x - kCenter.x) * sx, origin.y + (p.y - kCenter.y) * syScale); });
            return;
        }
        const float s = scale * kLens;
        const float m00 = (cr * cy - sr * sp * sy) * axes.x * s;
        const float m01 = (-sr * cp) * axes.x * s;
        const float m10 = (sr * cy + cr * sp * sy) * axes.y * s;
        const float m11 = (cr * cp) * axes.y * s;
        const float dzx = -cp * sy, dzy = sp;
        transform([&](ImVec2 p) {
            const float qx = p.x - kCenter.x, qy = p.y - kCenter.y;
            const float inv = 1.f / (kLens + dzx * qx + dzy * qy);
            return ImVec2(origin.x + (m00 * qx + m01 * qy) * inv, origin.y + (m10 * qx + m11 * qy) * inv);
        });
    }
};

bool EdgeAnchor(ImVec2 point, float band, ImVec2& anchor) {
    constexpr float outer = 13.f;
    if (point.x < -outer || point.x > kWidth + outer || point.y < -outer || point.y > kHeight + outer) return false;
    const ImVec2 safe(std::clamp(point.x, 0.f, kWidth), std::clamp(point.y, 0.f, kHeight));
    if (std::min({safe.x, kWidth - safe.x, safe.y, kHeight - safe.y}) > band) return false;

    const ImVec2 arcCenter(std::clamp(point.x, kCorner, kWidth - kCorner),
                          std::clamp(point.y, kCorner, kHeight - kCorner));
    const ImVec2 outward = point - arcCenter;
    if (ImLengthSqr(outward) > .001f) {
        anchor = arcCenter + outward * (kCorner / std::sqrt(ImLengthSqr(outward)));
    } else {
        anchor = safe;
        const float dx = std::min(safe.x, kWidth - safe.x), dy = std::min(safe.y, kHeight - safe.y);
        if (dx <= dy) anchor.x = safe.x < kWidth * .5f ? 0.f : kWidth;
        else anchor.y = safe.y < kHeight * .5f ? 0.f : kHeight;
    }
    return true;
}

struct Palette {
    ImU32 accent, text, muted, quiet, surface, card, line, track;
};

struct VisualMotion {
    Palette from{}, to{};
    int paletteKey = -1;
    float paletteAge = .28f;
    std::array<float, 3> themes{};
    float light = 0.f, rain = 0.f, art = 0.f, edge = 0.f, shadow = 0.f, avatar = 0.f;
};

struct Atlas {
    ImVec2 uvMin{}, uvMax{};
    bool ready = false;
};

struct Ripple {
    ImVec2 center;
    float age = 1.f;
};

struct RotationDrag {
    ImVec2 start{}, last{}, startAngle{}, pointerSpeed{};
    ImVec2 releaseSpeed{}, glideStart{}, glideEnd{};
    float scale = 1.f;
    float idleSeconds = 0.f;
    float glideDuration = 0.f;
    float glideLeft = 0.f;
};

struct Navigation {
    float position = 2.f;
    float velocity = 0.f;
    bool dragging = false;
    std::array<float, kPageCount> hover{}, press{};
};

struct SceneCache {
    ImVec2 size{}, whiteUv{};
    ImDrawListFlags flags = 0;
    std::unique_ptr<ImDrawList> list;
};

struct NavCacheKey {
    int page = -1;
    float position = 0.f, lensHeight = 0.f, paintFont = 0.f, uiAlpha = 0.f;
    std::array<float, kPageCount> hover{};
    ImU32 accent = 0, muted = 0, text = 0, quiet = 0;
    ImDrawListFlags flags = 0;
    bool operator==(const NavCacheKey& o) const {
        return page == o.page && position == o.position &&
               lensHeight == o.lensHeight && paintFont == o.paintFont &&
               uiAlpha == o.uiAlpha && hover == o.hover &&
               accent == o.accent && muted == o.muted &&
               text == o.text && quiet == o.quiet && flags == o.flags;
    }
};

struct NavCache {
    NavCacheKey key{};
    std::unique_ptr<ImDrawList> list;
};

Preferences prefs;
JellyPull jelly;
RotationDrag rotation;
Navigation navigation;
std::unique_ptr<ImDrawList> navGlyphs;
SceneCache sceneCache;
NavCache navCache;
Palette colors{};
VisualMotion visualMotion;
Atlas art{};
// Common phone/desktop pixel heights get native glyph bitmaps, not 3 widely spaced scaled textures.
// Trimmed from the original 20+37 faces to 8+10. The original baked a face
// for nearly every pixel size so no label is ever scaled; that cost a
// 2048x1844 atlas (14.4 MB of GPU memory). These 18 keep the sizes the
// layout actually asks for most and let the rest scale from the nearest,
// which measures 2048x1082 (8.45 MB) -- 6 MB back for a difference only
// visible on a few in-between sizes.
constexpr std::array kBodyBake{10,13,16,19,20,24,29,38};
constexpr std::array kDisplayBake{14,19,24,29,33,36,41,48,58,76};
std::array<ImFont*, kBodyBake.size()> bodyFonts{};
std::array<ImFont*, kDisplayBake.size()> displayFonts{};
constexpr size_t kBodyFallback = 4, kDisplayFallback = 5;  // 20px / 36px full character sets
static_assert(kBodyBake[kBodyFallback] == 20 && kDisplayBake[kDisplayFallback] == 36);
struct {
    float density = 1.f;
    ImVec2 origin{}, scale{1.f, 1.f};
    bool snap = false;
} textGrid;
ImDrawList* dl = nullptr;
std::filesystem::path configPath;
std::array<Ripple, 5> ripples;
size_t nextRipple = 0;
int page = 2;
bool menuOpen = true;
bool exitRequested = false;
bool pointerConsumed = false, tilting = false;
bool motionAvailable = false;
ImGuiID held = 0;
ImVec2 localMouse{}, motionValue{}, tilt{}, tiltVelocity{};
// One playhead for both directions, including the wave after the orb has left the viewport.
constexpr float kTransitionSeconds = .82f, kGatherEnd = .37f, kLaunch = .45f, kImpact = .67f;
float reveal = 1.f, pageAge = 1.f, clockTime = 0.f, toastUntil = 0.f, toastReveal = 0.f;
float paintMenu = 100.f, paintFont = 100.f, paintOpacity = 100.f;
float uiAlpha = 1.f;
std::string toast;

float Mix(float a, float b, float t) { return a + (b - a) * t; }
float Ease(float a, float b, float speed, float dt) { return a == b ? b : Mix(a, b, 1.f - std::exp(-speed * dt)); }
float Smooth(float low, float high, float n) {
    const float t = std::clamp((n - low) / (high - low), 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}
bool PanelInteractive() { return menuOpen && reveal == 1.f; }
void StepTilt(float& angle, float& velocity, float target, float frequency, float dt) {
    const float offset = angle - target;
    const float tangent = velocity + frequency * offset;
    const float decay = std::exp(-frequency * dt);
    angle = target + (offset + tangent * dt) * decay;
    velocity = (velocity - frequency * tangent * dt) * decay;
}

ImVec2 LimitRotation(ImVec2 angle) {
    return {std::clamp(angle.x, -1.12f, 1.12f), std::clamp(angle.y, -.64f, .64f)};
}

float SoftenAngle(float angle, float knee, float maximum) {
    const float distance = std::abs(angle) - knee;
    if (distance <= 0.f) return angle;
    const float room = maximum - knee;
    return std::copysign(knee - room * std::expm1(-distance / room), angle);
}

ImVec2 MotionTilt() {
    return prefs.perspective && prefs.motion && motionAvailable ?
        motionValue * (.16f + prefs.sensitivity * .005f) : ImVec2();
}

ImVec2 AngularPointer(ImVec2 movement) { return {movement.x, -movement.y * .84f}; }

void TrackPointerSpeed(ImVec2 pointer, float seconds, bool down) {
    const float sampleTime = std::clamp(seconds, .001f, .10f);
    const ImVec2 delta = (pointer - rotation.last) / rotation.scale;
    if (ImLengthSqr(delta) < .10f * .10f) {
        if (down) {
            rotation.idleSeconds += sampleTime;
            rotation.pointerSpeed *= std::exp(-28.f * sampleTime);
        }
        return;
    }
    const float elapsed = sampleTime + std::min(rotation.idleSeconds, .045f);
    ImVec2 speed = delta / elapsed;
    rotation.last = pointer;
    rotation.idleSeconds = 0.f;
    const float length = std::sqrt(ImLengthSqr(speed));
    if (length > 2800.f) speed *= 2800.f / length;
    rotation.pointerSpeed = ImLerp(rotation.pointerSpeed, speed, 1.f - std::exp(-28.f * sampleTime));
    rotation.releaseSpeed = ImLerp(speed, rotation.pointerSpeed, .35f);
}

void StartGlide(float gain) {
    // UP often repeats the last coordinate, so keep the last recent moving sample.
    const float freshness = 1.f - std::clamp((rotation.idleSeconds - .025f) / .070f, 0.f, 1.f);
    const ImVec2 speed = rotation.releaseSpeed * freshness;
    const float strength = std::clamp((std::sqrt(ImLengthSqr(speed)) - 145.f) / 940.f, 0.f, 1.f);
    if (strength <= .025f) return;
    const float duration = Mix(.145f, .275f, strength);
    const ImVec2 distance = AngularPointer(speed) * (gain * duration * Mix(.37f, .54f, strength));
    rotation.glideStart = tilt;
    rotation.glideEnd = LimitRotation(tilt +
        ImVec2(std::clamp(distance.x, -.39f, .39f), std::clamp(distance.y, -.27f, .27f)));
    rotation.glideLeft = rotation.glideDuration = duration;
}

void CancelPointerCapture() {
    held = 0;
    if (tilting) tiltVelocity = {};
    navigation.dragging = jelly.grabbed = tilting = false;
}

void StepRotation(ImVec2 pointer, bool down, bool released, float sampleTime, float dt) {
    const ImVec2 rest = MotionTilt();
    const bool canRotate = prefs.perspective && menuOpen;
    const float gain = Mix(.00135f, .0069f, prefs.sensitivity / 100.f);
    ImVec2 target = rest;

    if (tilting && canRotate && (down || released)) {
        TrackPointerSpeed(pointer, sampleTime, down);
        if (down) {
            const ImVec2 angularSpeed = AngularPointer(rotation.pointerSpeed) * gain;
            const float motion = std::clamp((std::sqrt(ImLengthSqr(rotation.pointerSpeed)) - 90.f) / 1050.f, 0.f, 1.f);
            const ImVec2 displacement = AngularPointer((pointer - rotation.start) / rotation.scale) * gain;
            const ImVec2 lead = angularSpeed * Mix(.025f, .155f, motion);
            target = rotation.startAngle + rest + displacement +
                ImVec2(std::clamp(lead.x, -.45f, .45f), std::clamp(lead.y, -.29f, .29f));
            // Leave angular room for a flick released after a strong drag.
            target = {SoftenAngle(target.x, .66f, .90f), SoftenAngle(target.y, .32f, .48f)};
        } else {
            StartGlide(gain);
        }
    }

    if (!canRotate || ImGui::GetIO().AppFocusLost) {
        if (tilting || rotation.glideLeft > 0.f) tiltVelocity = {};
        rotation.glideLeft = 0.f;
    }
    tilting = tilting && canRotate && down;
    if (!tilting && rotation.glideLeft > 0.f) {
        const float coast = std::min(dt, rotation.glideLeft);
        rotation.glideLeft -= coast;
        dt -= coast;
        const float remaining = rotation.glideLeft / rotation.glideDuration;
        tilt = ImLerp(rotation.glideStart, rotation.glideEnd, 1.f - remaining * remaining);
        tiltVelocity = (rotation.glideEnd - rotation.glideStart) * (2.f * remaining / rotation.glideDuration);
    }

    const ImVec2 boundedTarget = LimitRotation(target);
    const float tracking = tilting ? 43.f : 12.5f;
    StepTilt(tilt.x, tiltVelocity.x, boundedTarget.x, tracking, dt);
    StepTilt(tilt.y, tiltVelocity.y, boundedTarget.y, tracking, dt);
    const ImVec2 bounded = LimitRotation(tilt);
    if (bounded.x != tilt.x && tiltVelocity.x * tilt.x > 0.f) tiltVelocity.x = 0.f;
    if (bounded.y != tilt.y && tiltVelocity.y * tilt.y > 0.f) tiltVelocity.y = 0.f;
    tilt = bounded;
}

void Rebound(ImVec2& offset, ImVec2& velocity, float dt) {
    constexpr float damping = 5.4f, frequency = 16.f;
    const float sine = std::sin(frequency * dt), cosine = std::cos(frequency * dt);
    const float decay = std::exp(-damping * dt);
    const ImVec2 start = offset;
    offset = (start * cosine + (velocity + start * damping) * (sine / frequency)) * decay;
    velocity = (velocity * cosine - (velocity * damping + start * (damping * damping + frequency * frequency)) *
        (sine / frequency)) * decay;
}

void StepJelly(const Projection& project, ImVec2 pointer, float dt) {
    if (jelly.grabbed) {
        jelly.anchor.x = Ease(jelly.anchor.x, jelly.nextAnchor.x, 30.f, dt);
        jelly.anchor.y = Ease(jelly.anchor.y, jelly.nextAnchor.y, 30.f, dt);
        const ImVec2 travel = project.Inverse(pointer) - project.Inverse(jelly.pointerStart);
        const float distance = std::sqrt(ImLengthSqr(travel));
        constexpr float pullLimit = 110.f;
        const float ratio = distance > 1.f && std::isfinite(distance) ? (pullLimit / distance) * std::tanh(distance / pullLimit) : 0.f;
        ImVec2 target = jelly.startingOffset;
        if (ratio > 0.f) target += travel * ratio;
        const float length = std::sqrt(ImLengthSqr(target));
        if (length > pullLimit) target *= pullLimit / length;
        StepTilt(jelly.offset.x, jelly.velocity.x, target.x, 31.f, dt);
        StepTilt(jelly.offset.y, jelly.velocity.y, target.y, 31.f, dt);
    } else {
        Rebound(jelly.offset, jelly.velocity, dt);
        if (ImLengthSqr(jelly.offset) < .012f && ImLengthSqr(jelly.velocity) < 1.2f) {
            jelly.offset = jelly.velocity = {};
        }
    }
}
ImU32 Alpha(ImU32 c, float a) {
    const auto alpha = static_cast<unsigned>(std::clamp(a, 0.f, 1.f) * static_cast<float>(c >> 24));
    return (c & 0xffffffu) | (alpha << 24);
}
ImU32 Blend(ImU32 a, ImU32 b, float t) {
    if (t <= 0.f || a == b) return a;
    if (t >= 1.f) return b;
    ImU32 out = 0;
    for (unsigned shift = 0; shift < 32; shift += 8) {
        const float low = static_cast<float>((a >> shift) & 255u);
        const float high = static_cast<float>((b >> shift) & 255u);
        out |= static_cast<ImU32>(low + (high - low) * t + .5f) << shift;
    }
    return out;
}
ImU32 Ink(ImU32 c, float a = 1.f) { return Alpha(c, a * uiAlpha); }

bool NeedsMesh(Rect r) {
    if (!jelly.Bent() || std::max(r.Width(), r.Height()) < 70.f) return false;
    const ImVec2 nearest(std::clamp(jelly.anchor.x, r.a.x, r.b.x), std::clamp(jelly.anchor.y, r.a.y, r.b.y));
    return ImLengthSqr(jelly.Displacement(nearest)) > .012f;
}

// Large fills and portraits need interior vertices so their edges bend with the rim.
template<class Vertex>
void MeshRect(Rect r, ImVec2 rounding, ImDrawFlags corners, Vertex vertex) {
    const float height = r.Height();
    const float rx = std::clamp(rounding.x, 0.f, std::max(0.f, r.Width() * .5f - .15f));
    const float ry = std::clamp(rounding.y, 0.f, std::max(0.f, height * .5f - .15f));
    const int cap = ry > .1f ? 5 : 0;
    const int columns = std::max(1, static_cast<int>(std::ceil(r.Width() / 25.f)));
    const int middle = std::max(1, static_cast<int>(std::ceil((height - 2.f * ry) / 23.f)));
    const int rows = middle + 2 * cap;
    const int stride = columns + 1;
    dl->PrimReserve(6 * rows * columns, (rows + 1) * stride);
    const auto first = dl->_VtxCurrentIdx;
    for (int row = 0; row < rows; ++row) {
        for (int col = 0; col < columns; ++col) {
            const unsigned int i = first + row * stride + col;
            dl->PrimWriteIdx(static_cast<ImDrawIdx>(i));
            dl->PrimWriteIdx(static_cast<ImDrawIdx>(i + 1));
            dl->PrimWriteIdx(static_cast<ImDrawIdx>(i + stride + 1));
            dl->PrimWriteIdx(static_cast<ImDrawIdx>(i));
            dl->PrimWriteIdx(static_cast<ImDrawIdx>(i + stride + 1));
            dl->PrimWriteIdx(static_cast<ImDrawIdx>(i + stride));
        }
    }
    for (int row = 0; row <= rows; ++row) {
        float y, inset = 0.f;
        ImDrawFlags left = 0, right = 0;
        if (row < cap) {
            const float a = row * (IM_PI * .5f) / cap;
            y = ry * (1.f - std::cos(a));
            inset = rx * (1.f - std::sin(a));
            left = ImDrawFlags_RoundCornersTopLeft;
            right = ImDrawFlags_RoundCornersTopRight;
        } else if (row > cap + middle) {
            const float a = (rows - row) * (IM_PI * .5f) / cap;
            y = height - ry * (1.f - std::cos(a));
            inset = rx * (1.f - std::sin(a));
            left = ImDrawFlags_RoundCornersBottomLeft;
            right = ImDrawFlags_RoundCornersBottomRight;
        } else {
            y = ry + (height - 2.f * ry) * static_cast<float>(row - cap) / middle;
        }
        const float start = r.a.x + ((corners & left) ? inset : 0.f);
        const float end = r.b.x - ((corners & right) ? inset : 0.f);
        for (int col = 0; col <= columns; ++col) {
            const ImDrawVert v = vertex(ImVec2(Mix(start, end, static_cast<float>(col) / columns), r.a.y + y));
            dl->PrimWriteVtx(v.pos, v.uv, v.col);
        }
    }
}

template<class Vertex>
void MeshRect(Rect r, float radius, ImDrawFlags corners, Vertex vertex) {
    MeshRect(r, ImVec2(radius, radius), corners, vertex);
}

template<class Point>
void RoundedOutline(Rect r, ImVec2 radius, bool dense, Point point) {
    constexpr int arcSteps = 7;
    const ImVec2 c[] = {{r.b.x - radius.x, r.a.y + radius.y}, {r.b.x - radius.x, r.b.y - radius.y},
        {r.a.x + radius.x, r.b.y - radius.y}, {r.a.x + radius.x, r.a.y + radius.y}};
    constexpr ImVec2 normal[] = {{1, 0}, {0, 1}, {-1, 0}, {0, -1}};
    for (int corner = 0; corner < 4; ++corner) {
        for (int step = 0; step <= arcSteps; ++step) {
            const float angle = (corner - 1 + static_cast<float>(step) / arcSteps) * (IM_PI * .5f);
            point(c[corner], ImVec2(std::cos(angle), std::sin(angle)));
        }
        if (dense) {
            const ImVec2 next = c[(corner + 1) % 4];
            const int steps = static_cast<int>(std::ceil(std::sqrt(ImLengthSqr(next - c[corner])) / 23.f));
            for (int step = 1; step < steps; ++step) {
                point(ImLerp(c[corner], next, static_cast<float>(step) / steps), normal[corner]);
            }
        }
    }
}

template<class Point>
void RoundedOutline(Rect r, float radius, bool dense, Point point) {
    RoundedOutline(r, ImVec2(radius, radius), dense, point);
}
Palette MakePalette() {
    const Theme& theme = kThemes[prefs.theme];
    const ImU32 accent = theme.accents[prefs.accent];
    if (prefs.light) {
        return {Blend(accent, theme.dark, .35f), IM_COL32(24, 39, 43, 255), IM_COL32(61, 79, 86, 255),
                IM_COL32(57, 76, 83, 255), Blend(theme.light, IM_COL32_WHITE, .23f),
                Alpha(IM_COL32_WHITE, .48f), Alpha(theme.dark, .20f), Alpha(theme.dark, .17f)};
    }
    return {accent, IM_COL32(237, 245, 248, 255), IM_COL32(172, 187, 201, 255),
            IM_COL32(169, 186, 200, 255), Blend(theme.dark, IM_COL32(24, 28, 43, 255), .49f),
            Alpha(Blend(theme.dark, IM_COL32(62, 66, 84, 255), .36f), .69f),
            Alpha(theme.accents[0], .20f), Alpha(IM_COL32(176, 201, 216, 255), .22f)};
}

void UpdateVisualMotion(float dt, bool reset = false) {
    auto& visual = visualMotion;
    const int key = (prefs.theme * 3 + prefs.accent) * 2 + prefs.light;
    if (reset || visual.paletteKey != key) {
        visual.from = colors;
        visual.to = MakePalette();
        visual.paletteAge = reset ? .28f : 0.f;
        visual.paletteKey = key;
    }
    visual.paletteAge = std::min(.28f, visual.paletteAge + dt);
    const float t = Smooth(0.f, .28f, visual.paletteAge);
    const Palette& a = visual.from;
    const Palette& b = visual.to;
    colors = {Blend(a.accent, b.accent, t), Blend(a.text, b.text, t), Blend(a.muted, b.muted, t),
        Blend(a.quiet, b.quiet, t), Blend(a.surface, b.surface, t), Blend(a.card, b.card, t),
        Blend(a.line, b.line, t), Blend(a.track, b.track, t)};
    const auto fade = [&](float& current, bool end, float rate) {
        const float target = end ? 1.f : 0.f;
        current = reset ? target : Ease(current, target, rate, dt);
        if (std::abs(current - target) < .001f) current = target;
    };
    for (int i = 0; i < 3; ++i) fade(visual.themes[i], i == prefs.theme, 13.f);
    fade(visual.light, prefs.light, 13.f);
    fade(visual.rain, prefs.rain, 11.f);
    fade(visual.art, prefs.artwork, 13.f);
    fade(visual.edge, prefs.edge, 17.f);
    fade(visual.shadow, prefs.shadow, 15.f);
    fade(visual.avatar, prefs.avatar, 16.f);
}

ImU32 BlendThemes(ImU32 a, ImU32 b, ImU32 c) {
    const auto& w = visualMotion.themes;
    const float combined = w[0] + w[1];
    return Blend(Blend(a, b, combined > .001f ? w[1] / combined : 0.f), c, w[2]);
}

ImU32 ThemeTint(ImU32 Theme::*field) {
    return BlendThemes(kThemes[0].*field, kThemes[1].*field, kThemes[2].*field);
}

void LoadArtwork() {
    int width = 0, height = 0, components = 0;
    unsigned char* pixels = stbi_load_from_memory(kArtworkData, sizeof(kArtworkData), &width, &height, &components, 4);
    if (!pixels) return;
    ImFontAtlas* atlas = ImGui::GetIO().Fonts;
    const int slot = atlas->AddCustomRectRegular(width, height);
    unsigned char* atlasPixels = nullptr;
    int atlasWidth = 0, atlasHeight = 0;
    atlas->GetTexDataAsRGBA32(&atlasPixels, &atlasWidth, &atlasHeight);
    if (const ImFontAtlasCustomRect* rect = atlas->GetCustomRectByIndex(slot); atlasPixels && rect->IsPacked()) {
        for (int y = 0; y < height; ++y) {
            std::memcpy(atlasPixels + 4 * ((rect->Y + y) * atlasWidth + rect->X), pixels + 4 * y * width, 4 * width);
        }
        atlas->CalcCustomRectUV(rect, &art.uvMin, &art.uvMax);
        art.ready = true;
    }
    stbi_image_free(pixels);
}

void CropArtwork(Rect rect, int index, float radius, int mode, float opacity = 1.f) {
    if (!art.ready) {
        dl->AddRectFilled(rect.a, rect.b, Ink(kThemes[index].dark, opacity), radius);
        return;
    }
    constexpr ImVec2 origins[] = {{.01f, .10f}, {.36f, .17f}, {.01f, .13f}};
    constexpr ImVec2 ends[] = {{.99f, .40f}, {.82f, .40f}, {.99f, .423f}};
    const ImVec2 tintMin((index + origins[mode].x) / 3.f, origins[mode].y);
    const ImVec2 tintMax((index + ends[mode].x) / 3.f, ends[mode].y);
    const ImVec2 uvMin = ImLerp(art.uvMin, art.uvMax, tintMin), uvMax = ImLerp(art.uvMin, art.uvMax, tintMax);
    const ImU32 tint = Ink(IM_COL32_WHITE, opacity);
    if (NeedsMesh(rect)) {
        MeshRect(rect, radius, ImDrawFlags_RoundCornersAll, [&](ImVec2 p) {
            const ImVec2 uv((p.x - rect.a.x) / rect.Width(), (p.y - rect.a.y) / rect.Height());
            return ImDrawVert{p, ImLerp(uvMin, uvMax, uv), tint};
        });
    } else {
        dl->AddImageRounded(ImGui::GetIO().Fonts->TexID, rect.a, rect.b, uvMin, uvMax, tint, radius);
    }
}

void ThemeArtwork(Rect rect, float radius, int mode, float opacity = 1.f) {
    const float saved = uiAlpha;
    const float total = std::clamp(opacity * saved, 0.f, 1.f);
    if (total <= .002f) return;
    uiAlpha = 1.f;
    float cumulative = 0.f;
    for (int i = 0; i < 3; ++i) {
        const float amount = visualMotion.themes[i] * total;
        cumulative += amount;
        if (amount > .001f) CropArtwork(rect, i, radius, mode, amount / std::max(.001f, 1.f - total + cumulative));
    }
    uiAlpha = saved;
}

void Fill(Rect r, ImU32 c, float radius = 0.f, ImDrawFlags corners = ImDrawFlags_RoundCornersAll) {
    const ImU32 ink = Ink(c);
    if (!(ink & IM_COL32_A_MASK) || r.Width() <= 0.f || r.Height() <= 0.f) return;
    if (NeedsMesh(r)) {
        const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
        MeshRect(r, radius, corners, [&](ImVec2 p) { return ImDrawVert{p, uv, ink}; });
    } else {
        dl->AddRectFilled(r.a, r.b, ink, radius, corners);
    }
}
void Stroke(Rect r, ImU32 c, float radius = 0.f, float thickness = 1.f) {
    if (radius > 0.f && NeedsMesh(r)) {
        radius = std::min(radius, std::min(r.Width(), r.Height()) * .5f - .15f);
        RoundedOutline(r, radius, true, [&](ImVec2 p, ImVec2 n) { dl->PathLineTo(p + n * radius); });
        dl->PathStroke(Ink(c), ImDrawFlags_Closed, thickness);
    } else {
        dl->AddRect(r.a, r.b, Ink(c), radius, 0, thickness);
    }
}
void Line(ImVec2 a, ImVec2 b, ImU32 c, float t = 1.f) {
    if (jelly.Bent() && ImLengthSqr(b - a) > 70.f * 70.f) {
        const int segments = static_cast<int>(std::ceil(std::sqrt(ImLengthSqr(b - a)) / 23.f));
        for (int i = 0; i <= segments; ++i) dl->PathLineTo(ImLerp(a, b, static_cast<float>(i) / segments));
        dl->PathStroke(Ink(c), 0, t);
    } else {
        dl->AddLine(a, b, Ink(c), t);
    }
}
template<int N>
const std::array<ImVec2, N>& UnitCircle() {
    static const auto table = [] {
        std::array<ImVec2, N> pts;
        constexpr float aMax = (IM_PI * 2.f) * static_cast<float>(N - 1) / static_cast<float>(N);
        for (int i = 0; i < N; ++i) {
            const float a = (static_cast<float>(i) / static_cast<float>(N - 1)) * aMax;
            pts[i] = {std::cos(a), std::sin(a)};
        }
        return pts;
    }();
    return table;
}
template<int N>
void EllipseFilled(ImVec2 center, float rx, float ry, ImU32 col) {
    if (!(col & IM_COL32_A_MASK)) return;
    const auto& u = UnitCircle<N>();
    dl->_Path.reserve(dl->_Path.Size + N);
    for (int i = 0; i < N; ++i) dl->_Path.push_back({center.x + u[i].x * rx, center.y + u[i].y * ry});
    dl->PathFillConvex(col);
}
template<int N>
void EllipseStroke(ImVec2 center, float rx, float ry, ImU32 col, float thickness = 1.f) {
    if (!(col & IM_COL32_A_MASK)) return;
    const auto& u = UnitCircle<N>();
    dl->_Path.reserve(dl->_Path.Size + N);
    for (int i = 0; i < N; ++i) dl->_Path.push_back({center.x + u[i].x * rx, center.y + u[i].y * ry});
    dl->PathStroke(col, ImDrawFlags_Closed, thickness);
}
template<int N>
void CircleFilled(ImVec2 pos, float radius, ImU32 col) {
    if (radius >= .5f) EllipseFilled<N>(pos, radius, radius, col);
}
void Dot(ImVec2 pos, float radius, ImU32 c) { CircleFilled<24>(pos, radius, Ink(c)); }

void SetTextProjection(const Projection& project) {
    const ImVec2 fb = ImGui::GetIO().DisplayFramebufferScale;
    textGrid.scale = {project.scale * fb.x, project.scale * fb.y};
    textGrid.origin = {project.origin.x * fb.x, project.origin.y * fb.y};
    textGrid.density = std::max(.01f, textGrid.scale.y);
    // Pixel alignment is for the settled front face, never for a moving or deformed surface.
    textGrid.snap = reveal == 1.f && pageAge >= .16f && std::abs(project.sy) < .00001f && std::abs(project.sp) < .00001f &&
        jelly.offset.x == 0.f && jelly.offset.y == 0.f &&
        std::abs(paintMenu - prefs.menu) < .01f && std::abs(paintFont - prefs.font) < .01f &&
        textGrid.scale.x > 0.f && textGrid.scale.y > 0.f;
}

float TextSize(float size) {
    // Give captions a little more ink in the smaller panel without enlarging headings or controls.
    const float captionLift = std::clamp((16.f - size) * .32f, 0.f, 2.f);
    return (size + captionLift) * paintFont / 100.f;
}
struct GlyphFace { ImFont* font; float pixels; };

template<size_t N>
GlyphFace NearestFace(const std::array<int, N>& sizes, const std::array<ImFont*, N>& fonts, float target) {
    auto upper = std::lower_bound(sizes.begin(), sizes.end(), target);
    size_t i = upper == sizes.end() ? N - 1 : static_cast<size_t>(upper - sizes.begin());
    if (i && target - sizes[i - 1] < sizes[i] - target) --i;
    return {fonts[i], static_cast<float>(sizes[i])};
}

GlyphFace BaseFace(float px) {
    return px >= 19.f ? GlyphFace{displayFonts[kDisplayFallback], 36.f} : GlyphFace{bodyFonts[kBodyFallback], 20.f};
}

float TextWidth(float px, const char* s) { return BaseFace(px).font->CalcTextSizeA(TextSize(px), FLT_MAX, 0.f, s).x; }

void TextRun(ImVec2 p, float px, ImU32 c, const char* s, float tracking = 0.f, float zoom = 1.f) {
    const ImU32 ink = Ink(c);
    if (!(ink & IM_COL32_A_MASK)) return;
    const float logical = TextSize(px) * zoom;
    const float target = logical * textGrid.density;
    const GlyphFace primary = px >= 19.f ? NearestFace(kDisplayBake, displayFonts, target) :
                                          NearestFace(kBodyBake, bodyFonts, target);
    const GlyphFace base = BaseFace(px);
    const float metricScale = logical / base.font->FontSize;
    // Physical pen positions come from the same unrounded advances at every density.
    // Align the baseline once. Bearings come from the rasterizer relative to that baseline.
    const ImVec2 screen = textGrid.origin + (p - kCenter) * textGrid.scale;
    const float baseline = std::round(screen.y + base.font->Ascent * metricScale * textGrid.scale.y);
    const auto* atlas = ImGui::GetIO().Fonts;
    float advance = 0.f;
    while (*s) {
        unsigned codepoint = 0;
        s += ImTextCharFromUtf8(&codepoint, s, nullptr);
        const auto ch = static_cast<ImWchar>(codepoint);
        GlyphFace face = primary;
        const ImFontGlyph* g = face.font->FindGlyphNoFallback(ch);
        if (!g) { face = base; g = face.font->FindGlyph(ch); }
        if (!g) continue;
        if (g->Visible) {
            const float localScale = logical / face.font->FontSize;
            ImVec2 a(p.x + advance + g->X0 * localScale, p.y + g->Y0 * localScale);
            ImVec2 extent((g->X1 - g->X0) * localScale, (g->Y1 - g->Y0) * localScale);
            if (textGrid.snap) {
                ImVec2 topLeft;
                if (std::abs(face.pixels - target) <= std::max(.75f, .08f * target)) {
                    const float bakeScale = face.pixels / face.font->FontSize;
                    topLeft = {std::round(screen.x + advance * textGrid.scale.x) + std::round(g->X0 * bakeScale),
                               baseline + std::round((g->Y0 - face.font->Ascent) * bakeScale)};
                    // At rest both dimensions are integral texels, not just an integer top-left.
                    extent = ImVec2(std::round((g->U1 - g->U0) * atlas->TexWidth),
                                    std::round((g->V1 - g->V0) * atlas->TexHeight)) / textGrid.scale;
                } else {
                    // Outside the supported pixel bank (tiny windows, extreme zoom), preserve proportions.
                    topLeft = textGrid.origin + (a - kCenter) * textGrid.scale;
                    topLeft = {std::round(topLeft.x), std::round(topLeft.y)};
                }
                a = kCenter + (topLeft - textGrid.origin) / textGrid.scale;
            }
            dl->PrimReserve(6, 4);
            dl->PrimRectUV(a, a + extent, {g->U0, g->V0}, {g->U1, g->V1}, ink);
        }
        advance += base.font->GetCharAdvance(ch) * metricScale + tracking * zoom;
    }
}
void Text(ImVec2 p, float px, ImU32 c, const char* s) { TextRun(p, px, c, s); }
void Right(float x, float y, float px, ImU32 c, const char* s) { Text({x - TextWidth(px, s), y}, px, c, s); }
void Center(Rect r, float px, ImU32 c, const char* s) {
    Text({(r.a.x + r.b.x - TextWidth(px, s)) * .5f, (r.a.y + r.b.y - TextSize(px)) * .5f}, px, c, s);
}
void SmallCaps(ImVec2 p, const char* s, ImU32 c, float px = 10.f) { TextRun(p, px, c, s, 1.65f); }

float ControlTween(ImGuiID id, const char* channel, float target, float initial, float rate) {
    ImGuiStorage* storage = ImGui::GetStateStorage();
    float* slot = storage->GetFloatRef(ImHashStr(channel, 0, id), initial);
    if (*slot == target) return target;
    const float value = Ease(*slot, target, rate, std::min(.05f, ImGui::GetIO().DeltaTime));
    const float settled = std::abs(value - target) < .001f ? target : value;
    *slot = settled;
    return settled;
}

struct ControlMotion {
    ImGuiID id;
    bool captured, clicked;
    float hover, down;
};

ControlMotion Interact(const char* name, Rect r) {
    const ImGuiID id = ImHashStr(name);
    const bool hover = PanelInteractive() && r.Contains(localMouse) && !tilting && !jelly.grabbed && !navigation.dragging;
    if (hover) {
        if (!(ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_IsTouchScreen)) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        if (!pointerConsumed && ImGui::IsMouseClicked(0)) {
            held = id;
            pointerConsumed = true;
        }
    }
    const bool captured = held == id;
    const bool released = captured && ImGui::IsMouseReleased(0);
    const bool clicked = released && hover;
    if (released) held = 0;
    if (clicked && prefs.clickFx) {
        ripples[nextRipple] = {localMouse, 0.f};
        nextRipple = (nextRipple + 1) % ripples.size();
    }
    const bool pressed = captured && ImGui::IsMouseDown(0);
    return {id, captured, clicked, ControlTween(id, "hover", hover ? 1.f : 0.f, 0.f, 17.f),
        std::max(clicked ? .31f : 0.f, ControlTween(id, "press", pressed ? 1.f : 0.f, 0.f, pressed ? 31.f : 18.f))};
}

Rect PressedRect(Rect r, ControlMotion motion) {
    const float scale = 1.f - .04f * motion.down;
    const ImVec2 middle = (r.a + r.b) * .5f + ImVec2(0.f, .9f * motion.down - .6f * motion.hover);
    const ImVec2 half = (r.b - r.a) * (.5f * scale);
    return Rect(middle.x - half.x, middle.y - half.y, half.x * 2.f, half.y * 2.f);
}

void Notify(const char* message) {
    toast = message;
    toastUntil = clockTime + 2.15f;
    toastReveal = 0.f;
}

void SelectTheme(int index) {
    if (prefs.theme == index) return;
    prefs.theme = index;
    char message[96];
    std::snprintf(message, sizeof(message), "Theme: %s", kThemes[index].name);
    Notify(message);
}

void SelectPage(int index) {
    if (page == index) return;
    page = index;
    pageAge = 0.f;
}

std::FILE* OpenConfig(const std::filesystem::path& path, bool write) {
#ifdef _WIN32
    return _wfopen(path.c_str(), write ? L"wb" : L"rb");
#else
    return std::fopen(path.c_str(), write ? "wb" : "rb");
#endif
}

void Save() {
    if (configPath.empty()) { Notify("Config directory unavailable"); return; }
    std::error_code error;
    std::filesystem::create_directories(configPath.parent_path(), error);
    auto temp = configPath;
    temp += ".tmp";
    std::FILE* file = OpenConfig(temp, true);
    bool written = false;
    if (file) {
        const int count = std::fprintf(file, "LUMEN 1\n%d %d %d\n%d %d %d %d %d %d %d %d %d\n%d %d %d %d\n",
            prefs.theme, prefs.accent, prefs.fps, prefs.light, prefs.rain, prefs.artwork, prefs.edge, prefs.shadow,
            prefs.avatar, prefs.perspective, prefs.motion, prefs.clickFx, prefs.menu, prefs.font, prefs.opacity, prefs.sensitivity);
        written = std::fclose(file) == 0 && count > 0;
    }
    if (written && !error) std::filesystem::rename(temp, configPath, error);
    Notify(written && !error ? "Config saved" : "Config save failed");
}

bool ReadConfig() {
    if (configPath.empty()) return false;
    std::FILE* file = OpenConfig(configPath, false);
    if (!file) return false;
    char buffer[512];
    const size_t count = std::fread(buffer, 1, sizeof(buffer), file);
    const bool complete = std::feof(file) != 0 && std::ferror(file) == 0;
    std::fclose(file);
    std::string_view data(buffer, count);
    if (!complete || data.compare(0, 8, "LUMEN 1\n") != 0) return false;
    data.remove_prefix(8);

    int fields[16]{};
    constexpr int minimum[] = {0, 0, 30, 0, 0, 0, 0, 0, 0, 0, 0, 0, 65, 85, 35, 0};
    constexpr int maximum[] = {2, 2, 120, 1, 1, 1, 1, 1, 1, 1, 1, 1, 115, 125, 100, 100};
    for (size_t i = 0; i < std::size(fields); ++i) {
        const size_t start = data.find_first_not_of(" \t\r\n");
        if (start == std::string_view::npos) return false;
        data.remove_prefix(start);
        const size_t separator = data.find_first_of(" \t\r\n");
        const auto token = data.substr(0, separator);
        const auto [end, error] = std::from_chars(token.data(), token.data() + token.size(), fields[i]);
        if (error != std::errc() || end != token.data() + token.size() || fields[i] < minimum[i] || fields[i] > maximum[i]) return false;
        data.remove_prefix(token.size());
    }
    if (data.find_first_not_of(" \t\r\n") != std::string_view::npos) return false;
    prefs = {fields[0], fields[1], fields[2], fields[3] != 0, fields[4] != 0, fields[5] != 0, fields[6] != 0,
        fields[7] != 0, fields[8] != 0, fields[9] != 0, fields[10] != 0, fields[11] != 0,
        fields[12], fields[13], fields[14], fields[15]};
    return true;
}

void Icon(int number, ImVec2 p, ImU32 c) {
    switch (number) {
    case 0:
        dl->AddCircle(p, 5.f, Ink(c), 24, 1.4f);
        Dot(p, 1.65f, c);
        break;
    case 1:
        dl->AddCircle(p, 5.f, Ink(c), 6, 1.4f);
        Dot(p, 1.6f, c);
        break;
    default:
        dl->AddQuad({p.x, p.y - 6}, {p.x + 6, p.y}, {p.x, p.y + 6}, {p.x - 6, p.y}, Ink(c), 1.3f);
        break;
    }
}

void Toggle(const char* id, Rect r, const char* text, bool& value, bool compact = false) {
    const float initial = value ? 1.f : 0.f;
    const auto motion = Interact(id, r);
    if (motion.clicked) value = !value;
    const float t = ControlTween(motion.id, "switch", value ? 1.f : 0.f, initial, 24.f);
    constexpr float label = 15.f;
    Text({r.a.x, (r.a.y + r.b.y - TextSize(label)) * .5f}, label, colors.text, text);
    const float width = compact ? 43.f : 44.f;
    const float h = compact ? 22.f : 23.f;
    Rect track(r.b.x - width, (r.a.y + r.b.y - h) * .5f, width, h);
    const ImU32 on = Blend(Blend(colors.accent, ThemeTint(&Theme::dark), .18f), colors.accent, visualMotion.light);
    Fill(track, Blend(colors.track, on, t), h * .5f);
    Stroke(track, Alpha(Blend(colors.line, on, t), .45f + .23f * motion.hover), h * .5f);
    Dot({Mix(track.a.x + h * .5f, track.b.x - h * .5f, t), track.a.y + h * .5f}, h * .5f - 3.f - motion.down,
        Blend(IM_COL32(181, 199, 209, 255), IM_COL32_WHITE, t));
}

void Slider(const char* id, Rect r, const char* label, int& value, int low, int high, const char* unit = "%") {
    const float initial = static_cast<float>(value);
    const auto motion = Interact(id, r);
    if (motion.captured) {
        const float t = std::clamp((localMouse.x - r.a.x) / r.Width(), 0.f, 1.f);
        value = static_cast<int>(std::lround(Mix(low, high, t)));
    }
    const float display = ControlTween(motion.id, "value", value, initial, held == motion.id ? 35.f : 24.f);
    char formatted[24];
    std::snprintf(formatted, sizeof(formatted), "%.0f%s", display, unit);
    Text(r.a, 15.f, colors.text, label);
    Right(r.b.x, r.a.y, 15.f, colors.accent, formatted);
    const float y = r.b.y - 5.f, x = Mix(r.a.x, r.b.x, (display - low) / (high - low));
    Fill(Rect(r.a.x, y - 2.f, r.Width(), 4.f), colors.track, 2.f);
    Fill(Rect(r.a.x, y - 2.f, x - r.a.x, 4.f), colors.accent, 2.f);
    Dot({x, y}, 7.7f + 3.f * motion.down + motion.hover, Alpha(colors.accent, .26f + .18f * motion.hover));
    Dot({x, y}, 6.f + 1.4f * motion.down, IM_COL32(244, 252, 255, 255));
}

bool Button(const char* id, Rect r, const char* label, ImU32 tone, bool primary) {
    const auto motion = Interact(id, r);
    const Rect visual = PressedRect(r, motion);
    const float radius = visual.Height() * .5f;
    const ImU32 secondary = Blend(IM_COL32(39, 54, 72, 158), IM_COL32(180, 198, 219, 57), visualMotion.light);
    Fill(visual, primary ? Blend(tone, IM_COL32_WHITE, .12f * motion.hover) :
        Blend(secondary, Alpha(tone, .38f), .44f * motion.hover + .13f * motion.down), radius);
    Stroke(visual, Alpha(tone, (primary ? .52f : .37f) + .17f * motion.hover), radius, 1.15f);
    Center(visual, 15.f, primary ? Blend(IM_COL32(14, 29, 36, 255), colors.text, visualMotion.light) : colors.text, label);
    return motion.clicked;
}

void Card(Rect r, const char* title, const char* tag) {
    Fill(r, colors.card, 15.f);
    Stroke(r, colors.line, 15.f);
    Text(r.a + ImVec2(18, 13), 24.f, colors.text, title);
    SmallCaps(r.a + ImVec2(26 + TextWidth(24, title), 24), tag, colors.accent, 9.5f);
}

void CardFoot(Rect r, const char* description) {
    Line({r.a.x + 17, r.b.y - 66}, {r.b.x - 17, r.b.y - 66}, colors.line);
    Text({r.a.x + 17, r.b.y - 48}, 11.f, colors.quiet, description);
}

void AccentDots(float x, float y, const char* prefix) {
    for (int i = 0; i < 3; ++i) {
        char id[40];
        std::snprintf(id, sizeof(id), "%s-%d", prefix, i);
        const ImVec2 p(x + i * 28.f, y);
        Rect r(p.x - 12, p.y - 12, 24, 24);
        const bool selected = prefs.accent == i;
        const auto motion = Interact(id, r);
        if (motion.clicked) prefs.accent = i;
        const float active = ControlTween(motion.id, "current", prefs.accent == i ? 1.f : 0.f, selected ? 1.f : 0.f, 21.f);
        const float ring = std::max(.92f * active, .45f * motion.hover);
        if (ring > .002f) dl->AddCircle(p, 9.3f + active, Ink(colors.text, ring), 28, 1.4f);
        Dot(p, 6.9f + .7f * motion.hover - .9f * motion.down,
            BlendThemes(kThemes[0].accents[i], kThemes[1].accents[i], kThemes[2].accents[i]));
    }
}

constexpr float kNavTop = 161.f, kNavStep = 50.f, kNavHeight = 43.f;
constexpr float kNavCenter = kNavTop + kNavHeight * .5f;

Rect NavRow(int index) { return Rect(20, kNavTop + kNavStep * index, kSidebar - 46.f, kNavHeight); }

void UpdateNavigation(Rect track, float dt) {
    const ImGuiIO& io = ImGui::GetIO();
    const bool canUse = PanelInteractive() && !io.AppFocusLost &&
        ImGui::IsMousePosValid(&io.MousePos) && !tilting && !jelly.grabbed;
    const bool inside = canUse && track.Contains(localMouse);
    const bool started = inside && !pointerConsumed && ImGui::IsMouseClicked(0);
    if (started) {
        navigation.dragging = true;
        pointerConsumed = true;
        held = 0;
    }
    if (!canUse) navigation.dragging = false;
    float target = static_cast<float>(page);
    int committed = -1;
    if (navigation.dragging) {
        target = std::clamp((localMouse.y - kNavCenter) / kNavStep, 0.f, (float)(kPageCount - 1));
        if (!ImGui::IsMouseDown(0)) {
            if (ImGui::IsMouseReleased(0)) {
                committed = static_cast<int>(std::lround(target));
                SelectPage(committed);
            }
            navigation.dragging = false;
            target = static_cast<float>(page);
        }
    }
    if (inside && (io.ConfigFlags & ImGuiConfigFlags_IsTouchScreen) == 0) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    const int steps = std::max(1, static_cast<int>(std::ceil(dt * 120.f)));
    const float time = dt / steps;
    for (int i = 0; i < steps; ++i) {
        navigation.velocity += ((target - navigation.position) * 310.f - navigation.velocity * 27.f) * time;
        navigation.position += navigation.velocity * time;
    }
    if (std::abs(navigation.position - target) < .0005f && std::abs(navigation.velocity) < .002f) {
        navigation.position = target;
        navigation.velocity = 0.f;
    }
    for (int i = 0; i < kPageCount; ++i) {
        const bool over = inside && NavRow(i).Contains(localMouse);
        const bool down = over && navigation.dragging;
        navigation.hover[i] = Ease(navigation.hover[i], over ? 1.f : 0.f, 18.f, dt);
        auto& press = navigation.press[i];
        press = Ease(press, down ? 1.f : 0.f, down ? 28.f : 18.f, dt);
        if (started && down) press = std::max(press, .45f);
        if (committed == i) press = std::max(press, .65f);
    }
}

void ResetScratch(std::unique_ptr<ImDrawList>& list) {
    if (!list) list = std::make_unique<ImDrawList>(ImGui::GetDrawListSharedData());
    list->_ResetForNewFrame();
    list->Flags = dl->Flags;
    list->PushClipRect({-FLT_MAX, -FLT_MAX}, {FLT_MAX, FLT_MAX});
    list->PushTextureID(ImGui::GetIO().Fonts->TexID);
}

void AppendDrawList(const ImDrawList& src) {
    const int vtxCount = src.VtxBuffer.Size;
    const int idxCount = src.IdxBuffer.Size;
    if (vtxCount == 0 || idxCount == 0) return;
    dl->PrimReserve(idxCount, vtxCount);
    const auto base = static_cast<ImDrawIdx>(dl->_VtxCurrentIdx);
    std::memcpy(dl->_VtxWritePtr, src.VtxBuffer.Data, static_cast<size_t>(vtxCount) * sizeof(ImDrawVert));
    if (base == 0) {
        std::memcpy(dl->_IdxWritePtr, src.IdxBuffer.Data, static_cast<size_t>(idxCount) * sizeof(ImDrawIdx));
    } else {
        for (int i = 0; i < idxCount; ++i) dl->_IdxWritePtr[i] = static_cast<ImDrawIdx>(src.IdxBuffer.Data[i] + base);
    }
    dl->_VtxWritePtr += vtxCount;
    dl->_IdxWritePtr += idxCount;
    dl->_VtxCurrentIdx += static_cast<unsigned int>(vtxCount);
}

void DrawNavigation(float dt) {
    // Five rows instead of three: kNavTop 161 + 4*kNavStep 50 + kNavHeight 43
    // ends at 404, so the track grows from 160 to 260 tall (153..413). Row
    // geometry itself is untouched -- every row keeps the original size and
    // spacing, which is why the 3D-rotation slider moved to the Settings
    // page: at y=352 it sat exactly where rows 4 and 5 now are.
    const Rect track(16.f, 153.f, kSidebar - 38.f, 260.f);
    UpdateNavigation(track, dt);
    const bool dragging = navigation.dragging;
    const ImU32 glass = prefs.light ? IM_COL32(225, 242, 250, 255) : IM_COL32(18, 37, 49, 255);
    Fill(track, Alpha(glass, dragging ? .43f : .31f), 18.f);
    Stroke(track, Alpha(colors.text, dragging ? .18f : .12f), 18.f);
    const float stretch = 1.f + std::min(std::abs(navigation.velocity) / 50.f, .11f) + (dragging ? .015f : 0.f);
    const float lensHeight = kNavHeight * stretch;
    const float y = kNavCenter + kNavStep * navigation.position - lensHeight * .5f;
    const Rect lens(20.f, y, NavRow(0).Width(), lensHeight);
    const float radius = lensHeight * .5f - .75f;
    Fill(Rect(lens.a.x - 2.f, lens.a.y + 2.f, lens.Width() + 4.f, lensHeight + 1.f),
        Alpha(IM_COL32(17, 31, 44, 255), .21f), radius + 2.f);
    Fill(lens, Alpha(colors.accent, dragging ? .31f : .23f), radius);
    Stroke(lens, Alpha(Blend(colors.accent, colors.text, .65f), dragging ? .44f : .31f), radius, 1.1f);
    Line({lens.a.x + radius, lens.a.y + 1.2f}, {lens.b.x - radius, lens.a.y + 1.2f},
        Alpha(colors.text, dragging ? .24f : .15f));
    for (int i = 0; i < kPageCount; ++i) {
        const Rect row = NavRow(i);
        Fill(row, Alpha(colors.text, std::min(.086f, navigation.hover[i] * .04f + navigation.press[i] * .055f)), 18.f);
    }

    const NavCacheKey key{page, navigation.position, lensHeight, paintFont, uiAlpha,
        navigation.hover, colors.accent, colors.muted, colors.text, colors.quiet, dl->Flags};
    if (!navCache.list || !(navCache.key == key)) {
        ResetScratch(navGlyphs);
        ResetScratch(navCache.list);
        ImDrawList* target = dl;
        dl = navGlyphs.get();
        for (int i = 0; i < kPageCount; ++i) {
            const Rect row = NavRow(i);
            const bool active = page == i;
            const ImU32 ink = active ? colors.accent : Blend(colors.muted, colors.text, .63f + .37f * navigation.hover[i]);
            Dot({38, row.a.y + 21}, 11.f, Alpha(ink, .10f));
            Icon(i, {38, row.a.y + 21}, ink);
        }
        dl = target;
        std::array<ImVec2, 32> contour;
        size_t index = 0;
        RoundedOutline(lens, radius, false, [&](ImVec2 p, ImVec2 normal) { contour[index++] = p + normal * radius; });
        nav_lens::Draw(*navCache.list, *navGlyphs, lens.a, lens.b, contour);
        navCache.key = key;
    }
    AppendDrawList(*navCache.list);
    // Keep the lens on the icon mesh. Typeset its labels at their final size rather than
    // stretching an already rasterized word by 1.11x inside the capsule.
    const bool savedSnap = textGrid.snap;
    textGrid.snap &= !dragging && navigation.position == static_cast<float>(page);
    for (int i = 0; i < kPageCount; ++i) {
        const Rect row = NavRow(i);
        const ImVec2 center = (row.a + row.b) * .5f;
        const float weight = 1.f - Smooth(0.f, 1.f, std::abs(navigation.position - i));
        const float zoom = Mix(1.f, nav_lens::kMagnification, weight);
        const ImU32 ink = page == i ? colors.accent : Blend(colors.muted, colors.text, .63f + .37f * navigation.hover[i]);
        TextRun(center + (ImVec2(57, row.a.y + 1) - center) * zoom, 21.f, ink, kPageNames[i], 0.f, zoom);
        TextRun(center + (ImVec2(58, row.a.y + 23) - center) * zoom, 10.f,
                page == i ? ink : colors.quiet, kPageEnglish[i], 1.65f, zoom);
    }
    textGrid.snap = savedSnap;
}

void Sidebar(float dt) {
    const Rect avatar(30, 34, 46, 46);
    const float saved = uiAlpha;
    if (visualMotion.avatar < .999f) {
        uiAlpha *= 1.f - visualMotion.avatar;
        Fill(avatar, Alpha(colors.accent, .15f), 23.f);
        Icon(2, {53, 57}, colors.accent);
    }
    uiAlpha = saved;
    ThemeArtwork(avatar, 24.f, 1, visualMotion.avatar);
    Stroke(avatar, Alpha(colors.text, .64f * visualMotion.avatar), 24.f, 1.3f);
    Text({88, 33}, 30.f, colors.text, "Hardware BT");
    SmallCaps({90, 65}, "BREAKPOINT BUILD", colors.muted, 10.5f);
    for (int i = 0; i < 3; ++i) {
        constexpr ImU32 lights[] = {IM_COL32(245, 110, 117, 255), IM_COL32(247, 192, 103, 255), IM_COL32(99, 209, 158, 255)};
        Dot({31.f + i * 23.f, 104.f}, 6.2f, lights[i]);
    }
    SmallCaps({29, 129}, "NAVIGATION", colors.quiet, 11.f);
    DrawNavigation(dt);
    // The 3D-rotation slider used to sit at y=352. Five nav rows now occupy
    // 161..404, so it moved to the Settings page instead of being squeezed
    // out -- that is what keeps every nav row at its original size.
    const Rect exitHit(29, 416, kSidebar - 55, 32);
    const auto motion = Interact("exit_sidebar", exitHit);
    const Rect exit = PressedRect(exitHit, motion);
    const ImU32 rose = Blend(IM_COL32(252, 127, 145, 255), IM_COL32(159, 43, 72, 255), visualMotion.light);
    Stroke(exit, Alpha(rose, .47f + .20f * motion.hover), 16.f);
    Fill(exit, Alpha(rose, .07f + .11f * motion.hover + .12f * motion.down), 16.f);
    Text(exit.a + ImVec2(16, 7), 15.f, rose, "Close menu");
    if (motion.clicked) exitRequested = true;

    Line({23, 519}, {kSidebar - 24, 519}, colors.line);
    Dot({28, 540}, 3.1f, colors.accent);
    SmallCaps({39, 534}, "STUDIO READY", colors.accent, 9.f);
    Text({24, 554}, 11.f, colors.muted, "ImGui . overlay");
    Text({24, 575}, 10.f, colors.quiet, "1 - 5 switch pages");
    Line({kSidebar - 1, 18}, {kSidebar - 1, kHeight - 18}, colors.line);
}

void Heading() {
    SmallCaps({kContent, 15}, "HARDWARE BT  /  MENU", colors.quiet, 10.5f);
    Text({kContent, 29}, 41.f, colors.text, kPageNames[page]);
    SmallCaps({kContent + TextWidth(41, kPageNames[page]) + 10.f, 52}, kPageEnglish[page], colors.accent, 11.f);
    Text({kContent, 79}, 14.f, colors.muted, kPageDescriptions[page]);
}

constexpr float kThird = (kRight - kContent - 2.f * kGap) / 3.f;
Rect Column(int index) { return Rect(kContent + index * (kThird + kGap), kTop, kThird, 382); }


// ── Hardware BT state bridge ────────────────────────────────
// The widgets above take `bool&` and `int&`, but this binary's aim and misc
// state lives behind controller().settings() / configure(), which hands out
// a COPY -- a reference into that copy would be written and thrown away.
// So the pages edit a mirror, and the mirror is pulled from the engines at
// the start of the frame and pushed back at the end, only when something
// actually changed. ESP is plain globals, so those are bound directly and
// need no mirror at all.
struct HwMirror {
    bool aimbot = false, collider = false, drawFov = false;
    int  bone = 0, fov = 200, range = 250;
    bool noReload = false, noRecoil = false, ghostHack = false, ghostFloat = false;
    int  espRange = 300;
};
HwMirror hw;

void PullHardwareState() {
    const auto a = hwbp_aim::controller().settings();
    hw.aimbot = a.x; hw.collider = a.y; hw.drawFov = a.draw_fov;
    hw.bone = a.bone;
    hw.fov = (int)(a.fov + .5f);
    hw.range = (int)(a.range + .5f);
    const auto m = misc::controller().settings();
    hw.noReload = m.no_reload; hw.noRecoil = m.no_recoil;
    hw.ghostHack = m.ghost_hack; hw.ghostFloat = m.ghost_float;
    hw.espRange = (int)(cfg::esp::max_range + .5f);
}

void PushHardwareState() {
    auto a = hwbp_aim::controller().settings();
    const bool aimChanged = a.x != hw.aimbot || a.y != hw.collider ||
        a.draw_fov != hw.drawFov || a.bone != hw.bone ||
        (int)(a.fov + .5f) != hw.fov || (int)(a.range + .5f) != hw.range;
    if (aimChanged) {
        a.x = hw.aimbot; a.y = hw.collider; a.draw_fov = hw.drawFov;
        a.bone = hw.bone;
        a.fov = (float)hw.fov; a.range = (float)hw.range;
        hwbp_aim::controller().configure(a);
        // func/silent.hpp reads the bone from cfg rather than from the
        // engine, and main.cpp syncs cfg into the engine after a config
        // load -- so both must agree or the next launch reverts the pick.
        cfg::aim::target_position = hw.bone;
    }
    auto m = misc::controller().settings();
    if (m.no_reload != hw.noReload || m.no_recoil != hw.noRecoil ||
        m.ghost_hack != hw.ghostHack || m.ghost_float != hw.ghostFloat) {
        m.no_reload = hw.noReload; m.no_recoil = hw.noRecoil;
        m.ghost_hack = hw.ghostHack; m.ghost_float = hw.ghostFloat;
        misc::controller().configure(m);
    }
    if ((int)(cfg::esp::max_range + .5f) != hw.espRange)
        cfg::esp::max_range = (float)hw.espRange;
}

// Licence gate notice drawn in place of a page's controls.
void LockedCard(Rect r, const char* title, const char* tag, const char* what) {
    Card(r, title, tag);
    Text(r.a + ImVec2(18, 64), 17.f, colors.accent, what);
    Text(r.a + ImVec2(18, 92), 13.f, colors.muted, "Not enabled on this licence.");
}

void Stat(Rect r, float y, const char* key, const char* value, bool highlight = false) {
    Text({r.a.x + 17, y}, 14.f, colors.muted, key);
    Right(r.b.x - 17, y, 14.f, highlight ? colors.accent : colors.text, value);
}

// ── Pages ───────────────────────────────────────────────────
// Three columns each, same Card/Toggle/Slider vocabulary the original
// pages used, so these read as part of the same UI. Every control is bound
// to Hardware BT's own state: ESP straight to the cfg globals, aim and misc
// through the mirror above.

void HomePage() {
    const Rect account = Column(0), capture = Column(1), runtime = Column(2);
    Card(account, "Account", "LICENCE");
    Card(capture, "Capture", "RECORD");
    Card(runtime, "Runtime", "STATUS");

    // Account: the same lines the old Home tab showed, from cfg::account
    // (filled in main.cpp from the auth result). Nothing here describes how
    // offsets are delivered or how the licence works -- that was removed.
    char devices[32], days[32];
    std::snprintf(devices, sizeof(devices), "%d / %d",
                  cfg::account::devices_used, cfg::account::devices_max);
    std::snprintf(days, sizeof(days), "%d", cfg::account::days_remain);
    Stat(account, account.a.y + 65,  "Seller",  cfg::account::seller_name.c_str(), true);
    Stat(account, account.a.y + 103, "Expiry",  cfg::account::expiry_date.c_str(), true);
    Stat(account, account.a.y + 141, "Days left", days);
    Stat(account, account.a.y + 179, "Status",  cfg::account::status.c_str());
    Stat(account, account.a.y + 217, "Devices", devices);
    Stat(account, account.a.y + 255, "Key",     cfg::account::license_key.c_str());

    // Capture: the exact commands the old Record section used, unchanged.
    // screenrecord is started detached so the UI thread never blocks on it,
    // and stopped with the same SIGINT pkill so the file is finalised
    // rather than truncated.
    static int  recordSeconds = 30;
    static bool recording = false;
    static double recordStarted = 0.0;

    Slider("rec_len", Rect(capture.a.x + 18, capture.a.y + 61, kThird - 36, 33),
           "Duration", recordSeconds, 5, 600, "s");

    if (Button("rec_start", Rect(capture.a.x + 17, capture.a.y + 112, kThird - 34, 37),
        recording ? "Recording..." : "Start recording",
        recording ? colors.muted : colors.accent, !recording)) {
        if (!recording) {
            recording = true;
            recordStarted = ImGui::GetTime();
            std::thread([](int seconds) {
                char cmd[128];
                std::snprintf(cmd, sizeof(cmd),
                    "screenrecord --time-limit %d /sdcard/Record.mp4 &", seconds);
                std::system(cmd);
            }, recordSeconds).detach();
            Notify("Recording started");
        }
    }
    if (Button("rec_stop", Rect(capture.a.x + 17, capture.a.y + 157, kThird - 34, 37),
        "Stop recording", colors.muted, false)) {
        std::system("pkill -l SIGINT screenrecord");
        recording = false;
        Notify("Recording stopped");
    }
    if (Button("rec_shot", Rect(capture.a.x + 17, capture.a.y + 202, kThird - 34, 37),
        "Screenshot", colors.muted, false)) {
        std::system("screencap -p /sdcard/Screenshot.png");
        Notify("Saved /sdcard/Screenshot.png");
    }
    // screenrecord stops itself at the limit, so the button label has to
    // stop lying once that moment passes.
    if (recording && ImGui::GetTime() - recordStarted >= (double)recordSeconds) recording = false;

    char remaining[40];
    if (recording) {
        const int left = recordSeconds - (int)(ImGui::GetTime() - recordStarted);
        std::snprintf(remaining, sizeof(remaining), "%ds left", left < 0 ? 0 : left);
    } else {
        std::snprintf(remaining, sizeof(remaining), "Idle");
    }
    Stat(capture, capture.a.y + 252, "State", remaining, recording);
    Text(capture.a + ImVec2(18, 278), 11.f, colors.quiet, "/sdcard/Record.mp4");
    Text(capture.a + ImVec2(18, 296), 11.f, colors.quiet, "/sdcard/Screenshot.png");

    // Runtime + the exit button.
    const ImGuiIO& io = ImGui::GetIO();
    char fps[24], res[40];
    std::snprintf(fps, sizeof(fps), "%.0f", io.Framerate);
    std::snprintf(res, sizeof(res), "%.0f x %.0f", io.DisplaySize.x, io.DisplaySize.y);
    Stat(runtime, runtime.a.y + 65,  "FPS",         fps, true);
    Stat(runtime, runtime.a.y + 103, "Resolution",  res);
    Stat(runtime, runtime.a.y + 141, "Orientation",
         io.DisplaySize.x >= io.DisplaySize.y ? "Landscape" : "Portrait");
    Stat(runtime, runtime.a.y + 179, "Enemies",     std::to_string(data::player_count.load()).c_str());

    const ImU32 danger = Blend(IM_COL32(252, 127, 145, 255), IM_COL32(159, 43, 72, 255),
                               visualMotion.light);
    if (Button("exit_cheat", Rect(runtime.a.x + 17, runtime.b.y - 108, kThird - 34, 37),
        "Exit cheat", danger, false)) {
        std::exit(0);
    }

    CardFoot(account, "From your licence.");
    CardFoot(capture, "Uses the device recorder.");
    CardFoot(runtime, "Exit closes the overlay.");
}

void AimPage() {
    const Rect engine = Column(0), target = Column(1), tuning = Column(2);
    if (!ix_feat_aim()) {
        LockedCard(engine, "Engine", "ENGINE", "Aim locked");
        LockedCard(target, "Target", "BONE",   "Aim locked");
        LockedCard(tuning, "Tuning", "TUNING", "Aim locked");
        return;
    }
    Card(engine, "Engine", "ENGINE");
    Card(target, "Target", "BONE");
    Card(tuning, "Tuning", "TUNING");

    Toggle("aim_aimbot",   Rect(engine.a.x + 18, engine.a.y + 61,  kThird - 36, 34), "Aimbot",          hw.aimbot);
    Toggle("aim_collider", Rect(engine.a.x + 18, engine.a.y + 102, kThird - 36, 34), "Silent Collider", hw.collider);
    Toggle("aim_fov",      Rect(engine.a.x + 18, engine.a.y + 143, kThird - 36, 34), "Draw FOV Circle", hw.drawFov);

    // Bone row, laid out like the original theme list: a tinted item per
    // choice with a dot on the active one.
    static const char* kBoneNames[5] = {"Head", "Neck", "Chest", "Body", "Legit"};
    static const char* kBoneTags[5]  = {"HEAD", "NECK", "CHEST", "BODY", "LEGIT"};
    for (int i = 0; i < 5; ++i) {
        Rect hit(target.a.x + 14, target.a.y + 58.f + i * 46.f, kThird - 28, 40);
        const auto motion = Interact(kBoneTags[i], hit);
        const Rect item = PressedRect(hit, motion);
        const bool on = (hw.bone == i);
        Fill(item, Alpha(colors.accent, (on ? .13f : 0.f) + .07f * motion.hover), 8.f);
        Text(item.a + ImVec2(16, 8), 15.f, on ? colors.accent : colors.text, kBoneNames[i]);
        SmallCaps(item.a + ImVec2(16, 26), kBoneTags[i], colors.quiet, 8.f);
        Dot({item.b.x - 12, item.a.y + 19}, on ? 3.5f : 0.f, Alpha(colors.accent, on ? 1.f : 0.f));
        dl->AddCircle({item.b.x - 12, item.a.y + 19}, 3.f, Ink(colors.quiet, on ? 0.f : .55f));
        if (motion.clicked) hw.bone = i;
    }

    Slider("aim_fov_range", Rect(tuning.a.x + 18, tuning.a.y + 69,  kThird - 36, 33), "FOV",   hw.fov,   10, 600, "px");
    Slider("aim_range",     Rect(tuning.a.x + 18, tuning.a.y + 125, kThird - 36, 33), "Range", hw.range,  1, 600, "m");

    CardFoot(engine, "Silent Collider redirects the shot; Aimbot moves the view.");
    CardFoot(target, "Body is every shot on the body. Legit mixes 70/30.");
    CardFoot(tuning, "FOV is the pick radius in pixels.");
}

void EspPage() {
    const Rect visuals = Column(0), info = Column(1), extra = Column(2);
    if (!ix_feat_esp()) {
        LockedCard(visuals, "Visuals",     "DRAW",  "ESP locked");
        LockedCard(info,    "Information", "INFO",  "ESP locked");
        LockedCard(extra,   "Checks",      "CHECK", "ESP locked");
        return;
    }
    Card(visuals, "Visuals",     "DRAW");
    Card(info,    "Information", "INFO");
    Card(extra,   "Checks",      "CHECK");

    bool* drawFlags[] = {&cfg::esp::box, &cfg::esp::skeleton, &cfg::esp::line,
                         &cfg::esp::tracer, &cfg::esp::head_dot, &cfg::esp::crosshair,
                         &cfg::esp::fov_circle};
    const char* drawLabels[] = {"Box", "Skeleton", "Line", "Tracer", "Head Dot",
                                "Crosshair", "FOV Circle"};
    for (int i = 0; i < 7; ++i) {
        Toggle(drawLabels[i], Rect(visuals.a.x + 18, visuals.a.y + 61 + i * 41.f, kThird - 36, 34),
               drawLabels[i], *drawFlags[i]);
    }

    bool* infoFlags[] = {&cfg::esp::name, &cfg::esp::health, &cfg::esp::distance,
                         &cfg::esp::weapon, &cfg::esp::bot_tag, &cfg::esp::info_bar};
    const char* infoLabels[] = {"Name", "Health", "Distance", "Weapon", "Bot Tag", "Info Bar"};
    for (int i = 0; i < 6; ++i) {
        Toggle(infoLabels[i], Rect(info.a.x + 18, info.a.y + 61 + i * 41.f, kThird - 36, 34),
               infoLabels[i], *infoFlags[i]);
    }

    Toggle("esp_visible", Rect(extra.a.x + 18, extra.a.y + 61, kThird - 36, 34),
           "Visible Check", cfg::esp::visible_check);
    if (Offsets::Avatar_IsVisible) {
        Text(extra.a + ImVec2(18, 104), 12.f, colors.muted, "Green: can be hit.");
        Text(extra.a + ImVec2(18, 122), 12.f, colors.muted, "Red: behind cover.");
    } else {
        // The licence did not send the visibility offset, so there is no
        // flag to colour from. Saying so beats a toggle that looks on and
        // changes nothing.
        Text(extra.a + ImVec2(18, 104), 12.f, colors.accent, "Unavailable");
        Text(extra.a + ImVec2(18, 122), 11.f, colors.muted, "Panel did not send");
        Text(extra.a + ImVec2(18, 138), 11.f, colors.muted, "the IsVisible offset.");
    }
    Slider("esp_range", Rect(extra.a.x + 18, extra.a.y + 152, kThird - 36, 33),
           "Max Range", hw.espRange, 1, 600, "m");

    CardFoot(visuals, "What is drawn over each player.");
    CardFoot(info,    "Text shown beside each player.");
    CardFoot(extra,   "Colour follows the engine visibility flag.");
}

void MiscPage() {
    const Rect weapon = Column(0), player = Column(1), note = Column(2);
    if (!ix_feat_exploit()) {
        LockedCard(weapon, "Weapon", "WEAPON", "Exploit locked");
        LockedCard(player, "Player", "PLAYER", "Exploit locked");
        LockedCard(note,   "Notes",  "NOTES",  "Exploit locked");
        return;
    }
    Card(weapon, "Weapon", "WEAPON");
    Card(player, "Player", "PLAYER");
    Card(note,   "Notes",  "NOTES");

    Toggle("misc_noreload", Rect(weapon.a.x + 18, weapon.a.y + 61,  kThird - 36, 34), "No Reload", hw.noReload);
    Toggle("misc_norecoil", Rect(weapon.a.x + 18, weapon.a.y + 102, kThird - 36, 34), "No Recoil", hw.noRecoil);

    Toggle("misc_ghost",  Rect(player.a.x + 18, player.a.y + 61,  kThird - 36, 34), "Ghost Hack",  hw.ghostHack);
    Toggle("misc_float",  Rect(player.a.x + 18, player.a.y + 102, kThird - 36, 34), "Ghost Float", hw.ghostFloat);

    Text(note.a + ImVec2(18, 64), 13.f, colors.muted, "No Recoil also applies");
    Text(note.a + ImVec2(18, 84), 13.f, colors.muted, "automatically while Silent");
    Text(note.a + ImVec2(18, 104), 13.f, colors.muted, "Collider is on, so movement");
    Text(note.a + ImVec2(18, 124), 13.f, colors.muted, "does not widen the shot.");

    CardFoot(weapon, "Writes the weapon component only.");
    CardFoot(player, "Ghost Float shows an on-screen badge.");
    CardFoot(note,   "These need the inventory offsets from the panel.");
}

void SettingsPage() {
    const Rect config = Column(0), appearance = Column(1), status = Column(2);
    Card(config,     "Config",     "CONFIG");
    Card(appearance, "Appearance", "LOOK");
    Card(status,     "Status",     "SYSTEM");

    if (Button("cfg_save", Rect(config.a.x + 17, config.a.y + 58, kThird - 34, 37),
        "Save config", colors.accent, true)) {
        if (cfg::save_config()) Notify("Config saved");
        else Notify("Config save failed");
    }
    if (Button("cfg_load", Rect(config.a.x + 17, config.a.y + 103, kThird - 34, 37),
        "Load config", colors.muted, false)) {
        cfg::load_config();
        PullHardwareState();
        // The engine keeps its own copy of the bone, so a load has to hand
        // it over or the menu and the engine disagree until it is touched.
        auto a = hwbp_aim::controller().settings();
        if (a.bone != cfg::aim::target_position) {
            a.bone = cfg::aim::target_position;
            hwbp_aim::controller().configure(a);
            hw.bone = a.bone;
        }
        Notify("Config loaded");
    }
    // Moved here from the sidebar: at y=352 it sat exactly where nav rows
    // four and five now are.
    Slider("set_rotation", Rect(config.a.x + 18, config.a.y + 158, kThird - 36, 33),
           "3D rotation", prefs.sensitivity, 0, 100);
    Slider("set_size",     Rect(config.a.x + 18, config.a.y + 214, kThird - 36, 33),
           "Menu size", prefs.menu, 65, 115);
    Slider("set_opacity",  Rect(config.a.x + 18, config.a.y + 270, kThird - 36, 33),
           "Menu opacity", prefs.opacity, 35, 100);

    bool* lookFlags[] = {&prefs.rain, &prefs.artwork, &prefs.edge, &prefs.shadow, &prefs.avatar};
    const char* lookLabels[] = {"Rain", "Artwork", "Edge", "Shadow", "Avatar"};
    for (int i = 0; i < 5; ++i) {
        Toggle(lookLabels[i], Rect(appearance.a.x + 18, appearance.a.y + 61 + i * 41.f, kThird - 36, 34),
               lookLabels[i], *lookFlags[i]);
    }
    Text(appearance.a + ImVec2(18, 274), 15.f, colors.text, "Accent");
    AccentDots(appearance.a.x + 44, appearance.a.y + 300, "settings");
    for (int i = 0; i < 3; ++i) {
        Rect hit(appearance.a.x + 14, appearance.a.y + 322.f, kThird - 28, 0);
        (void)hit; (void)i;
        break;
    }

    const ImGuiIO& io = ImGui::GetIO();
    char fps[24], res[40];
    std::snprintf(fps, sizeof(fps), "%.0f FPS", io.Framerate);
    std::snprintf(res, sizeof(res), "%.0f x %.0f", io.DisplaySize.x, io.DisplaySize.y);
    Stat(status, status.a.y + 65,  "Renderer",   "GLES3 . ImGui");
    Stat(status, status.a.y + 103, "Frame rate", fps, true);
    Stat(status, status.a.y + 141, "Resolution", res);
    Stat(status, status.a.y + 179, "Motion",     motionAvailable ? "Available" : "Unavailable", motionAvailable);
    Stat(status, status.a.y + 217, "State",      "Running", true);
    // Theme picker, compact form of the original theme list.
    Text(status.a + ImVec2(17, 248), 15.f, colors.text, "Theme");
    for (int i = 0; i < 3; ++i) {
        Rect hit(status.a.x + 14, status.a.y + 272.f + i * 34.f, kThird - 28, 30);
        const auto motion = Interact(kThemes[i].english, hit);
        const Rect item = PressedRect(hit, motion);
        const float active = visualMotion.themes[i];
        Fill(item, Alpha(kThemes[i].accents[1], .11f * active + .07f * motion.hover), 8.f);
        SmallCaps(item.a + ImVec2(14, 10), kThemes[i].english, active > .5f ? colors.accent : colors.quiet, 9.f);
        Dot({item.b.x - 12, item.a.y + 15}, 3.f + active * .5f, Alpha(colors.accent, active));
        if (motion.clicked) SelectTheme(i);
    }
    if (Button("set_reset", Rect(appearance.a.x + 17, appearance.b.y - 108, kThird - 34, 37),
        "Reset appearance", colors.muted, false)) {
        prefs = {};
        Notify("Appearance reset");
    }

    CardFoot(config,     "Saved to /data/local/tmp/neoFF.c");
    CardFoot(appearance, "Decorative layers and menu scale.");
    CardFoot(status,     "Live figures and the active theme.");
}


void Scene(ImVec2 size) {
    const ImVec2 whiteUv = ImGui::GetFontTexUvWhitePixel();
    if (!sceneCache.list || sceneCache.size.x != size.x || sceneCache.size.y != size.y ||
        sceneCache.flags != dl->Flags || sceneCache.whiteUv.x != whiteUv.x || sceneCache.whiteUv.y != whiteUv.y) {
        ResetScratch(sceneCache.list);
        ImDrawList& temp = *sceneCache.list;
        temp.AddRectFilledMultiColor({0, 0}, size, IM_COL32(42, 63, 85, 255), IM_COL32(75, 89, 132, 255),
            IM_COL32(214, 226, 232, 255), IM_COL32(181, 203, 218, 255));
        const ImVec2 p(size.x * .83f, size.y * .06f);
        for (int i = 0; i < 5; ++i) {
            temp.AddCircle(p, size.y * (.20f + i * .115f), IM_COL32(227, 240, 255, 27), 80, 1.f);
        }
        const float step = std::max(16.f, size.y / 39.f);
        for (float y = step; y < size.y; y += step) {
            for (float x = step; x < size.x; x += step) {
                temp.AddRectFilled({x, y}, {x + 1.f, y + 1.f}, IM_COL32(233, 245, 254, 54));
            }
        }
        temp.AddLine({0, size.y * .74f}, {size.x, size.y * .74f}, IM_COL32(222, 237, 248, 95), 1.f);
        sceneCache.size = size;
        sceneCache.whiteUv = whiteUv;
        sceneCache.flags = dl->Flags;
    }
    AppendDrawList(*sceneCache.list);
}

struct RimPoint {
    ImVec2 center, normal;
};

std::vector<RimPoint> MakeRim(bool dense) {
    std::vector<RimPoint> rim;
    rim.reserve(dense ? 192 : 32);
    RoundedOutline(Rect(0, 0, kWidth, kHeight), kCorner, dense,
        [&](ImVec2 p, ImVec2 n) { rim.push_back({p, n}); });
    return rim;
}

const auto kRim = MakeRim(false);
const auto kElasticRim = MakeRim(true);

void GradientQuad(ImVec2 a, ImVec2 b, ImVec2 c, ImVec2 d, ImU32 aCol, ImU32 bCol, ImU32 cCol, ImU32 dCol) {
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    dl->PrimReserve(6, 4);
    const auto index = static_cast<ImDrawIdx>(dl->_VtxCurrentIdx);
    dl->PrimWriteIdx(index);
    dl->PrimWriteIdx(index + 1);
    dl->PrimWriteIdx(index + 2);
    dl->PrimWriteIdx(index);
    dl->PrimWriteIdx(index + 2);
    dl->PrimWriteIdx(index + 3);
    dl->PrimWriteVtx(a, uv, aCol);
    dl->PrimWriteVtx(b, uv, bCol);
    dl->PrimWriteVtx(c, uv, cCol);
    dl->PrimWriteVtx(d, uv, dCol);
}

void CastShadow(const Projection& project) {
    const float weight = visualMotion.shadow;
    if (weight <= .001f) return;
    const ImVec2 offset = project.ScreenAxes(ImVec2(-46.f * project.sy, 17.f + 18.f * project.sp)) * project.scale;
    const float spread = 43.f + 23.f * std::abs(project.sy);
    constexpr ImU32 shadow = IM_COL32(14, 22, 33, 255);
    const ImU32 shades[] = {Ink(shadow, .27f * weight), Ink(shadow, .19f * weight), Ink(shadow, .07f * weight), Ink(shadow, 0.f)};
    constexpr float stops[] = {0.f, .23f, .59f, 1.f};
    const bool bent = jelly.Bent();
    auto computeBands = [&](const RimPoint& p, std::array<ImVec2, 4>& out) {
        const ImVec2 edge = p.center + p.normal * kCorner;
        // The blurred fringe inherits the deformation at its contact with the glass.
        const ImVec2 base = bent ? jelly.Apply(edge) : edge;
        for (size_t band = 0; band < 4; ++band) {
            out[band] = project.Behind(base + p.normal * (spread * stops[band]), 34.f) + offset;
        }
    };
    const auto& rim = bent ? kElasticRim : kRim;
    if (bent) {
        const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
        MeshRect(Rect(0, 0, kWidth, kHeight), kCorner, ImDrawFlags_RoundCornersAll,
            [&](ImVec2 p) { return ImDrawVert{project.Behind(jelly.Apply(p), 34.f) + offset, uv, shades[0]}; });
    }
    std::array<ImVec2, 4> firstBands{}, prevBands{}, currBands{};
    computeBands(rim[0], firstBands);
    prevBands = firstBands;
    if (!bent) {
        const ImDrawListFlags flags = dl->Flags;
        dl->Flags &= ~ImDrawListFlags_AntiAliasedFill;
        dl->PathLineTo(firstBands[0]);
        for (size_t i = 1; i < rim.size(); ++i) {
            const ImVec2 edge = rim[i].center + rim[i].normal * kCorner;
            dl->PathLineTo(project.Behind(edge, 34.f) + offset);
        }
        dl->PathFillConvex(shades[0]);
        dl->Flags = flags;
    }
    for (size_t i = 1; i <= rim.size(); ++i) {
        if (i < rim.size()) computeBands(rim[i], currBands);
        else currBands = firstBands;
        for (size_t j = 0; j < 3; ++j) {
            GradientQuad(prevBands[j], currBands[j], currBands[j + 1], prevBands[j + 1],
                shades[j], shades[j], shades[j + 1], shades[j + 1]);
        }
        prevBands = currBands;
    }
}

void Sidewall(const Projection& project) {
    if (visualMotion.edge <= .001f) return;
    constexpr float depth[] = {0.f, 1.8f, 22.2f, 25.f};
    constexpr float lip[] = {0.f, .65f, .55f, -.6f};
    const ImU32 base = ThemeTint(&Theme::dark);
    const ImU32 material = Blend(base, ThemeTint(&Theme::light), Mix(.30f, .53f, visualMotion.light));
    const ImU32 deep = Blend(material, base, .48f);
    const ImU32 sheen = Blend(material, colors.accent, Mix(.23f, .30f, visualMotion.light));
    const bool bent = jelly.Bent();

    auto computeWall = [&](const RimPoint& p, std::array<ImVec2, 4>& pos, std::array<ImU32, 4>& col) {
        const ImVec2 edge = p.center + p.normal * kCorner;
        const ImVec2 displaced = bent ? jelly.Displacement(edge) : ImVec2{};
        const float up = std::max(0.f, -p.normal.y);
        const ImU32 face = Blend(material, sheen, up * .35f);
        const ImU32 shades[] = {sheen, face, Blend(face, deep, .38f), deep};
        for (size_t band = 0; band < 4; ++band) {
            const ImVec2 lag = displaced * (depth[band] * .010f);
            pos[band] = project.Behind(edge + displaced - lag + p.normal * lip[band], depth[band]);
            col[band] = Ink(shades[band], (band == 0 ? .76f : .65f) * visualMotion.edge);
        }
    };
    const auto& rim = bent ? kElasticRim : kRim;
    std::array<ImVec2, 4> firstPos{}, prevPos{}, currPos{};
    std::array<ImU32, 4> firstCol{}, prevCol{}, currCol{};
    computeWall(rim[0], firstPos, firstCol);
    prevPos = firstPos;
    prevCol = firstCol;
    for (size_t i = 1; i <= rim.size(); ++i) {
        if (i < rim.size()) computeWall(rim[i], currPos, currCol);
        else { currPos = firstPos; currCol = firstCol; }
        for (size_t band = 0; band < 3; ++band) {
            const ImVec2 a = prevPos[band], b = currPos[band];
            const ImVec2 c = currPos[band + 1], d = prevPos[band + 1];
            const ImVec2 edge = b - a, thickness = d - a;
            if (edge.x * thickness.y - edge.y * thickness.x < 0.f) {
                GradientQuad(a, b, c, d, prevCol[band], currCol[band], currCol[band + 1], prevCol[band + 1]);
            }
        }
        prevPos = currPos;
        prevCol = currCol;
    }
}

void Shell(bool full) {
    const Rect body(0, 0, kWidth, kHeight);
    if (full) Fill(body, Alpha(colors.surface, Mix(.94f, .92f, visualMotion.light)), kCorner);
    if (visualMotion.art > .001f) {
        ThemeArtwork(Rect(2, 2, kWidth - 4, kHeight - 4), kCorner - 2.f, 2,
            Mix(.25f, .24f, visualMotion.light) * visualMotion.art);
        Fill(Rect(2, 2, kWidth - 4, kHeight - 4),
            Alpha(colors.surface, Mix(.12f, .17f, visualMotion.light) * visualMotion.art), kCorner - 2.f);
    }
    const ImU32 rail = Blend(IM_COL32(13, 25, 35, 88), IM_COL32(74, 109, 121, 33), visualMotion.light);
    Fill(Rect(1, 1, kSidebar - 1.f, kHeight - 2.f), rail, kCorner - 1.f, ImDrawFlags_RoundCornersLeft);
    const Rect gloss(18, 5, kWidth - 36.f, 111.f);
    if (NeedsMesh(gloss)) {
        const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
        MeshRect(gloss, 0.f, 0, [&](ImVec2 p) {
            const float top = Mix(16.f, 12.f, (p.x - gloss.a.x) / gloss.Width());
            const ImU32 alpha = static_cast<ImU32>(top * (gloss.b.y - p.y) / gloss.Height());
            return ImDrawVert{p, uv, Ink(IM_COL32(226, 239, 255, alpha))};
        });
    } else {
        dl->AddRectFilledMultiColor(gloss.a, gloss.b, Ink(IM_COL32(223, 234, 255, 16)),
            Ink(IM_COL32(228, 240, 255, 12)), Ink(IM_COL32(228, 245, 255, 0)), Ink(IM_COL32(228, 245, 255, 0)));
    }
    if (full) {
        Stroke(Rect(.8f, .8f, kWidth - 1.6f, kHeight - 1.6f), IM_COL32(231, 241, 250, 219), kCorner - .8f, 1.55f);
        Stroke(Rect(3, 3, kWidth - 6, kHeight - 6), Alpha(colors.line, .68f), kCorner - 2.5f);
    }
}

float RainNoise(uint32_t seed) {
    seed ^= seed >> 16;
    seed *= 0x21f0aaadu;
    seed ^= seed >> 15;
    seed *= 0x735a2d97u;
    return static_cast<float>((seed ^ (seed >> 15)) >> 8) / 16777216.f;
}

struct RainCycle {
    uint32_t seed;
    float age;
};

RainCycle RaindropCycle(uint32_t id, float seconds, float phaseOffset, double time) {
    const double turns = time / seconds + phaseOffset;
    const double whole = std::floor(turns);
    return {id + static_cast<uint32_t>(whole) * 0x9e3779b9u, static_cast<float>(turns - whole) * seconds};
}

void RainStreak(ImVec2 tail, ImVec2 head, ImU32 color, float width) {
    const int first = dl->VtxBuffer.Size;
    dl->AddLine(tail, head, color, width);
    const ImVec2 axis = head - tail;
    const float invLenSq = 1.f / std::max(.01f, ImLengthSqr(axis));
    for (int i = first; i < dl->VtxBuffer.Size; ++i) {
        ImDrawVert& v = dl->VtxBuffer[i];
        const float along = std::clamp(ImDot(v.pos - tail, axis) * invLenSq, 0.f, 1.f);
        v.col = Alpha(v.col, Mix(.05f, 1.f, along));
    }
}

struct PanelDropSpec {
    uint32_t id;
    int layer;
    float depth, speed, ground, fallTime, splashTime, totalTime, phaseOffset, length, width, alpha, splashRadius;
};

struct GlassBeadSpec {
    uint32_t id;
    float period, phaseOffset, radiusBase;
};

const std::array<PanelDropSpec, 110>& PanelDropSpecs() {
    static const auto specs = [] {
        std::array<PanelDropSpec, 110> list{};
        constexpr int counts[] = {48, 36, 26};
        size_t out = 0;
        for (int layer = 0; layer < 3; ++layer) {
            const float depth = layer * .5f;
            const float splashTime = Mix(.21f, .53f, depth);
            const float width = Mix(.9f, 1.85f, depth);
            const float alpha = Mix(.32f, .80f, depth);
            const float splashRadius = Mix(9.f, 21.f, depth);
            for (int i = 0; i < counts[layer]; ++i) {
                const uint32_t id = 101u + 13u * (100 * layer + i);
                const float speed = Mix(220.f, 645.f, depth) * Mix(.84f, 1.2f, RainNoise(id + 2));
                const float ground = kHeight - Mix(119.f, 29.f, depth) + Mix(-11.f, 10.f, RainNoise(id + 3));
                const float fallTime = (ground + 12.f) / speed;
                const float length = Mix(11.f, 40.f, depth) * Mix(.78f, 1.23f, RainNoise(id + 6));
                list[out++] = {id, layer, depth, speed, ground, fallTime, splashTime, fallTime + splashTime,
                    RainNoise(id + 1), length, width, alpha, splashRadius};
            }
        }
        return list;
    }();
    return specs;
}

const std::array<GlassBeadSpec, 50>& GlassBeadSpecs() {
    static const auto specs = [] {
        std::array<GlassBeadSpec, 50> list{};
        for (int i = 0; i < 50; ++i) {
            const uint32_t id = 5033u + 13u * i;
            list[i] = {id, Mix(1.8f, 4.3f, RainNoise(id + 2)), RainNoise(id + 1), Mix(1.6f, 3.1f, RainNoise(id + 7))};
        }
        return list;
    }();
    return specs;
}

void PanelRain(double time) {
    // This inset stays inside the rounded glass even at the four corners.
    constexpr float inset = 9.f;
    const ImU32 tint = prefs.light ? Blend(kThemes[prefs.theme].dark, IM_COL32(44, 96, 119, 255), .55f)
                                   : Blend(kThemes[prefs.theme].accents[0], IM_COL32(229, 248, 255, 255), .8f);
    for (const PanelDropSpec& spec : PanelDropSpecs()) {
        const auto drop = RaindropCycle(spec.id, spec.totalTime, spec.phaseOffset, time);
        const float impactX = Mix(-185.f, kWidth - inset, RainNoise(drop.seed + 4));
        const ImVec2 impact(impactX, spec.ground);
        if (drop.age < spec.fallTime) {
            // Sample the gust at impact so a streak keeps its heading for the whole flight.
            const float gust = static_cast<float>(std::sin((time + spec.fallTime - drop.age) * .92));
            const float slant = .19f + .085f * gust + .045f * RainNoise(drop.seed + 5);
            const float headY = spec.ground - (spec.fallTime - drop.age) * spec.speed;
            // Clip the slanted path in glass coordinates, before the panel is bent and projected.
            const float top = std::max({headY - spec.length, inset, spec.ground + (impactX - (kWidth - inset)) / slant});
            const float bottom = std::min(headY, spec.ground + (impactX - inset) / slant);
            if (bottom <= top) continue;
            auto pointAt = [&](float y) { return ImVec2(impactX + (spec.ground - y) * slant, y); };
            RainStreak(pointAt(top), pointAt(bottom), Ink(tint, spec.alpha), spec.width);
        } else if (spec.layer > 0 && impactX > inset + 22.f && impactX < kWidth - inset - 22.f) {
            const float t = (drop.age - spec.fallTime) / spec.splashTime;
            const float radius = 1.f + spec.splashRadius * t * (2.f - t);
            const ImU32 reflection = Ink(IM_COL32(52, 92, 119, 128), (1.f - t) * spec.depth);
            EllipseStroke<20>(impact + ImVec2(0, 1.f), radius, radius * .21f, reflection);
            EllipseStroke<20>(impact, radius, radius * .21f, Ink(tint, (1.f - t) * .67f));
            if (spec.layer == 2 && t < .48f) {
                const float hop = t / .48f;
                const ImVec2 spray(9.f * hop, -22.f * hop * (1.f - hop));
                const ImU32 glint = Ink(tint, .80f * (1.f - hop));
                CircleFilled<8>(impact + spray, 1.2f, glint);
                CircleFilled<8>(impact + ImVec2(-spray.x, spray.y * .72f), 1.f, glint);
            }
        }
    }
}

void GlassRain(double time) {
    const ImU32 edge = prefs.light ? IM_COL32(45, 84, 98, 200) : IM_COL32(8, 29, 40, 194);
    const ImU32 track = prefs.light ? IM_COL32(90, 144, 157, 153) : IM_COL32(185, 224, 233, 135);
    for (const GlassBeadSpec& spec : GlassBeadSpecs()) {
        const auto bead = RaindropCycle(spec.id, spec.period, spec.phaseOffset, time);
        const float phase = bead.age / spec.period;
        const float alpha = std::clamp(std::min(phase * 10.f, (1.f - phase) * 7.f), 0.f, 1.f);
        if (alpha <= 0.f) continue;
        const float pinned = Mix(.14f, .43f, RainNoise(bead.seed + 3));
        const float slide = std::max(0.f, (phase - pinned) / (1.f - pinned));
        const float travel = Mix(50.f, 176.f, RainNoise(bead.seed + 4));
        const ImVec2 origin(Mix(22.f, kWidth - 22.f, RainNoise(bead.seed + 5)),
                            Mix(16.f, kHeight - 16.f - travel, RainNoise(bead.seed + 6)));
        const ImVec2 head = origin + ImVec2(3.8f * std::sin(slide * 4.f) - 5.f * slide, travel * slide * slide);
        const float radius = spec.radiusBase * Mix(.62f, 1.f, std::min(phase / pinned, 1.f));
        const float trail = std::min(head.y - origin.y, slide * 35.f);
        if (trail > 1.f) RainStreak(head - ImVec2(-.04f, 1.f) * trail, head, Ink(track, alpha), radius * .78f);
        EllipseFilled<12>(head, radius * .84f, radius * (1.f + .35f * slide), Ink(edge, alpha * .83f));
        CircleFilled<8>(head + ImVec2(-.23f, -.39f) * radius, radius * .46f,
                        Ink(IM_COL32(232, 250, 255, 222), alpha));
    }
}

void DrawRipples(float dt) {
    for (Ripple& ripple : ripples) {
        if (ripple.age >= .5f) continue;
        ripple.age += dt;
        const float t = std::clamp(ripple.age / .5f, 0.f, 1.f);
        const float radius = Mix(4.f, 36.f, 1.f - (1.f - t) * (1.f - t));
        dl->AddCircle(ripple.center, radius, Ink(colors.accent, (1.f - t) * .62f), 36, 1.3f);
        for (int i = 0; i < 6; ++i) {
            const float angle = 1.0472f * i + .32f;
            Dot(ripple.center + ImVec2(std::cos(angle), std::sin(angle)) * radius * 1.12f, 1.7f * (1.f - t), Alpha(colors.accent, 1.f - t));
        }
    }
}

void DrawToast() {
    if (toastReveal < .002f) return;
    const float a = toastReveal;
    const float width = TextWidth(12, toast.c_str()) + 56.f;
    const Rect r(kContent + (kRight - kContent - width) * .5f, 578 + 12.f * (1.f - a), width, 28);
    Fill(r, Alpha(Blend(IM_COL32(12, 22, 35, 255), IM_COL32(246, 253, 255, 255), visualMotion.light), a * .96f), 14.f);
    Stroke(r, Alpha(colors.line, a), 14.f);
    Dot(r.a + ImVec2(16, 14), 3.2f, Alpha(colors.accent, a));
    Text(r.a + ImVec2(29, 7), 12.f, Alpha(colors.text, a), toast.c_str());
}

struct PanelPose {
    Projection projection;
    ImVec2 rounding; // Rounded source mesh, subsequently tapered into a drop.
    float details, fold;
};

PanelPose MakePanelPose(ImVec2 size) {
    const float fit = std::min(size.x / kWidth, size.y / kHeight);
    const float scale = (7.f / 8.f) * fit * (.86f + (paintMenu - 100.f) * .0056f);
    const float t = 1.f - reveal;
    const float fold = Smooth(0.f, kGatherEnd, t);
    const float radius = kHeight * scale * .05f;
    const float flight = std::clamp((t - kLaunch) / (kImpact - kLaunch), 0.f, 1.f);
    const float load = Smooth(kGatherEnd, kLaunch, t) * (1.f - Smooth(0.f, .28f, flight));
    const float stretch = std::sin(IM_PI * flight) * .15f;
    const float squash = 1.f + .16f * load - stretch;
    const float w = Mix(kWidth * scale, 2.f * radius, fold) * squash;
    const float h = Mix(kHeight * scale, 2.f * radius, fold) / squash;
    const float arc = flight * (1.70f - .70f * flight);
    const ImVec2 center(size.x * .5f, Mix(size.y * .5f, -radius - 2.f, arc) + .38f * radius * load);
    const float plane = 1.f - Smooth(0.f, .22f, t);
    const float yaw = tilt.x * plane, pitch = tilt.y * plane, roll = yaw * .067f;
    const float round = Smooth(.105f, kGatherEnd, t);
    return {Projection{center, scale, std::cos(yaw), std::sin(yaw), std::cos(pitch), std::sin(pitch),
                       std::cos(roll), std::sin(roll), {w / (kWidth * scale), h / (kHeight * scale)}},
            {Mix(kCorner, kCenter.x - .01f, round), Mix(kCorner, kCenter.y - .01f, round)},
            1.f - Smooth(.006f, .115f, t), fold};
}

// Anchor the crests where the drop exits. Reversing the playhead contracts these same rings.
void DrawEdgeWave(ImVec2 size, float phase) {
    const ImVec2 origin(size.x * .5f, 0.f);
    const float span = std::min(size.x * .43f, size.y * .64f);
    for (int i = 0; i < 3; ++i) {
        const float delay = i * .15f;
        const float p = (phase - delay) / (1.f - delay);
        if (p <= 0.f || p >= 1.f) continue;
        const float front = 1.f - (1.f - p) * (1.f - p);
        const float rx = span * (.025f + front * (1.f - .14f * i));
        const float ry = rx * (.23f + .025f * i);
        const float fade = Smooth(0.f, .075f, p) * (1.f - Smooth(.14f, 1.f, p));
        const float width = std::clamp(size.y / 520.f, .9f, 3.8f) * (1.8f - .70f * p);
        auto crest = [&](float offset, ImU32 color, float thickness) {
            for (int j = 0; j <= 64; ++j) {
                const float a = (IM_PI / 64.f) * j;
                dl->PathLineTo(origin + ImVec2(std::cos(a) * rx, std::sin(a) * ry + offset));
            }
            dl->PathStroke(color, ImDrawFlags_None, thickness);
        };
        crest(width, Ink(Blend(colors.accent, IM_COL32(12, 38, 54, 255), .78f), fade * .40f), width * 1.75f);
        crest(0.f, Ink(Blend(colors.accent, IM_COL32(229, 252, 255, 255), .58f),
                       fade * (.92f - .17f * i)), width);
    }
}

void DrawMorphSurface(const PanelPose& pose) {
    const Projection& project = pose.projection;
    const float fold = pose.fold;
    const Rect body(0, 0, kWidth, kHeight);
    const ImU32 water = Blend(colors.surface, colors.accent, .73f);
    const ImU32 pearl = Blend(colors.accent, IM_COL32(238, 253, 255, 255), .83f);
    const float gatherLight = Smooth(.04f, .42f, fold) * (1.f - Smooth(.68f, 1.f, fold));
    const float pull = .22f * gatherLight * Smooth(.10f, .16f, 1.f - reveal);
    const float drop = Smooth(.50f, .96f, fold);
    auto droplet = [&](ImVec2 p) {
        const ImVec2 n = (p - kCenter) / kCenter;
        // Taper the upper cap to a point, retaining the round lower bowl.
        const float width = 1.3f * std::sqrt(std::max(0.f, (n.y + 1.f) * .5f));
        return kCenter + ImVec2(n.x * Mix(1.f, width, drop),
                               n.y - .30f * drop * (1.f - n.y)) * kCenter;
    };
    auto point = [&](ImVec2 p) {
        const ImVec2 q = (p - kCenter) / kCenter;
        // Pull each corner in ahead of the edge midpoints, rather than shrinking a rigid box.
        const float xy = q.x * q.y;
        return project.Forward(droplet(p + (kCenter - p) * (pull * xy * xy)) + jelly.Displacement(p) * (1.f - fold));
    };
    auto outline = [&] {
        RoundedOutline(body, pose.rounding, pull > .001f || jelly.Bent(), [&](ImVec2 p, ImVec2 normal) {
            dl->PathLineTo(point(p + ImVec2(normal.x * pose.rounding.x, normal.y * pose.rounding.y)));
        });
    };
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    const ImU32 deep = Blend(colors.surface, water, .34f), lit = Blend(water, pearl, .52f);
    const float glass = Smooth(.03f, .60f, fold);
    const float opacity = Mix(Mix(.94f, .92f, visualMotion.light), .95f, glass);
    MeshRect(body, pose.rounding, ImDrawFlags_RoundCornersAll, [&](ImVec2 p) {
        const ImVec2 n = (p - kCenter) / kCenter;
        const float nz = std::sqrt(std::max(0.f, 1.f - ImLengthSqr(n)));
        const float light = std::clamp(.20f + .53f * nz - .33f * n.x - .43f * n.y, 0.f, 1.f);
        const float seam = std::max(0.f, 1.f - 6.f * std::abs(std::abs(n.x) - std::abs(n.y)));
        const ImU32 material = Blend(Blend(deep, lit, light), pearl, .14f * gatherLight * seam * seam);
        return ImDrawVert{point(p), uv, Ink(Blend(colors.surface, material, glass), opacity)};
    });
    outline();
    dl->PathStroke(Ink(Blend(IM_COL32(231, 241, 250, 255), pearl, fold), .86f),
                   ImDrawFlags_Closed, std::clamp(1.55f * project.scale, 1.f, 3.f));

    // Each corner carries a reflection inward along its own diagonal, until the four merge.
    if (gatherLight > .003f) {
        for (int sx : {-1, 1}) for (int sy : {-1, 1}) {
            const ImVec2 tip = kCenter + ImVec2(sx * (kCenter.x - .31f * pose.rounding.x),
                                                sy * (kCenter.y - .31f * pose.rounding.y));
            const ImVec2 tail = ImLerp(tip, kCenter, Mix(.10f, .46f, fold));
            for (int j = 0; j <= 12; ++j) {
                const float q = j / 12.f;
                ImVec2 p = ImLerp(tip, tail, q);
                p.y += sy * std::sin(IM_PI * q) * 24.f * fold;
                dl->PathLineTo(point(p));
            }
            dl->PathStroke(Ink(pearl, gatherLight * .36f), ImDrawFlags_None, std::clamp(project.scale * 1.6f, 1.f, 3.f));
        }
    }
    const float bead = Smooth(.54f, .99f, fold);
    if (bead > .002f) {
        const ImVec2 light = kCenter - ImVec2(.23f * kCenter.x, .29f * kCenter.y);
        const int first = dl->VtxBuffer.Size;
        EllipseFilled<40>(light, .59f * kCenter.x, .54f * kCenter.y, Ink(pearl, bead * .70f));
        for (int i = first; i < dl->VtxBuffer.Size; ++i) {
            ImDrawVert& v = dl->VtxBuffer[i];
            const float d = (v.pos.x - light.x) / kCenter.x + (v.pos.y - light.y) / kCenter.y;
            v.col = Alpha(v.col, 1.f - Smooth(-.71f, .32f, d));
            v.pos = point(v.pos);
        }
        for (int j = 0; j <= 18; ++j) {
            const float a = IM_PI * (1.15f + .36f * j / 18.f);
            dl->PathLineTo(point(kCenter + ImVec2(std::cos(a) * .77f * kCenter.x, std::sin(a) * .78f * kCenter.y)));
        }
        dl->PathStroke(Ink(pearl, bead * .94f), ImDrawFlags_None,
                       std::max(1.f, kCenter.y * project.scale * project.axes.y * .065f));
    }
}

} // namespace

void SetConfigDirectory(const char* path) {
    configPath.clear();
    if (path && *path) configPath = std::filesystem::path(path) / "lumen.conf";
}

void Initialize() {
    prefs = {};
    ReadConfig();
    page = 2;
    navigation = {};
    menuOpen = true;
    exitRequested = false;
    tilt = tiltVelocity = {};
    rotation = {};
    jelly = {};
    tilting = false;
    held = 0;
    reveal = 0.f;
    pageAge = 1.f;
    toastReveal = 0.f;
    paintMenu = prefs.menu;
    paintFont = prefs.font;
    paintOpacity = prefs.opacity;
    visualMotion = {};
    UpdateVisualMotion(0.f, true);
    clockTime = toastUntil = 0.f;
    ripples = {};
    art = {};
    sceneCache = {};
    navCache = {};
    ImGuiIO& io = ImGui::GetIO();
    io.Fonts->TexDesiredWidth = 2048;
    io.Fonts->Flags |= ImFontAtlasFlags_NoPowerOfTwoHeight;
    ImFontConfig fontConfig;
    fontConfig.FontDataOwnedByAtlas = true;
    fontConfig.OversampleH = 1;
    fontConfig.OversampleV = 1;
    fontConfig.RasterizerMultiply = 1.14f;
    static constexpr ImWchar all[] = {0x0020,0x00ff,0x2010,0x202f,0x3000,0x30ff,0x3400,0x9fff,0xff00,0xffef,0};
    static constexpr ImWchar body[] = {0x0020,0x007e,0x00b7,0x00b7,0x00d7,0x00d7,0x3001,0x3002,
        0x3400,0x9fff,0xff01,0xff01,0xff0c,0xff0c,0xff1a,0xff1a,0};
    static const auto titles = [] {
        ImFontGlyphRangesBuilder b;
        // Seeded from what is actually drawn. Every label is Latin now, so the
        // CJK seed string the original needed is gone; the ranges below still
        // cover any stray glyph the fonts happen to carry.
        b.AddText("Hardware BT / Breakpoint Build ?");
        for (const auto* name : kPageNames) b.AddText(name);
        for (const auto& theme : kThemes) b.AddText(theme.name);
        ImVector<ImWchar> result;
        b.BuildRanges(&result);
        return std::vector<ImWchar>(result.begin(), result.end());
    }();
    auto bake = [&](const auto& data, int pixels, float logical, const ImWchar* range) {
        fontConfig.RasterizerDensity = pixels / logical;
        ImFont* f = io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(data), sizeof(data), logical, &fontConfig, range);
        // This vendored ImGui copies non-owned inputs. Each face instead borrows the same
        // immutable, process-lifetime TTF; do not allocate or later free a copy per pixel size.
        io.Fonts->ConfigData.back().FontDataOwnedByAtlas = false;
        return f;
    };
    for (size_t i = 0; i < bodyFonts.size(); ++i) {
        bodyFonts[i] = bake(kFontMedium, kBodyBake[i], 19.f, i == kBodyFallback ? all : body);
    }
    for (size_t i = 0; i < displayFonts.size(); ++i) {
        displayFonts[i] = bake(kFontBold, kDisplayBake[i], 39.f, i == kDisplayFallback ? all : titles.data());
    }
    io.FontDefault = bodyFonts[kBodyFallback];
    LoadArtwork();
}

bool SetExpanded(bool expanded) {
    if (menuOpen == expanded) return false;
    menuOpen = expanded;
    CancelPointerCapture();
    rotation.glideLeft = 0.f;
    // Only change direction; the fold, flight and water all retrace the current pose.
    return true;
}

bool IsCollapsed() { return !menuOpen && reveal == 0.f; }
// Consumes the flag. In the original this ended the preview process; here
// the host maps it to closing the menu, which must fire once per press and
// not latch on forever.
bool ExitRequested() { const bool v = exitRequested; exitRequested = false; return v; }

// Live theme colours, so the top HUD can be drawn in the same palette as
// the menu instead of clashing with it. Plain unsigned so Panel.h stays
// free of an ImGui dependency.
Colors CurrentColors() {
    Colors c;
    c.panel  = colors.surface;
    c.card   = colors.card;
    c.accent = colors.accent;
    c.text   = colors.text;
    c.muted  = colors.muted;
    c.line   = colors.line;
    c.light  = prefs.light ? 1u : 0u;
    return c;
}

bool HitTest(float screenX, float screenY) {
    const ImVec2 size = ImGui::GetIO().DisplaySize;
    if (size.x <= 0.f || size.y <= 0.f) return false;
    const ImVec2 point(screenX, screenY);
    if (!PanelInteractive()) return false;
    // The visual panel is projected foreground geometry, not an ImGui window.
    const auto pose = MakePanelPose(size);
    const ImVec2 local = jelly.Unbend(pose.projection.Inverse(point));
    ImVec2 anchor;
    return Rect(0, 0, kWidth, kHeight).Contains(local) || EdgeAnchor(local, 0.f, anchor);
}

void Draw(bool previewBackground) {
    ImGuiIO& io = ImGui::GetIO();
    const float dt = std::clamp(io.DeltaTime, 0.f, .05f);
    const ImVec2 size = io.DisplaySize;
    if (size.x <= 0.f || size.y <= 0.f) return;
    clockTime += dt;
    pageAge += dt;
    // Engine -> mirror, so the widgets show what the engines actually hold
    // (the remote page and the config loader can change them behind us).
    PullHardwareState();
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) SetExpanded(!menuOpen);
    if (PanelInteractive()) {
        if (ImGui::IsKeyPressed(ImGuiKey_1, false)) SelectPage(0);
        if (ImGui::IsKeyPressed(ImGuiKey_2, false)) SelectPage(1);
        if (ImGui::IsKeyPressed(ImGuiKey_3, false)) SelectPage(2);
        if (ImGui::IsKeyPressed(ImGuiKey_4, false)) SelectPage(3);
        if (ImGui::IsKeyPressed(ImGuiKey_5, false)) SelectPage(4);
    }
    const bool hasPointer = !io.AppFocusLost && ImGui::IsMousePosValid(&io.MousePos);
    const bool pointerDown = ImGui::IsMouseDown(0);
    const bool pointerReleased = ImGui::IsMouseReleased(0);
    reveal = std::clamp(reveal + (menuOpen ? dt : -dt) / kTransitionSeconds, 0.f, 1.f);
    paintMenu = Ease(paintMenu, prefs.menu, 21.f, dt);
    paintFont = Ease(paintFont, prefs.font, 21.f, dt);
    paintOpacity = Ease(paintOpacity, prefs.opacity, 21.f, dt);
    toastReveal = Ease(toastReveal, toastUntil > clockTime ? 1.f : 0.f, toastUntil > clockTime ? 23.f : 14.f, dt);
    UpdateVisualMotion(dt);
    dl = ImGui::GetForegroundDrawList();
    uiAlpha = 1.f;
    if (previewBackground) Scene(size);
    // A fresh press cannot belong to a previous gesture (e.g. after input loss).
    if (!hasPointer || ImGui::IsMouseClicked(0)) CancelPointerCapture();
    if (reveal == 0.f) {
        jelly = {};
        rotation = {};
        navigation = {};
        navigation.position = static_cast<float>(page);
        tilt = tiltVelocity = {};
        return;
    }
    if (1.f - reveal >= kImpact) {
        uiAlpha = paintOpacity / 100.f;
        DrawEdgeWave(size, (1.f - reveal - kImpact) / (1.f - kImpact));
        return;
    }

    if (!pointerDown) jelly.grabbed = false;
    StepRotation(io.MousePos, pointerDown, pointerReleased, io.DeltaTime, dt);
    const PanelPose pose = MakePanelPose(size);
    const Projection& project = pose.projection;
    StepJelly(project, io.MousePos, dt);
    SetTextProjection(project);
    localMouse = hasPointer ? jelly.Unbend(project.Inverse(io.MousePos)) : ImVec2(-1000.f, -1000.f);
    const bool touch = (io.ConfigFlags & ImGuiConfigFlags_IsTouchScreen) != 0;
    ImVec2 edge;
    const bool canGrabEdge = PanelInteractive() && hasPointer &&
        EdgeAnchor(localMouse, touch ? std::clamp(28.f / project.scale, 24.f, 43.f) : 25.f, edge);
    if (!touch && (jelly.grabbed || (canGrabEdge && !tilting))) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
    pointerConsumed = false;
    const bool full = reveal == 1.f;
    uiAlpha = paintOpacity / 100.f * pose.details;
    if (uiAlpha > .001f) {
        CastShadow(project);
        Sidewall(project);
    }
    if (!full) {
        uiAlpha = paintOpacity / 100.f;
        DrawMorphSurface(pose);
    }
    if (pose.details <= .001f) return;
    uiAlpha = pose.details * paintOpacity / 100.f;
    const int first = dl->VtxBuffer.Size;
    Shell(full);
    if (visualMotion.rain > .002f) {
        const float saved = uiAlpha;
        uiAlpha *= visualMotion.rain;
        const double time = ImGui::GetTime();
        PanelRain(time);
        GlassRain(time);
        uiAlpha = saved;
    }
    ImGui::Begin("##lumen_input", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground |
        ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoSavedSettings);
    Sidebar(dt);
    const float fade = Smooth(0.f, .16f, pageAge);
    uiAlpha *= Mix(.78f, 1.f, fade);
    const float entry = 8.f * (1.f - fade);
    const int bodyFirst = dl->VtxBuffer.Size;
    localMouse.y -= entry;
    Heading();
    switch (page) {
        case 1:  AimPage();      break;
        case 2:  EspPage();      break;
        case 3:  MiscPage();     break;
        case 4:  SettingsPage(); break;
        default: HomePage();     break;
    }
    {
        Text({kContent, 529}, 11.f, colors.quiet, "Drag empty space to rotate . release to settle");
        Line({kContent, 563}, {kRight, 563}, colors.line);
    }
    localMouse.y += entry;
    if (entry > .001f) {
        for (int i = bodyFirst; i < dl->VtxBuffer.Size; ++i) dl->VtxBuffer[i].pos.y += entry;
    }
    ImGui::End();
    uiAlpha = pose.details;
    DrawRipples(dt);
    DrawToast();
    project.TransformRange(dl->VtxBuffer.Data + first, dl->VtxBuffer.Size - first, jelly);
    if (PanelInteractive() && ImGui::IsMouseClicked(0) && !pointerConsumed) {
        if (canGrabEdge) {
            if (!jelly.Bent()) jelly.anchor = edge;
            jelly.nextAnchor = edge;
            jelly.pointerStart = io.MousePos;
            jelly.startingOffset = jelly.offset;
            jelly.grabbed = true;
        } else if (prefs.perspective && Rect(0, 0, kWidth, kHeight).Contains(localMouse)) {
            rotation = {};
            rotation.start = rotation.last = io.MousePos;
            rotation.startAngle = tilt - MotionTilt();
            rotation.scale = std::max(.05f, project.scale);
            tiltVelocity = {};
            tilting = true;
        }
    }
    if (pointerReleased) held = 0;
    // Mirror -> engine, once per frame and only for what changed.
    PushHardwareState();
}

void Shutdown() {
    navGlyphs.reset();
    sceneCache = {};
    navCache = {};
    bodyFonts = {};
    displayFonts = {};
    textGrid = {};
    dl = nullptr;
    art = {};
}

void SetMotion(float x, float y, bool available) {
    motionAvailable = available;
    motionValue = {std::clamp(x, -1.f, 1.f), std::clamp(y, -1.f, 1.f)};
}

void SetPreview(int selectedPage, int theme, int light) {
    if (selectedPage >= 0 && selectedPage < 3) {
        page = selectedPage;
        navigation = {};
        navigation.position = static_cast<float>(page);
    }
    if (theme >= 0 && theme < 3) prefs.theme = theme;
    if (light == 0 || light == 1) prefs.light = light == 1;
    UpdateVisualMotion(0.f, true);
    reveal = 1.f;
}

int FrameRateLimit() { return prefs.fps; }

} // namespace panel
