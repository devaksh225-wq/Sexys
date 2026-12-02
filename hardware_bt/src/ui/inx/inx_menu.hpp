#pragma once
// ============================================================
// inx_menu.hpp -- InvisibleX's menu, with Hardware BT's functions
// ============================================================
// A port of InvisibleX's UI/SourceMenu.h.bak (the 37,452-byte one), which
// is the file this was asked for. What comes across from it is the shell
// and the feel:
//
//   * the 860x560 glass panel: soft shadow, #141414 fill, hairline border,
//     26 px corners, scaled down uniformly to fit any display with a 3%
//     safe margin, then clamped so it can never leave the screen
//   * the premium-red palette (#FF2D2D accent and the rest), verbatim
//   * the five tabs in the header -- Home, ESP, Aim, Exploit, Config --
//     with the same pill geometry (62x34 at scale 1, 8 px gaps, 18 px
//     radius, accent fill on the active one) and the round close button
//   * ImGui::Checkbox1, its toggle switch, with that widget's own size,
//     height, slide easing, knob squash and lit-track gradient
//     (src/ui/inx/inx_widgets.hpp)
//   * its licence-locked page treatment
//
// What does NOT come across is INX's function set, because the ask was
// its UI with THIS binary's functions. So every control below is wired to
// Hardware BT's own state -- the HWBP aim engine, this project's ESP
// config, and its misc features -- and INX's Misc page is the Exploit tab
// here, holding the misc functions.
//
// Where INX had a control this build does not have (Aim Silent, 360
// Alert, Show Aim Line), there is no stand-in invented for it; the page
// shows this build's equivalent instead, or nothing. Where this build has
// controls INX's page lacked (Visible Check, Head Dot, Bot Tag, Tracer,
// Info Bar, Crosshair, Neck/Chest bones), those are present, because they
// exist here and the point is to drive this binary.
//
// Rendered only while bar::g_open, the same flag the pill and the volume
// key already drive, so opening and closing the menu is unchanged.

#define IMGUI_DEFINE_MATH_OPERATORS
#include "imgui.h"
#include "imgui_internal.h"

#include "inx_widgets.hpp"
#include "../cfg.hpp"
#include "../bar.hpp"
#include "../../func/hwbp_aim.hpp"
#include "../../func/misc.hpp"
#include "ix_features.h"

#include <cstdio>
#include <cmath>

namespace inx {

// Design size of the panel, from the source file.
constexpr float SM_W = 860.0f;
constexpr float SM_H = 560.0f;

inline int   g_page = 0;      // 0 Home, 1 ESP, 2 Aim, 3 Exploit, 4 Config
inline float g_scale = 1.0f;  // set each frame from the fitted panel width

// ── Section heading inside a page ───────────────────────────
inline void Heading(const char* text) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float  fs = 22.0f * g_scale;
    dl->AddText(NULL, fs, at, COL_ACCENT(255), text);
    ImGui::Dummy(ImVec2(0.0f, fs + 8.0f * g_scale));
}

inline void Note(const char* text) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float  fs = 17.0f * g_scale;
    dl->AddText(NULL, fs, at, COL_TXT_LOW(255), text);
    ImGui::Dummy(ImVec2(0.0f, fs + 6.0f * g_scale));
}

// ── Licence-locked page, INX's own treatment ────────────────
inline void LockedPage(const char* what) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 at = ImGui::GetCursorScreenPos();
    char msg[64];
    std::snprintf(msg, sizeof(msg), "%s locked", what);
    dl->AddText(NULL, 30.0f * g_scale, at, COL_ACCENT(255), msg);
    ImGui::Dummy(ImVec2(0.0f, 42.0f * g_scale));
    Note("This feature is not enabled on your licence.");
}

// ── Aim engine helpers ──────────────────────────────────────
// The aim engine hands out a COPY of its settings, so a control has to
// read, change, then publish with configure(). Writing into the copy
// would change nothing at all.
inline bool AimToggle(const char* label, bool hwbp_aim::Settings::*field) {
    auto s = hwbp_aim::controller().settings();
    bool v = s.*field;
    if (ImGui::Checkbox1(label, &v)) {
        s = hwbp_aim::controller().settings();
        s.*field = v;
        hwbp_aim::controller().configure(s);
        return true;
    }
    return false;
}

inline bool AimSlider(const char* label, float hwbp_aim::Settings::*field,
                      float lo, float hi, const char* fmt) {
    auto s = hwbp_aim::controller().settings();
    float v = s.*field;
    ImGui::SetNextItemWidth(300.0f * g_scale);
    if (ImGui::SliderFloat(label, &v, lo, hi, fmt)) {
        s = hwbp_aim::controller().settings();
        s.*field = v;
        hwbp_aim::controller().configure(s);
        return true;
    }
    return false;
}

