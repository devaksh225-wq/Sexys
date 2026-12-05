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

} // namespace panel
