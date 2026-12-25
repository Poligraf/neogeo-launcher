/* Pandory DX: menu drawing with SDL's renderer (see imgui.h). Text is Press Start 2P, rasterised once at its
 * own 8 px into a texture (stb_truetype, shipped with Dear ImGui) and scaled by whole numbers. */
#include "imgui.h"
#include "imgui_impl_sdl2.h"
#include "imgui_impl_sdlrenderer2.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "imstb_truetype.h"

namespace {
ImGuiIO *io;
ImGuiViewport viewport;
ImDrawList background, foreground;
ImDrawData draw_data;
SDL_Window *window;
SDL_Renderer *renderer;
SDL_Texture *glyphs;
bool font_failed;

enum { FIRST = 32, COUNT = 95, PER_ROW = 16, CELL = 10 };   /* 8x8 glyphs with a pixel of space around */

void make_glyphs()
{
    if (glyphs || font_failed) return;
    std::vector<unsigned char> ttf;
    if (FILE *f = fopen(io->atlas.path.c_str(), "rb")) {
        unsigned char buf[4096];
        size_t n;
        while ((n = fread(buf, 1, sizeof buf, f)) > 0) ttf.insert(ttf.end(), buf, buf + n);
        fclose(f);
    }
    stbtt_fontinfo font;
    if (ttf.empty() || !stbtt_InitFont(&font, ttf.data(), 0)) {
        fprintf(stderr, "menu: cannot read the font '%s' (fonts/PressStart2P-Regular.ttf beside the program)\n",
                io->atlas.path.c_str());
        font_failed = true;
        return;
    }
    const int w = PER_ROW * CELL, h = (COUNT + PER_ROW - 1) / PER_ROW * CELL;
    std::vector<Uint32> px((size_t)w * h, 0x00FFFFFFu);
    float scale = stbtt_ScaleForMappingEmToPixels(&font, 8.0f);
    int ascent, descent, gap;
    stbtt_GetFontVMetrics(&font, &ascent, &descent, &gap);
    int base = (int)std::lround(ascent * scale);
    for (int i = 0; i < COUNT; i++) {
        int gw = 0, gh = 0, xo = 0, yo = 0;
        unsigned char *bm = stbtt_GetCodepointBitmap(&font, scale, scale, FIRST + i, &gw, &gh, &xo, &yo);
        int cx = i % PER_ROW * CELL + 1, cy = i / PER_ROW * CELL + 1;
        for (int y = 0; bm && y < gh; y++)
            for (int x = 0; x < gw; x++) {
                int dx = xo + x, dy = base + yo + y;
                if (dx < 0 || dx >= 8 || dy < 0 || dy >= 8 || bm[y * gw + x] < 128) continue;
                px[(size_t)(cy + dy) * w + cx + dx] = 0xFFFFFFFFu;
            }
        if (bm) stbtt_FreeBitmap(bm, nullptr);
    }
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");
    glyphs = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, w, h);
    if (!glyphs) { fprintf(stderr, "menu: font texture: %s\n", SDL_GetError()); font_failed = true; return; }
    SDL_UpdateTexture(glyphs, nullptr, px.data(), w * 4);
    SDL_SetTextureBlendMode(glyphs, SDL_BLENDMODE_BLEND);
}

void set_colour(ImU32 c)
{
    SDL_SetRenderDrawColor(renderer, c & 255, c >> 8 & 255, c >> 16 & 255, c >> 24);
}

SDL_Rect rect_of(ImVec2 a, ImVec2 b)
{
    int x0 = (int)std::floor(a.x), y0 = (int)std::floor(a.y), x1 = (int)std::floor(b.x), y1 = (int)std::floor(b.y);
    return SDL_Rect{ x0, y0, std::max(0, x1 - x0), std::max(0, y1 - y0) };
}