inline bool MiscToggle(const char* label, bool misc::Settings::*field) {
    auto s = misc::controller().settings();
    bool v = s.*field;
    if (ImGui::Checkbox1(label, &v)) {
        s = misc::controller().settings();
        s.*field = v;
        misc::controller().configure(s);
        return true;
    }
    return false;
}

// ── Target bone selector, INX's pill row ────────────────────
// INX's row had three modes (headshot / body / legit). This build has
// five, so the row carries five: the extra Neck and Chest are real
// choices here and dropping them to match INX's count would remove
// working functionality for the sake of a screenshot.
inline void BoneSelector() {
    static const char* kNames[5] = { "Head", "Neck", "Chest", "Body", "Legit" };

    auto s = hwbp_aim::controller().settings();
    int  cur = s.bone;
    if (cur < 0 || cur > 4) cur = 0;

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 base = ImGui::GetCursorScreenPos();
    const float  bw = 104.0f * g_scale, bh = 38.0f * g_scale, gap = 8.0f * g_scale;

    for (int i = 0; i < 5; ++i) {
        const ImVec2 mn(base.x + i * (bw + gap), base.y);
        const ImVec2 mx(mn.x + bw, mn.y + bh);
        const bool   on = (i == cur);
        dl->AddRectFilled(mn, mx, on ? COL_ACCENT(255) : COL_BTN_IDLE(235), 19.0f * g_scale);
        const float tw = ImGui::CalcTextSize(kNames[i]).x * g_scale;
        dl->AddText(NULL, 20.0f * g_scale,
                    ImVec2(mn.x + (bw - tw) * 0.5f, mn.y + bh * 0.5f - 10.0f * g_scale),
                    on ? COL_TXT_HI(255) : COL_TXT_MID(255), kNames[i]);
        ImGui::SetCursorScreenPos(mn);
        if (ImGui::InvisibleButton(kNames[i], ImVec2(bw, bh))) {
            auto w = hwbp_aim::controller().settings();
            w.bone = i;
            hwbp_aim::controller().configure(w);
            // func/silent.hpp reads the bone from cfg, not from the
            // engine, so both are set -- exactly what the old selector
            // did. Leaving cfg behind would also let main.cpp's
            // post-load sync put the engine back on Head next launch.
            cfg::aim::target_position = i;
        }
    }
    ImGui::SetCursorScreenPos(ImVec2(base.x, base.y + bh + 10.0f * g_scale));

    const char* hint = "Head: head shots.";
    if (cur == 1)      hint = "Neck: neck shots.";
    else if (cur == 2) hint = "Chest: chest shots.";
    else if (cur == 3) hint = "Body: 100% body, no head.";
    else if (cur == 4) hint = "Legit: 70% body / 30% head, per shot.";
    Note(hint);
}

// ── Pages ───────────────────────────────────────────────────
inline void PageHome() {
    Heading("Hardware BT");
    Note("Breakpoint-based. Offsets come from your licence.");
    ImGui::Dummy(ImVec2(0.0f, 8.0f * g_scale));
    Heading("Status");
    char line[96];
    const auto s = hwbp_aim::controller().settings();
    std::snprintf(line, sizeof(line), "Aimbot: %s    Silent Collider: %s",
                  s.x ? "on" : "off", s.y ? "on" : "off");
    Note(line);
    std::snprintf(line, sizeof(line), "FOV: %.0f    Range: %.0f m", s.fov, s.range);
    Note(line);
}

inline void PageEsp() {
    if (!ix_feat_esp()) { LockedPage("ESP"); return; }

    Heading("Visuals");
    ImGui::Checkbox1("Box",        &cfg::esp::box);
    ImGui::Checkbox1("Skeleton",   &cfg::esp::skeleton);
    ImGui::Checkbox1("Line",       &cfg::esp::line);
    ImGui::Checkbox1("Tracer",     &cfg::esp::tracer);
    ImGui::Checkbox1("Head Dot",   &cfg::esp::head_dot);
    ImGui::Checkbox1("Crosshair",  &cfg::esp::crosshair);
    ImGui::Checkbox1("FOV Circle", &cfg::esp::fov_circle);

    ImGui::Dummy(ImVec2(0.0f, 10.0f * g_scale));
    Heading("Information");
    ImGui::Checkbox1("Name",     &cfg::esp::name);
    ImGui::Checkbox1("Health",   &cfg::esp::health);
    ImGui::Checkbox1("Distance", &cfg::esp::distance);
    ImGui::Checkbox1("Weapon",   &cfg::esp::weapon);
    ImGui::Checkbox1("Bot Tag",  &cfg::esp::bot_tag);
    ImGui::Checkbox1("Info Bar", &cfg::esp::info_bar);

    ImGui::Dummy(ImVec2(0.0f, 10.0f * g_scale));
    Heading("Visible Check");
    ImGui::Checkbox1("Visible Check", &cfg::esp::visible_check);
    Note("Green: can be hit.  Red: behind cover.");

    ImGui::Dummy(ImVec2(0.0f, 10.0f * g_scale));
    Heading("Range");
    ImGui::SetNextItemWidth(300.0f * g_scale);
    ImGui::SliderFloat("Max Range", &cfg::esp::max_range, 1.0f, 1000.0f, "%.0f m");
}

