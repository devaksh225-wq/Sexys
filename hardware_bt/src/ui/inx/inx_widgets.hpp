#pragma once
// ============================================================
// inx_widgets.hpp -- InvisibleX's menu widgets and easings
// ============================================================
// Ported from InvisibleX so this build's menu looks and feels like that
// one: ImGui::Checkbox1 is its toggle switch, and the switch's size,
// height, slide easing, knob squash and lit-track gradient are that
// widget's own, unchanged.
//
// Deliberately a header in this project rather than an edit to the
// vendored ImGui sources (INX keeps it inside imgui_widgets.cpp). Adding
// a function to the ImGui namespace from outside is legal, the vendored
// tree stays pristine and diffable against upstream, and nothing here is
// lost the next time ImGui is updated.
//
// It uses ImGui internals (GImGui, LastActiveId, per-window IDs) for the
// slide animation, exactly as the original does, hence imgui_internal.h.

#define IMGUI_DEFINE_MATH_OPERATORS
#include "imgui.h"
#include "imgui_internal.h"

#include <cmath>

// Set by the application so a switch can make a sound. Left null, nothing
// happens -- same hook the original exposes, and nothing here depends on
// any audio code.
inline void (*GImGuiToggleSound)(bool on) = nullptr;

namespace ImGui {

inline bool Checkbox1(const char* str_id, bool* v)
{
    bool ret = false;
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* draw_list = ImGui::GetWindowDrawList();

    // Switch size follows the current font so it scales with the UI. It was
    // a fixed 36 px, which looked oversized next to the label on a scaled
    // panel and undersized on a large one.
    float switch_height = ImMax(26.0f, ImGui::GetFontSize() * 1.45f);
    float switch_width = switch_height * 1.75f;
    float switch_radius = switch_height * 0.5f;

    const float text_switch_spacing = 22.0f; // 文字和开关间距
    ImVec2 text_size = ImGui::CalcTextSize(str_id);
    float line_height = ImMax(switch_height, text_size.y);

    // 左侧文字
    ImVec2 text_pos = ImVec2(p.x, p.y + (line_height - text_size.y) * 0.5f);
    draw_list->AddText(text_pos, IM_COL32(255, 255, 255, 255), str_id);

    // 开关框位置
    ImVec2 switch_pos = ImVec2(p.x + text_size.x + text_switch_spacing, p.y + (line_height - switch_height) * 0.5f);
    ImVec2 click_area_size = ImVec2(text_size.x + text_switch_spacing + switch_width, line_height);

    // 点击区域
    ImGui::InvisibleButton(str_id, click_area_size);
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
    {
        *v = !*v;
        ret = true;
        if (GImGuiToggleSound) GImGuiToggleSound(*v);
        GImGui->LastActiveId = GImGui->CurrentWindow->GetID(str_id);
        GImGui->LastActiveIdTimer = 0.0f;
    }

    // Slide animation. The raw timer is linear, which reads as a mechanical
    // jump; easing it out makes the knob leave quickly and settle softly.
    ImGuiContext& gg = *GImGui;
    const float ANIM_SPEED = 0.20f;   // a touch longer, so the ease is visible
    ImGuiID id = gg.CurrentWindow->GetID(str_id);
    float anim_progress = 0.0f;

    if (gg.LastActiveId == id)
    {
        const float t = ImSaturate(gg.LastActiveIdTimer / ANIM_SPEED);
        const float eased = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);  // ease-out cubic
        anim_progress = *v ? eased : 1.0f - eased;
    }
    else
    {
        anim_progress = *v ? 1.0f : 0.0f;
    }

    // Knob squash: widest mid-travel, round at both ends, so the movement
    // reads as one flowing motion rather than a dot being teleported.
    const float travel = 1.0f - ImFabs(anim_progress * 2.0f - 1.0f);  // 0..1..0

    // Track colours come from the palette the rest of the menu uses. On is a
    // horizontal red -> ember gradient rather than a flat fill, with a soft
    // glow underneath, so an enabled switch reads as lit, not just coloured.
    const ImVec2 sw_max = ImVec2(switch_pos.x + switch_width, switch_pos.y + switch_height);

    ImVec4 bgOff = ImVec4(38/255.0f, 39/255.0f, 50/255.0f, 1.0f);   // #262732
    draw_list->AddRectFilled(switch_pos, sw_max, ImGui::GetColorU32(bgOff), switch_radius);