/* filled triangle, one line per pixel row (the menus' arrows and cursor are a few pixels) */
void triangle(ImVec2 a, ImVec2 b, ImVec2 c)
{
    const ImVec2 p[3] = { a, b, c };
    float top = std::min(a.y, std::min(b.y, c.y)), bottom = std::max(a.y, std::max(b.y, c.y));
    for (int y = (int)std::floor(top); y < (int)std::ceil(bottom); y++) {
        float yc = y + 0.5f, lo = 1e9f, hi = -1e9f;
        for (int e = 0; e < 3; e++) {
            ImVec2 u = p[e], v = p[(e + 1) % 3];
            if ((u.y <= yc) == (v.y <= yc)) continue;
            float x = u.x + (v.x - u.x) * (yc - u.y) / (v.y - u.y);
            lo = std::min(lo, x);
            hi = std::max(hi, x);
        }
        if (hi < lo) continue;
        SDL_Rect r{ (int)std::floor(lo), y, std::max(1, (int)std::lround(hi - lo)), 1 };
        SDL_RenderFillRect(renderer, &r);
    }
}

void text(const ImDrawList::Cmd &cmd)
{
    if (!glyphs) return;
    int size = std::max(8, (int)std::lround(cmd.size)), x = (int)std::floor(cmd.a.x), y = (int)std::floor(cmd.a.y);
    SDL_SetTextureColorMod(glyphs, cmd.col & 255, cmd.col >> 8 & 255, cmd.col >> 16 & 255);
    SDL_SetTextureAlphaMod(glyphs, cmd.col >> 24);
    for (unsigned char ch : cmd.text) {
        if ((ch & 0xC0) == 0x80) continue;                     /* one '?' per non-ASCII character */
        int g = ch >= FIRST && ch < FIRST + COUNT ? ch - FIRST : '?' - FIRST;
        SDL_Rect src{ g % PER_ROW * CELL + 1, g / PER_ROW * CELL + 1, 8, 8 }, dst{ x, y, size, size };
        if (g) SDL_RenderCopy(renderer, glyphs, &src, &dst);
        x += size;
    }
}

void run(ImDrawList &dl)
{
    for (const ImDrawList::Cmd &c : dl.cmds) {
        if (c.kind == 0) { set_colour(c.col); SDL_Rect r = rect_of(c.a, c.b); if (r.w && r.h) SDL_RenderFillRect(renderer, &r); }
        else if (c.kind == 1) { set_colour(c.col); triangle(c.a, c.b, c.c); }
        else if (c.kind == 2) text(c);
        else if (c.kind == 3) { SDL_Rect r = rect_of(c.a, c.b); SDL_RenderSetClipRect(renderer, &r); }
        else SDL_RenderSetClipRect(renderer, nullptr);
    }
}
} // namespace

namespace ImGui {
void CreateContext() { io = new ImGuiIO(); }
void DestroyContext() { delete io; io = nullptr; background.cmds.clear(); foreground.cmds.clear(); }
ImGuiIO &GetIO() { return *io; }
ImGuiViewport *GetMainViewport() { return &viewport; }
ImDrawList *GetBackgroundDrawList() { return &background; }
ImDrawList *GetForegroundDrawList() { return &foreground; }
void NewFrame() { background.cmds.clear(); foreground.cmds.clear(); }
void Render() {}
ImDrawData *GetDrawData() { return &draw_data; }
}

void ImGui_ImplSDL2_InitForSDLRenderer(SDL_Window *win, SDL_Renderer *ren) { window = win; renderer = ren; }
void ImGui_ImplSDL2_NewFrame()
{
    int w = 640, h = 480;
    if (renderer) SDL_GetRendererOutputSize(renderer, &w, &h);
    viewport.Pos = ImVec2(0, 0);
    viewport.Size = ImVec2((float)w, (float)h);
}
void ImGui_ImplSDL2_Shutdown() { window = nullptr; }
void ImGui_ImplSDLRenderer2_Init(SDL_Renderer *ren) { renderer = ren; font_failed = false; }
void ImGui_ImplSDLRenderer2_NewFrame() { make_glyphs(); }
void ImGui_ImplSDLRenderer2_RenderDrawData(ImDrawData *, SDL_Renderer *ren)
{
    renderer = ren;
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    run(background);
    run(foreground);
    SDL_RenderSetClipRect(renderer, nullptr);
}
void ImGui_ImplSDLRenderer2_Shutdown()
{
    if (glyphs) SDL_DestroyTexture(glyphs);
    glyphs = nullptr;
    renderer = nullptr;
}