inline void PageAim() {
    if (!ix_feat_aim()) { LockedPage("Aim"); return; }

    Heading("Aim");
    AimToggle("Aimbot",          &hwbp_aim::Settings::x);
    AimToggle("Silent Collider", &hwbp_aim::Settings::y);
    AimToggle("Draw FOV Circle", &hwbp_aim::Settings::draw_fov);

    ImGui::Dummy(ImVec2(0.0f, 10.0f * g_scale));
    Heading("Target Bone");
    BoneSelector();

    Heading("Tuning");
    AimSlider("FOV Range", &hwbp_aim::Settings::fov,   10.0f, 2000.0f, "%.0f");
    AimSlider("Range",     &hwbp_aim::Settings::range,  1.0f, 1000.0f, "%.0f m");
}

inline void PageExploit() {
    if (!ix_feat_exploit()) { LockedPage("Exploit"); return; }

    Heading("Weapon");
    MiscToggle("No Reload", &misc::Settings::no_reload);
    MiscToggle("No Recoil", &misc::Settings::no_recoil);

    ImGui::Dummy(ImVec2(0.0f, 10.0f * g_scale));
    Heading("Player");
    MiscToggle("Ghost Hack",  &misc::Settings::ghost_hack);
    MiscToggle("Ghost Float", &misc::Settings::ghost_float);
}

inline void PageConfig() {
    Heading("Config");
    Note("Saved to /data/local/tmp/neoFF.c");
    ImGui::Dummy(ImVec2(0.0f, 8.0f * g_scale));

    static float s_savedFor = 0.0f;
    if (ImGui::Button("Save", ImVec2(180.0f * g_scale, 44.0f * g_scale))) {
        if (cfg::save_config()) s_savedFor = 2.0f;
    }
    ImGui::Dummy(ImVec2(0.0f, 8.0f * g_scale));
    if (ImGui::Button("Load", ImVec2(180.0f * g_scale, 44.0f * g_scale))) {
        cfg::load_config();
        // The aim engine keeps its own copy of the bone, so a load has to
        // hand it over or the menu and the engine disagree until the
        // selector is touched.
        auto s = hwbp_aim::controller().settings();
        if (s.bone != cfg::aim::target_position) {
            s.bone = cfg::aim::target_position;
            hwbp_aim::controller().configure(s);
        }
        s_savedFor = 2.0f;
    }
    if (s_savedFor > 0.0f) {
        s_savedFor -= ImGui::GetIO().DeltaTime;
        Note("Done.");
    }
}

