#pragma once

namespace panel {

void SetConfigDirectory(const char* path);
void Initialize();
void Draw(bool previewBackground = true);
bool HitTest(float screenX, float screenY);
bool SetExpanded(bool expanded); // Reverse in place; false if already headed there.
bool IsCollapsed();
bool ExitRequested();
void Shutdown();
void SetMotion(float x, float y, bool available);
void SetPreview(int page, int theme, int light);
int FrameRateLimit();

// Live theme colours for the host's own HUD (see CurrentColors in
// Panel.cpp). ImU32 values, but typed as unsigned so this header has no
// ImGui dependency.
// panel = the menu surface colour, card = its card colour.
struct Colors { unsigned panel, card, accent, text, muted, line, light; };
Colors CurrentColors();

} // namespace panel
