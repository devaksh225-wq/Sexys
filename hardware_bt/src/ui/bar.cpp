#define IMGUI_DEFINE_MATH_OPERATORS
#include "bar.hpp"
#include "whitecloud_widgets.hpp"
#include "cfg.hpp"
#include "func/volume_key.hpp"
#include "game/data.hpp"
#include "lumen/Panel.h"
#include "imgui.h"
#include "imgui_internal.h"
#include <cmath>
#include <string>

extern float g_sw, g_sh;

namespace ui::bar {
    static float prog = 1.0f;

    void set_game_alpha(float a) { g_game_alpha = a; }
    float game_alpha() { return g_game_alpha; }

    void set_open(bool open) {
        g_open = open;
        g_alpha = open ? 1.0f : 0.0f;
    }

    void toggle() { set_open(!g_open); }

    static void render_bar_style(int play_count, int bot_count) {
        std::string play = std::to_string(play_count);
        std::string bot  = std::to_string(bot_count);

        float pxx = g_sw * 0.5f;
        float island_sz = wc::island_size;

        wc::WidgetState& logo          = wc::wh["logo"];
        wc::WidgetState& player_pos_wc = wc::wh["player_count_pos"];
        wc::WidgetState& island_width  = wc::wh["island_width"];
        wc::WidgetState& island_height = wc::wh["island_height"];

        float island_height_f = 75.0f * island_sz;

        if (g_open) {
            logo.end = 50.0f;
            player_pos_wc.end = 0.0f;
            wc::rounding_val = 25.0f;
        } else {
            logo.end = 0.0f;
            player_pos_wc.end = 45.0f;
            wc::rounding_val = 50.0f;
        }

        wc::Lerp(logo.beg, logo.end, 0.6f);
        wc::Lerp(player_pos_wc.beg, player_pos_wc.end, 0.1f);
        wc::Lerp(island_width.beg, island_width.end, 0.125f);
        wc::Lerp(island_height.beg, island_height.end, 0.125f);

        float island_width_val = island_width.beg;

        ImDrawList* fg = ImGui::GetForegroundDrawList();

        // ── Pill, in the menu's palette ──────────────────────
        // This used to be a flat #E1E1E1 slab with a hard 3.3px pure-white
        // border and saturated red/green numbers, which looked wrong in
        // front of the dark glass panel. It now takes its colours from the
        // live menu theme (panel::CurrentColors) and is built the same way
        // the panel's surfaces are: stacked translucent shadow rects, the
        // panel fill, then a hairline border -- so switching theme or
        // light/dark moves the pill with it.
        const panel::Colors pc = panel::CurrentColors();
        auto withAlpha = [](unsigned col, int a) {
            return (ImU32)((col & ~IM_COL32_A_MASK) | ((ImU32)a << IM_COL32_A_SHIFT));
        };
        const ImVec2 pillA{pxx - 95.0f * island_sz - island_width_val * island_sz, 35.0f * island_sz};
        const ImVec2 pillB{pxx + 95.0f * island_sz + island_width_val * island_sz, 35.0f * island_sz + island_height_f};
        const float  pillR = island_height_f * 0.5f;

        // Soft shadow: four rects, faintest outermost -- the panel's own
        // SM_SoftShadow shape, which is what makes it sit on the screen
        // instead of being pasted onto it.
        for (int i = 4; i >= 1; --i) {
            const float o = (float)i * 3.0f * island_sz;
            const int   a = (int)(10.0f - i * 1.6f);
            if (a <= 0) continue;
            fg->AddRectFilled({pillA.x - o, pillA.y - o}, {pillB.x + o, pillB.y + o},
                              IM_COL32(0, 0, 0, a), pillR + o);
        }
        fg->AddRectFilled(pillA, pillB, withAlpha(pc.panel, 242), pillR);
        fg->AddRect(pillA, pillB, withAlpha(pc.line, 200), pillR, 0, 1.4f * island_sz);
        // One accent hairline along the top edge, the same cue the panel
        // uses on its own lens.
        fg->AddLine({pillA.x + pillR, pillA.y + 1.4f * island_sz},
                    {pillB.x - pillR, pillA.y + 1.4f * island_sz},
                    withAlpha(pc.accent, 90), 1.2f * island_sz);

        // Text Display inside Island -- the number readout is gated by
        // counter_enabled, but the pill and its close label are not, so
        // there's always a way back into the menu.
        if (cfg::hud::counter_enabled && player_pos_wc.beg > 10.0f) {
            float font_sz = 50.0f * island_sz;
            ImVec2 textSize_play = ImGui::GetFont()->CalcTextSizeA(font_sz, FLT_MAX, -1, play.c_str(), NULL, NULL);
            fg->AddText(NULL, font_sz,
                ImVec2(pxx - (textSize_play.x * 0.5f) - (player_pos_wc.beg) * island_sz,
                       (74.0f) * island_sz - (textSize_play.y * 0.5f)),
                withAlpha(pc.accent, 255), play.c_str());

            ImVec2 textSize_bot = ImGui::GetFont()->CalcTextSizeA(font_sz, FLT_MAX, -1, bot.c_str(), NULL, NULL);
            fg->AddText(NULL, font_sz,
                ImVec2(pxx - (textSize_bot.x * 0.5f) + (player_pos_wc.beg) * island_sz,
                       (74.0f) * island_sz - (textSize_bot.y * 0.5f)),
                withAlpha(pc.muted, 235), bot.c_str());
        } else if (logo.beg > 5.0f) {
            std::string bynh = "Hardware BT";
            float font_sz = (logo.beg) * island_sz;
            ImVec2 textSize_bynh = ImGui::GetFont()->CalcTextSizeA(font_sz, FLT_MAX, -1, bynh.c_str(), NULL, NULL);
            fg->AddText(NULL, font_sz,
                ImVec2(pxx - (textSize_bynh.x * 0.5f),
                       (73.5f) * island_sz - (textSize_bynh.y * 0.5f)),
                withAlpha(pc.text, 240), bynh.c_str());
        }

        // Exact Click Touch Region Window - sized precisely to the pill to avoid overlapping menu
        float pill_total_w = (95.0f + island_width_val) * island_sz * 2.0f;
        float pill_total_h = island_height_f;
        ImVec2 childWindowSize = ImVec2(pill_total_w, pill_total_h);
        ImVec2 childWindowPos  = ImVec2(pxx - (pill_total_w * 0.5f), 35.0f * island_sz);
        ImGui::SetNextWindowPos(childWindowPos);
        ImGui::SetNextWindowSize(childWindowSize);

        ImVec4 transparentColor = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, transparentColor);
        ImGui::PushStyleColor(ImGuiCol_Border, transparentColor);
        ImGui::PushStyleColor(ImGuiCol_BorderShadow, transparentColor);
        ImGui::PushStyleColor(ImGuiCol_Button, transparentColor);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, transparentColor);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, transparentColor);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 100.0f);

        ImGui::Begin("IslandClickEvent", NULL,
                     ImGuiWindowFlags_NoTitleBar |
                     ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoScrollbar |
                     ImGuiWindowFlags_NoScrollWithMouse);

        if (ImGui::Button("##island_click_btn", childWindowSize)) {
            toggle();
        }

        ImGui::End();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor(6);
    }

    // Volume style -- a vertical rounded slider (like a phone's volume
    // popup) instead of the horizontal Bar pill: narrow and tall when
    // closed, stacking the enemy/bot counts top-to-bottom instead of
    // side-by-side; widens and shows "InvisibleX" when open. Same tap-
    // to-toggle behaviour and the same counter_enabled gating as Bar.
    static void render_volume_style(int play_count, int bot_count) {
        std::string play = std::to_string(play_count);
        std::string bot  = std::to_string(bot_count);

        float pxx = g_sw * 0.5f;
        float island_sz = wc::island_size;

        wc::WidgetState& open_w  = wc::wh["volume_width"];
        wc::WidgetState& open_h  = wc::wh["volume_height"];

        if (g_open) {
            open_w.end = 150.0f;
            open_h.end = 40.0f;
        } else {
            open_w.end = 0.0f;
            open_h.end = 0.0f;
        }
        wc::Lerp(open_w.beg, open_w.end, 0.125f);
        wc::Lerp(open_h.beg, open_h.end, 0.125f);

        float base_w = 70.0f * island_sz;
        float base_h = 150.0f * island_sz;
        float w = base_w + open_w.beg * island_sz;
        float h = base_h + open_h.beg * island_sz;
        float top_y = 35.0f * island_sz;

        ImVec2 tl(pxx - w * 0.5f, top_y);
        ImVec2 br(pxx + w * 0.5f, top_y + h);
        float rounding = w * 0.5f;

        ImDrawList* fg = ImGui::GetForegroundDrawList();

        // Same palette and the same build-up as the horizontal pill above,
        // so the two HUD styles match the menu and each other.
        const panel::Colors pc = panel::CurrentColors();
        auto withAlpha = [](unsigned col, int a) {
            return (ImU32)((col & ~IM_COL32_A_MASK) | ((ImU32)a << IM_COL32_A_SHIFT));
        };
        for (int i = 4; i >= 1; --i) {
            const float o = (float)i * 3.0f * island_sz;
            const int   a = (int)(10.0f - i * 1.6f);
            if (a <= 0) continue;
            fg->AddRectFilled({tl.x - o, tl.y - o}, {br.x + o, br.y + o},
                              IM_COL32(0, 0, 0, a), rounding + o);
        }
        fg->AddRectFilled(tl, br, withAlpha(pc.panel, 242), rounding, 0);
        fg->AddRect(tl, br, withAlpha(pc.line, 200), rounding, 0, 1.4f * island_sz);
        fg->AddLine({tl.x + rounding * 0.4f, tl.y + 1.4f * island_sz},
                    {br.x - rounding * 0.4f, tl.y + 1.4f * island_sz},
                    withAlpha(pc.accent, 90), 1.2f * island_sz);

        if (cfg::hud::counter_enabled && !g_open) {
            float font_sz = 32.0f * island_sz;
            ImVec2 ts_play = ImGui::GetFont()->CalcTextSizeA(font_sz, FLT_MAX, -1, play.c_str(), NULL, NULL);
            fg->AddText(NULL, font_sz,
                ImVec2(pxx - ts_play.x * 0.5f, tl.y + h * 0.28f - ts_play.y * 0.5f),
                withAlpha(pc.accent, 255), play.c_str());

            ImVec2 ts_bot = ImGui::GetFont()->CalcTextSizeA(font_sz, FLT_MAX, -1, bot.c_str(), NULL, NULL);
            fg->AddText(NULL, font_sz,
                ImVec2(pxx - ts_bot.x * 0.5f, tl.y + h * 0.72f - ts_bot.y * 0.5f),
                withAlpha(pc.muted, 235), bot.c_str());
        } else if (g_open) {
            std::string bynh = "Hardware BT";
            float font_sz = 22.0f * island_sz;
            ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(font_sz, FLT_MAX, -1, bynh.c_str(), NULL, NULL);
            fg->AddText(NULL, font_sz,
                ImVec2(pxx - ts.x * 0.5f, tl.y + h * 0.5f - ts.y * 0.5f),
                withAlpha(pc.text, 240), bynh.c_str());
        }

        // Volume style has no tap target: in this mode the menu opens and
        // closes with the physical Volume Up key (func/volume_key.hpp).
        //
        // The one exception is a safety net. If no input device reporting
        // KEY_VOLUMEUP could be opened, the key can never toggle anything
        // and a tap-less widget would leave no way into the menu at all.
        // In that case only, the tap region is kept so the menu is still
        // reachable.
        if (!volume_key::active()) {
            ImVec2 clickSize = ImVec2(w, h);
            ImVec2 clickPos  = ImVec2(tl.x, tl.y);
            ImGui::SetNextWindowPos(clickPos);
            ImGui::SetNextWindowSize(clickSize);

            ImVec4 transparentColor = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
            ImGui::PushStyleColor(ImGuiCol_WindowBg, transparentColor);
            ImGui::PushStyleColor(ImGuiCol_Border, transparentColor);
            ImGui::PushStyleColor(ImGuiCol_BorderShadow, transparentColor);
            ImGui::PushStyleColor(ImGuiCol_Button, transparentColor);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, transparentColor);
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, transparentColor);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 100.0f);

            ImGui::Begin("VolumeClickFallback", NULL,
                         ImGuiWindowFlags_NoTitleBar |
                         ImGuiWindowFlags_NoResize |
                         ImGuiWindowFlags_NoScrollbar |
                         ImGuiWindowFlags_NoScrollWithMouse);

            if (ImGui::Button("##volume_click_btn", clickSize)) {
                toggle();
            }

            ImGui::End();
            ImGui::PopStyleVar();
            ImGui::PopStyleColor(6);
        }
    }

    void render() {
        if (g_game_alpha < 0.001f) return;

        int play_count = 0;
        int bot_count = 0;
        {
            std::lock_guard<std::mutex> lk(data::players_mutex);
            for (const auto& p : data::players) {
                if (p.isBot) bot_count++;
                else play_count++;
            }
        }

        if (cfg::hud::counter_style == 1) render_volume_style(play_count, bot_count);
        else render_bar_style(play_count, bot_count);
    }
}