// ── The panel ───────────────────────────────────────────────
inline void RenderPanel() {
    if (!ui::bar::g_open) return;

    ImGuiIO& io = ImGui::GetIO();

    // Real visible screen. g_sw/g_sh are this project's own display
    // metrics; io.DisplaySize is the overlay surface, which on this
    // platform is a square of the long edge, so centring on it would push
    // the panel off the bottom of the display.
    float scrW = g_sw, scrH = g_sh;
    if (scrW < 1.0f || scrH < 1.0f) { scrW = io.DisplaySize.x; scrH = io.DisplaySize.y; }
    if (scrW < 1.0f || scrH < 1.0f) return;

    // Uniform fit: shrink the whole panel if the display is smaller than
    // the design size, keeping a 3% margin each side. Proportions are
    // untouched because every element derives from g_scale below.
    const float fitW = (scrW * 0.94f) / SM_W;
    const float fitH = (scrH * 0.94f) / SM_H;
    float fit = (fitW < fitH) ? fitW : fitH;
    if (fit > 1.0f) fit = 1.0f;

    const float PW = SM_W * fit, PH = SM_H * fit;
    const float rounding = 26.0f * fit;

    ImVec2 pos((scrW - PW) * 0.5f, (scrH - PH) * 0.5f);
    // Safe-area clamp: never leaves the visible display at any resolution.
    if (pos.x < 0.0f) pos.x = 0.0f;
    if (pos.y < 0.0f) pos.y = 0.0f;
    if (pos.x + PW > scrW) pos.x = scrW - PW;
    if (pos.y + PH > scrH) pos.y = scrH - PH;
    if (pos.x < 0.0f) pos.x = 0.0f;
    if (pos.y < 0.0f) pos.y = 0.0f;

    ImGui::SetNextWindowPos(pos);
    ImGui::SetNextWindowSize(ImVec2(PW, PH));
    ImGui::SetNextWindowBgAlpha(0.12f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, rounding);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));

    bool open = true;
    if (ImGui::Begin("HardwareBT", &open,
            ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
            ImGuiWindowFlags_NoMove     | ImGuiWindowFlags_NoBackground |
            ImGuiWindowFlags_NoScrollbar)) {

        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 p     = ImGui::GetWindowPos();
        const ImVec2 p_end = ImVec2(p.x + PW, p.y + PH);
        const float  scale = PW / SM_W;
        g_scale = scale;

        // Glass panel: soft shadow, fill, hairline border.
        SM_SoftShadow(dl, p, p_end, rounding, 1.0f);
        dl->AddRectFilled(p, p_end, COL_PANEL(242), rounding);
        dl->AddRect(p, p_end, COL_HAIRLINE(200), rounding, 0, 1.2f);

        // Header title, with the drop shadow the source draws.
        const float  titleSize = 44.0f * scale;
        const ImVec2 textPos(p.x + 40 * scale, p.y + 14 * scale);
        dl->AddText(NULL, titleSize, ImVec2(textPos.x + 2 * scale, textPos.y + 2 * scale),
                    IM_COL32(0, 0, 0, 50), "Hardware BT");
        dl->AddText(NULL, titleSize, textPos, COL_TXT_HI(255), "Hardware BT");

        // Tab bar -- the source's geometry.
        const float btnCenterY = p.y + 36 * scale;
        if (scale > 0.5f) {
            const float btnStartX = p.x + 300 * scale;
            const float btnW = 62 * scale, btnH = 34 * scale;
            static const char* kTabs[5] = { "Home", "ESP", "Aim", "Exploit", "Config" };
            for (int i = 0; i < 5; ++i) {
                const ImVec2 mn(btnStartX + i * (btnW + 8 * scale), btnCenterY - btnH * 0.5f);
                const ImVec2 mx(mn.x + btnW, mn.y + btnH);
                dl->AddRectFilled(mn, mx,
                    (i == g_page) ? COL_ACCENT(255) : COL_BTN_IDLE(235), 18 * scale);
                const float tw = ImGui::CalcTextSize(kTabs[i]).x * scale;
                dl->AddText(NULL, 20.0f * scale,
                            ImVec2(mn.x + (btnW - tw) * 0.5f, btnCenterY - 10 * scale),
                            (i == g_page) ? COL_TXT_HI(255) : COL_TXT_MID(255), kTabs[i]);
                ImGui::SetCursorScreenPos(mn);
                if (ImGui::InvisibleButton(kTabs[i], ImVec2(btnW, btnH))) g_page = i;
            }

            // Close button -- hands back to the same flag the pill uses,
            // so the pill and the volume key stay in step with the panel.
            const ImVec2 cc(p.x + PW - 38 * scale, btnCenterY);
            const float  cr = 15 * scale;
            dl->AddCircleFilled(cc, cr, COL_BTN_IDLE(235), 24);
            dl->AddLine(ImVec2(cc.x - 5 * scale, cc.y - 5 * scale),
                        ImVec2(cc.x + 5 * scale, cc.y + 5 * scale), COL_TXT_HI(230), 2.0f * scale);
            dl->AddLine(ImVec2(cc.x - 5 * scale, cc.y + 5 * scale),
                        ImVec2(cc.x + 5 * scale, cc.y - 5 * scale), COL_TXT_HI(230), 2.0f * scale);
            ImGui::SetCursorScreenPos(ImVec2(cc.x - cr, cc.y - cr));
            if (ImGui::InvisibleButton("##inx_close", ImVec2(cr * 2, cr * 2)))
                ui::bar::g_open = false;
        }

        // Content area: inside the panel, below the header, scrollable so
        // a long page still reaches its last control on a short display.
        const float padX = 40 * scale;
        const float topY = 86 * scale;
        ImGui::SetCursorScreenPos(ImVec2(p.x + padX, p.y + topY));
        ImGui::BeginChild("##inx_body",
                          ImVec2(PW - padX * 2.0f, PH - topY - 24 * scale),
                          false, ImGuiWindowFlags_NoBackground);

        switch (g_page) {
            case 1:  PageEsp();     break;
            case 2:  PageAim();     break;
            case 3:  PageExploit(); break;
            case 4:  PageConfig();  break;
            default: PageHome();    break;
        }

        ImGui::EndChild();
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
}

} // namespace inx
