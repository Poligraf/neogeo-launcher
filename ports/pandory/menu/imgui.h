/* Pandory DX: the few Dear ImGui names the launcher's menus use (neoui, gui.cpp), drawn with SDL's renderer.
 * Dear ImGui itself is not built for the device: its SDL renderer backend needs SDL 2.0.18, the device has
 * 2.0.7. The menus only draw rectangles, small triangles and text in an 8x8 pixel font. See menu_sdl.cpp. */
#pragma once
#include <SDL.h>
#include <string>
#include <vector>

typedef Uint32 ImU32;
#define IM_COL32(r, g, b, a) (((ImU32)(a) << 24) | ((ImU32)(b) << 16) | ((ImU32)(g) << 8) | (ImU32)(r))
#define IMGUI_CHECKVERSION() ((void)0)
enum { ImGuiConfigFlags_NoMouseCursorChange = 1 };

struct ImVec2 {
    float x, y;
    ImVec2() : x(0), y(0) {}
    ImVec2(float x_, float y_) : x(x_), y(y_) {}
};
struct ImFont { int unused; };
struct ImFontConfig { int OversampleH = 1, OversampleV = 1; bool PixelSnapH = true; };
struct ImFontAtlas {
    std::string path;                 /* the TTF, rasterised when the renderer is known */
    ImFont font{ 0 };
    ImFont *AddFontFromFileTTF(const char *file, float, const ImFontConfig * = nullptr) { path = file; return &font; }
    ImFont *AddFontDefault() { return &font; }
};

struct ImDrawList {
    struct Cmd {
        int kind;                     /* 0 rectangle, 1 triangle, 2 text, 3 clip, 4 end of clip */
        ImVec2 a, b, c;
        float size;
        ImU32 col;
        std::string text;
    };
    std::vector<Cmd> cmds;
    void AddRectFilled(ImVec2 a, ImVec2 b, ImU32 col) { cmds.push_back({ 0, a, b, ImVec2(), 0, col, std::string() }); }
    void AddTriangleFilled(ImVec2 a, ImVec2 b, ImVec2 c, ImU32 col) { cmds.push_back({ 1, a, b, c, 0, col, std::string() }); }
    void AddText(const ImFont *, float size, ImVec2 p, ImU32 col, const char *t) { cmds.push_back({ 2, p, ImVec2(), ImVec2(), size, col, t }); }
    void PushClipRect(ImVec2 a, ImVec2 b, bool = false) { cmds.push_back({ 3, a, b, ImVec2(), 0, 0, std::string() }); }
    void PopClipRect() { cmds.push_back({ 4, ImVec2(), ImVec2(), ImVec2(), 0, 0, std::string() }); }
};
struct ImDrawData { int unused; };
struct ImGuiViewport { ImVec2 Pos, Size; };
struct ImGuiIO {
    const char *IniFilename = nullptr;
    int ConfigFlags = 0;
    ImFontAtlas atlas;
    ImFontAtlas *Fonts = &atlas;
    ImVec2 DisplayFramebufferScale = ImVec2(1, 1);
};

namespace ImGui {
void CreateContext();
void DestroyContext();
ImGuiIO &GetIO();
ImGuiViewport *GetMainViewport();
ImDrawList *GetBackgroundDrawList();
ImDrawList *GetForegroundDrawList();
void NewFrame();
void Render();
ImDrawData *GetDrawData();
}