    if (anim_progress > 0.001f)
    {
        // Glow: concentric rounded rects, faintest first. Scaled by the
        // animation so it grows in with the slide rather than popping.
        for (int gi = 3; gi >= 1; --gi)
        {
            const float o  = (float)gi * 2.0f;
            const int   ga = (int)(16.0f * (float)(4 - gi) * anim_progress);
            if (ga <= 0) continue;
            draw_list->AddRectFilled(ImVec2(switch_pos.x - o, switch_pos.y - o),
                                     ImVec2(sw_max.x + o, sw_max.y + o),
                                     IM_COL32(232, 38, 58, ga), switch_radius + o);
        }

        const int   A  = (int)(255.0f * anim_progress);
        const ImU32 cL = IM_COL32(232,  38,  58, A);   // #E8263A core red
        const ImU32 cR = IM_COL32(255, 110,  80, A);   // #FF6E50 ember

        // Rounded ends drawn flat, straight middle drawn as the gradient:
        // AddRectFilledMultiColor cannot round its corners.
        draw_list->AddRectFilled(switch_pos, ImVec2(switch_pos.x + switch_radius * 2.0f, sw_max.y),
                                 cL, switch_radius);
        draw_list->AddRectFilled(ImVec2(sw_max.x - switch_radius * 2.0f, switch_pos.y), sw_max,
                                 cR, switch_radius);
        draw_list->AddRectFilledMultiColor(
            ImVec2(switch_pos.x + switch_radius, switch_pos.y),
            ImVec2(sw_max.x - switch_radius, sw_max.y),
            cL, cR, cR, cL);
    }

    // 白色圆形滑块
    const float ball_x = switch_pos.x + switch_radius +
                         anim_progress * (switch_width - switch_radius * 2.0f);
    const float ball_y = switch_pos.y + switch_radius;
    const float ball_r = switch_radius - 2.5f;
    const ImU32 ballColor = IM_COL32(255, 255, 255, 255);

    // Stretched along the direction of travel by up to 35% at the midpoint.
    const float stretch = 1.0f + 0.35f * travel;
    const float halfW   = ball_r * stretch;
    const float halfH   = ball_r / (1.0f + 0.14f * travel);
    draw_list->AddRectFilled(ImVec2(ball_x - halfW, ball_y - halfH),
                             ImVec2(ball_x + halfW, ball_y + halfH),
                             ballColor, halfH);

    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + line_height));
    return ret;
}

} // namespace ImGui

// ── Easings and the soft shadow the panel draws with ────────
// Verbatim from InvisibleX's SourceMenu: the window open/close animation
// is built out of these, so keeping the same curves keeps the same feel.
// InvisibleX's panel colours, verbatim -- the premium-red theme.
#define COL_ACCENT(a)        IM_COL32(255,  45,  45, (a))   // #FF2D2D premium red
#define COL_ACCENT_HOVER(a)  IM_COL32(255,  77,  77, (a))   // #FF4D4D red hover
#define COL_ACCENT_DEEP(a)   IM_COL32(170,  22,  22, (a))   // #AA1616 deep red
#define COL_PANEL(a)         IM_COL32( 20,  20,  20, (a))   // #141414 glass panel
#define COL_CARD(a)          IM_COL32( 26,  26,  26, (a))   // #1A1A1A card surface
#define COL_CARD_INNER(a)    IM_COL32( 15,  15,  15, (a))   // #0F0F0F inner card
#define COL_BTN_IDLE(a)      IM_COL32( 38,  38,  38, (a))   // #262626 inactive button
#define COL_TOGGLE_OFF(a)    IM_COL32( 42,  42,  42, (a))   // #2A2A2A toggle off
#define COL_TXT_HI(a)        IM_COL32(255, 255, 255, (a))   // primary text
#define COL_TXT_MID(a)       IM_COL32(165, 165, 165, (a))   // secondary text
#define COL_TXT_LOW(a)       IM_COL32(115, 115, 115, (a))   // muted text
#define COL_SHADOW(a)        IM_COL32(  0,   0,   0, (a))   // soft shadow
#define COL_HAIRLINE(a)      IM_COL32( 48,  48,  48, (a))   // subtle border

// Verbatim from InvisibleX's SourceMenu, signature included -- four
// stacked translucent rects, faintest outermost.
static inline void SM_SoftShadow(ImDrawList* dl, ImVec2 a, ImVec2 b,
                                 float rnd, float alpha) {
    for (int i = 4; i >= 1; --i) {
        float o = (float)i * 3.0f;
        int   al = (int)((10.0f - i * 1.6f) * alpha);
        if (al <= 0) continue;
        dl->AddRectFilled(ImVec2(a.x - o, a.y - o), ImVec2(b.x + o, b.y + o),
                          COL_SHADOW(al), rnd + o);
    }
}

static inline float SM_Lerp(float a, float b, float t) { return a + (b - a) * t; }

static inline float EaseInOutQuad(float t) {
    return t < 0.5f ? 2.0f * t * t : 1.0f - powf(-2.0f * t + 2.0f, 2.0f) * 0.5f;
}

static inline float EaseOutBack(float t) {
    const float c1 = 1.70158f, c3 = c1 + 1.0f;
    const float u = t - 1.0f;
    return 1.0f + c3 * u * u * u + c1 * u * u;
}
