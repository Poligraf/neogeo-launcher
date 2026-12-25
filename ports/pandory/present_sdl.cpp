/* Pandory DX game window: the emulated picture as a streaming texture of SDL's renderer (opengles2 on the
 * device) and the in-game menu (neoui) over it. Replaces src/present.cpp, which needs OpenGL 3.3 and
 * librashader; the CRT shaders are therefore not available. The C interface is the same. */
#include <SDL.h>

#include "imgui.h"
#include "imgui_impl_sdl2.h"
#include "imgui_impl_sdlrenderer2.h"
#include "settings.h"
#include "ngcd.h"
#include "neoui.h"
#include "controls_ui.h"
#include "platform.h"
#include "savestate.h"
#include "device.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <strings.h>
#include <string>
#include <vector>

extern "C" {
int present_state_slot(void);
void present_state_slot_step(int d);
void present_state_done(int action, bool ok, const char *msg);
void present_notify(const char *msg);
size_t hle_dips_text(char *buf, size_t n);
const char *cart_title(const char *set, const char **year, const char **maker);
int present_open(const char *game_path, int scale, bool fullscreen);
void present_event(const SDL_Event *e);
bool present_menu_active(void);
void present_cursor_sync(void);
void present_toggle_menu(void);
void present_toggle_fullscreen(void);
int present_frame(const uint32_t *fb, int w, int h);
int present_volume(void);
void present_close(void);
void present_game_settings(const char *game_path, int *region, int dip[10], int count[2], int *mvs, int *free_play,
                           int *cpu_speed);
const NglInputMap *present_input_map(void);
int present_frame_rate_mode(void);
double present_refresh_hz(void);
bool present_set_vsync(bool on);
double present_last_swap_ms(void);
const char *ngl_player_pad_name(int player);
}

namespace {

using neoui::Row;
using neoui::upper;
using neoui::trim;

SDL_Window *win;
SDL_Renderer *ren;
SDL_Texture *picture;
bool picture_linear;
double swap_ms;

ngl::Settings cfg;
ngl::GameSettings gcfg;
std::string game_name, game_title;

neoui::Menu menu;
std::vector<SDL_GameController *> pads;
bool menu_open = false;
int menu_action = 0;              /* 1 quit, 2 restart, 3 save state, 4 load state, 5 quit all */
int state_slot = 1;
std::vector<std::string> slot_desc;
bool menu_dirty = false, game_dirty = false;
std::string toast;
Uint32 toast_until = 0;
size_t frame_count = 0;

struct DipOpt { int index, def; std::string label; std::vector<std::string> choices; };
std::vector<DipOpt> dips;
bool dips_loaded = false;

/* play time: real time while the game runs (menu closed), saved every minute and at the end */
ngl::PlayStats play_stats;
Uint32 play_tick = 0, play_ms = 0, play_saved_ms = 0;
void play_time_save()
{
    ngl::PlayStats ps = ngl::load_play_stats(game_name);
    ps.seconds = play_stats.seconds + play_ms / 1000;
    if (!ps.last_played) ps.last_played = play_stats.last_played;
    ngl::save_play_stats(game_name, ps);
    play_saved_ms = play_ms;
}
void play_time_tick()
{
    Uint32 now = SDL_GetTicks();
    if (play_tick && !menu_open) play_ms += std::min<Uint32>(now - play_tick, 250);
    play_tick = now;
    if (play_ms - play_saved_ms >= 60000) play_time_save();
}

void say(const std::string &s) { toast = s; toast_until = SDL_GetTicks() + 4000; }

void save_all()
{
    ngl::Settings disk = ngl::load_settings();   /* the library may have changed other entries */
    disk.scale_mode = cfg.scale_mode; disk.aspect = cfg.aspect; disk.smooth = cfg.smooth; disk.volume = cfg.volume;
    disk.input = cfg.input;
    disk.text_size = cfg.text_size;
    ngl::save_settings(disk);
    ngl::save_game_settings(game_name, game_title, gcfg);
}

void load_dips()
{
    dips.clear();
    dips_loaded = true;
    static char buf[8192];
    hle_dips_text(buf, sizeof buf);
    char *save = nullptr;
    for (char *line = strtok_r(buf, "\n", &save); line; line = strtok_r(nullptr, "\n", &save)) {
        if (strncmp(line, "OPT ", 4)) continue;
        DipOpt o; int nch, n = 0;
        if (sscanf(line + 4, "%d %d %d %n", &o.index, &o.def, &nch, &n) < 3) continue;
        std::string rest = line + 4 + n;
        std::vector<std::string> parts;
        size_t a = 0, b;
        while ((b = rest.find('|', a)) != std::string::npos) { parts.push_back(rest.substr(a, b - a)); a = b + 1; }
        parts.push_back(rest.substr(a));
        o.label = parts[0];
        o.choices.assign(parts.begin() + 1, parts.end());
        if (o.label.find("NEXT PAGE") != std::string::npos || o.choices.size() < 2) continue;
        dips.push_back(o);
    }
}

void close_menu()
{
    menu_open = false;
    menu.clear();
    if (menu_dirty) { save_all(); menu_dirty = false; }
}

void display_page()
{
    menu.push("DISPLAY", []() {
        std::vector<Row> rows;
        rows.push_back(neoui::choice("SCALING", { "FIT", "INTEGER" }, []() { return cfg.scale_mode; },
                                     [](int v) { cfg.scale_mode = v; menu_dirty = true; }));
        rows.push_back(neoui::choice("ASPECT RATIO", { "4:3", "SQUARE PIXELS", "STRETCH" }, []() { return cfg.aspect; },
                                     [](int v) { cfg.aspect = v; menu_dirty = true; }));
        rows.push_back(neoui::choice("FILTER", { "SHARP", "SMOOTH" }, []() { return cfg.smooth ? 1 : 0; },
                                     [](int v) { cfg.smooth = v != 0; menu_dirty = true; }));
        rows.push_back(neoui::choice("TEXT SIZE", { "SMALL", "MEDIUM", "LARGE" }, []() { return cfg.text_size; },
                                     [](int v) { cfg.text_size = v; menu_dirty = true; }, "menus here and in the library"));
        return rows;
    });
}

void game_page()
{
    if (!dips_loaded) load_dips();
    menu.push("GAME SETTINGS", []() {
        std::vector<Row> rows;
        rows.push_back(neoui::choice("REGION", { "DEFAULT", "JAPAN", "USA", "EUROPE" }, []() { return gcfg.region + 1; },
                                     [](int v) { gcfg.region = v - 1; game_dirty = true; }, "language, texts and censorship"));
        rows.push_back(neoui::choice("CPU SPEED", ngl::cpu_speed_names(), []() { return ngl::cpu_speed_index(gcfg.cpu_speed); },
                                     [](int v) { gcfg.cpu_speed = ngl::cpu_speed_values()[(size_t)v]; ngl_set_cpu_speed(gcfg.cpu_speed); menu_dirty = true; },
                                     "overclock against slowdown; costs speed on this device"));
        if (dips.empty()) rows.push_back(neoui::header("NO SOFT DIP SETTINGS"));
        for (auto &o : dips) {
            DipOpt *op = &o;
            Row r = neoui::number(upper(o.label), [op]() {
                int v = gcfg.dip[op->index] >= 0 ? gcfg.dip[op->index] : op->def;
                if (v >= (int)op->choices.size()) v = op->def;
                return upper(trim(op->choices[(size_t)v]));
            }, [op](int d) {
                int n = (int)op->choices.size();
                int v = gcfg.dip[op->index] >= 0 ? gcfg.dip[op->index] : op->def;
                v = ((v + d) % n + n) % n;
                gcfg.dip[op->index] = v == op->def ? -1 : v;
                game_dirty = true;
            }, "game setting (soft DIP)");
            r.kind = neoui::ROW_CHOICE;
            rows.push_back(r);
        }
        rows.push_back(neoui::action("APPLY AND RESTART", []() { menu_dirty = true; menu_action = 2; },
                                     "settings take effect when the game restarts", game_dirty));
        return rows;
    });
}

void refresh_slots()
{
    slot_desc.assign(STATE_SLOTS + 1, "EMPTY");
    for (int i = 1; i <= STATE_SLOTS; i++) {
        time_t t;
        if (!state_info(state_slot_path(i), &t)) continue;
        char b[32];
        strftime(b, sizeof b, "%Y-%m-%d %H:%M", localtime(&t));
        slot_desc[(size_t)i] = b;
    }
}

void states_page(bool save)
{
    refresh_slots();
    menu.push(save ? "SAVE STATE" : "LOAD STATE", [save]() {
        std::vector<Row> rows;
        for (int i = 1; i <= STATE_SLOTS; i++) {
            bool empty = slot_desc[(size_t)i] == "EMPTY";
            std::string label = "SLOT " + std::to_string(i);
            Row r = neoui::action(label, [save, i, empty, label]() {
                state_slot = i;
                if (!save) { menu_action = 4; return; }
                if (empty) { menu_action = 3; return; }
                menu.push("OVERWRITE " + label + "?", [i]() {
                    std::vector<Row> rr;
                    rr.push_back(neoui::action("NO", []() { menu.pop(); }));
                    rr.push_back(neoui::action("YES, OVERWRITE", [i]() { state_slot = i; menu_action = 3; menu.pop(); },
                                               "saved " + slot_desc[(size_t)i]));
                    return rr;
                });
            }, save ? (empty ? "save into this slot" : "overwrite (asks first)") : (empty ? "nothing saved here" : "continue from here"),
               save || !empty);
            r.value = [i]() { return slot_desc[(size_t)i]; };
            if (empty) r.value_col = neoui::COL_GREY;
            if (i == state_slot) r.label = "* " + r.label;
            rows.push_back(r);
        }
        return rows;
    });
    menu.pages.back().sel = state_slot - 1;
}

void main_page()
{
    menu.clear();
    menu.on_close = []() { close_menu(); };
    menu.push("MENU", []() {
        std::vector<Row> rows;
        rows.push_back(neoui::action("RESUME", []() { close_menu(); }));
        auto slot = []() { return "SLOT " + std::to_string(state_slot); };
        auto step = [](int d) { state_slot = (state_slot - 1 + d + STATE_SLOTS) % STATE_SLOTS + 1; };
        Row sv = neoui::page_row("SAVE STATE", []() { states_page(true); }, "left/right: slot, A: choose", true, slot);
        sv.change = step;
        rows.push_back(sv);
        Row ld = neoui::page_row("LOAD STATE", []() { states_page(false); }, "left/right: slot, A: choose", true, slot);
        ld.change = step;
        rows.push_back(ld);
        rows.push_back(neoui::page_row("DISPLAY", []() { display_page(); }, "picture and text size"));
        rows.push_back(neoui::number("VOLUME", []() { return std::to_string(cfg.volume) + "%"; },
                                     [](int d) { cfg.volume = std::clamp(cfg.volume + d * 5, 0, 100); menu_dirty = true; }));
        rows.push_back(neoui::page_row("CONTROLS", []() {
            controls::open(menu, cfg.input, []() { menu_dirty = true; }, [](int p) {
                const char *n = ngl_player_pad_name(p);
                return std::string(n ? n : "");
            });
        }, "keys and gamepad buttons of both players"));
        rows.push_back(neoui::page_row("GAME SETTINGS", []() { game_page(); }, "region, CPU speed and soft DIPs"));
        rows.push_back(neoui::action("RESTART GAME", []() { menu_action = 2; }));
        rows.push_back(neoui::action("QUIT TO LIBRARY", []() { menu_action = 1; }));
        rows.push_back(neoui::action("QUIT LAUNCHER", []() { menu_action = 5; }, "close the game and the library"));
        return rows;
    });
}

void draw_menu()
{
    if (menu.empty()) main_page();
    ImGuiViewport *vp = ImGui::GetMainViewport();
    neoui::Style st;
    st.heading = game_title;
    st.text_size = cfg.text_size;
    st.scale_ref = vp->Size;
    st.max_cols = 44;
    st.help = "A:OK B:BACK <>:CHANGE 1+2:CLOSE";
    menu.draw(ImGui::GetForegroundDrawList(), vp->Pos, vp->Size, st);
}

void draw_toast()
{
    if (toast.empty() || SDL_GetTicks() >= toast_until) return;
    ImGuiViewport *vp = ImGui::GetMainViewport();
    ImDrawList *dl = ImGui::GetForegroundDrawList();
    float k = std::max(1.0f, std::floor(vp->Size.y / 360.0f)), sz = 8 * k;
    std::string t = upper(toast);
    dl->AddRectFilled(ImVec2(6 * k, 6 * k), ImVec2(14 * k + t.size() * sz, 14 * k + sz), IM_COL32(0, 0, 0, 191));
    neoui::text(dl, 10 * k, 10 * k, sz, neoui::COL_WHITE, t, k);
}

SDL_Rect target_rect(int dw, int dh, int w, int h)
{
    double ar = cfg.aspect == ngl::ASPECT_4_3 ? 4.0 / 3.0 : (double)w / h;
    if (cfg.aspect == ngl::ASPECT_STRETCH) return SDL_Rect{ 0, 0, dw, dh };
    int rw, rh;
    if (cfg.scale_mode == ngl::SCALE_INTEGER && dh >= h) {
        int k = dh / h;
        while (k > 1 && (int)std::lround(k * h * ar) > dw) k--;
        rh = k * h;
        rw = std::min(dw, (int)std::lround(rh * ar));
    } else {
        rh = dh; rw = (int)std::lround(dh * ar);
        if (rw > dw) { rw = dw; rh = (int)std::lround(dw / ar); }
    }
    return SDL_Rect{ (dw - rw) / 2, (dh - rh) / 2, rw, rh };
}

/* SDL 2.0.7: a texture's filter is the hint at the time it is created */
void ensure_picture(int w, int h)
{
    if (picture && picture_linear == cfg.smooth) return;
    if (picture) SDL_DestroyTexture(picture);
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, cfg.smooth ? "1" : "0");
    picture = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, w, h);
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");
    picture_linear = cfg.smooth;
    if (!picture) fprintf(stderr, "picture texture: %s\n", SDL_GetError());
    else SDL_SetTextureBlendMode(picture, SDL_BLENDMODE_NONE);   /* the 4th byte is not opacity */
}

/* test: NGL_PRESENT_SHOT=file.bmp@frame saves the window content */
void test_shot()
{
    static const char *spec = getenv("NGL_PRESENT_SHOT");
    if (!spec) return;
    const char *at = strchr(spec, '@');
    if (frame_count != (at ? (size_t)atol(at + 1) : 60)) return;
    std::string path = at ? std::string(spec, (size_t)(at - spec)) : spec;
    int dw, dh;
    SDL_GetRendererOutputSize(ren, &dw, &dh);
    SDL_Surface *s = SDL_CreateRGBSurfaceWithFormat(0, dw, dh, 32, SDL_PIXELFORMAT_ARGB8888);
    if (s && SDL_RenderReadPixels(ren, nullptr, SDL_PIXELFORMAT_ARGB8888, s->pixels, s->pitch) == 0) SDL_SaveBMP(s, path.c_str());
    if (s) SDL_FreeSurface(s);
}

} // namespace

void present_game_settings(const char *game_path, int *region, int dip[10], int count[2], int *mvs, int *free_play,
                           int *cpu_speed)
{
    ngl::Settings s = ngl::load_settings();
    ngl::GameSettings g = ngl::load_game_settings(ngl::game_settings_name(game_path));
    *region = g.region >= 0 ? g.region : s.region;
    *mvs = g.system >= 0 ? g.system : s.mvs;
    *free_play = s.free_play;
    *cpu_speed = g.cpu_speed;
    for (int i = 0; i < 10; i++) dip[i] = g.dip[i];
    for (int i = 0; i < 2; i++) count[i] = g.count[i];
}

int present_open(const char *game_path, int scale, bool fullscreen)
{
    (void)scale; (void)fullscreen;
    game_name = ngl::game_settings_name(game_path);
    game_title = game_name;
    size_t gl = strlen(game_path);
    if (gl > 4 && strcasecmp(game_path + gl - 4, ".zip") == 0)
        if (const char *t = cart_title(game_name.c_str(), nullptr, nullptr)) game_title = t;
    cfg = ngl::load_settings();
    gcfg = ngl::load_game_settings(game_name);
    play_stats = ngl::load_play_stats(game_name);
    play_stats.last_played = (long long)time(nullptr);
    ngl::save_play_stats(game_name, play_stats);
    win = SDL_CreateWindow("Neo Geo Launcher", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 640, 480,
                           getenv("NGL_GUI_SIZE") ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP);   /* test: 640x480 window */
    if (!win) { fprintf(stderr, "SDL_CreateWindow: %s\n", SDL_GetError()); return -1; }
    /* vsync: no tearing */
    ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_PRESENTVSYNC | SDL_RENDERER_ACCELERATED);
    if (!ren) ren = SDL_CreateRenderer(win, -1, 0);
    if (!ren) { fprintf(stderr, "SDL_CreateRenderer: %s\n", SDL_GetError()); return -1; }
    SDL_RendererInfo info;
    int dw = 0, dh = 0;
    SDL_GetRendererOutputSize(ren, &dw, &dh);
    if (SDL_GetRendererInfo(ren, &info) == 0)
        fprintf(stderr, "Renderer: %s (%s), %dx%d%s\n", info.name,
                (info.flags & SDL_RENDERER_ACCELERATED) ? "accelerated" : "software", dw, dh,
                (info.flags & SDL_RENDERER_PRESENTVSYNC) ? ", vsync" : ", no vsync");
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    neoui::load_font(plat_exe_dir());
    ImGui_ImplSDL2_InitForSDLRenderer(win, ren);
    ImGui_ImplSDLRenderer2_Init(ren);
    SDL_ShowCursor(SDL_DISABLE);
    return 0;
}

void present_event(const SDL_Event *e)
{
    if (e->type == SDL_CONTROLLERDEVICEADDED) {
        if (SDL_GameController *c = SDL_GameControllerOpen(e->cdevice.which)) pads.push_back(c);
        return;
    }
    if (menu_open && menu.capturing()) { menu.key_event(e); return; }
    if (!menu_open || e->type != SDL_KEYDOWN) return;
    if (e->key.keysym.scancode == SDL_SCANCODE_F1) { if (!e->key.repeat) close_menu(); return; }
    menu.key_event(e);
}

bool present_menu_active(void) { return menu_open; }
void present_cursor_sync(void) {}

void present_toggle_menu(void)
{
    if (menu_open) { close_menu(); return; }
    menu_open = true;
    dips_loaded = false;
    main_page();
    menu.ignore_held();
}

void present_toggle_fullscreen(void) {}

extern "C" bool present_capturing(void) { return menu_open && menu.capturing(); }

int present_state_slot(void) { return state_slot; }
void present_state_slot_step(int d)
{
    state_slot = (state_slot - 1 + d + STATE_SLOTS) % STATE_SLOTS + 1;
    say("STATE SLOT " + std::to_string(state_slot));
}
void present_state_done(int action, bool ok, const char *msg)
{
    if (!ok) { menu.say(msg, 6000); say(msg); return; }
    if (action == 3) {
        refresh_slots();
        std::string m = "SAVED TO SLOT " + std::to_string(state_slot);
        if (menu_open) { while (menu.pages.size() > 1) menu.pages.pop_back(); menu.say(m); }
        say(m);
    } else {
        if (menu_open) close_menu();
        say("LOADED SLOT " + std::to_string(state_slot));
    }
}
void present_notify(const char *msg) { say(msg); }
int present_volume(void) { return cfg.volume; }
const NglInputMap *present_input_map(void) { return &cfg.input; }
int present_frame_rate_mode(void) { return 1; }          /* 60 Hz with vsync: the panel's rate */
double present_refresh_hz(void) { return 60.0; }
bool present_set_vsync(bool) { return true; }
double present_last_swap_ms(void) { return swap_ms; }

int present_frame(const uint32_t *fb, int w, int h)
{
    play_time_tick();
    if (const char *t = getenv("NGL_PRESENT_MENU")) {   /* test: open the menu at frame N, then play NGL_MENU_KEYS */
        if (frame_count == (size_t)atol(t) && !menu_open) {
            present_toggle_menu();
            if (const char *keys = getenv("NGL_MENU_KEYS"))
                for (const char *c = keys; *c; c++) if (*c >= '1' && *c <= '9') menu.input(*c - '0');
        }
    }
    if (menu_open) menu.poll(pads);
    swap_ms = 0;
    if (!ngl_skip_draw || menu_open) {
        double t0 = ngp_now_ms();
        ensure_picture(w, h);
        if (picture) SDL_UpdateTexture(picture, nullptr, fb, w * 4);
        int dw, dh;
        SDL_GetRendererOutputSize(ren, &dw, &dh);
        SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
        SDL_RenderClear(ren);
        SDL_Rect r = target_rect(dw, dh, w, h);
        if (picture) SDL_RenderCopy(ren, picture, nullptr, &r);
        ImGui_ImplSDLRenderer2_NewFrame();
        ImGui_ImplSDL2_NewFrame();
        ImGui::NewFrame();
        if (menu_open) draw_menu(); else draw_toast();
        ImGui_ImplSDLRenderer2_RenderDrawData(ImGui::GetDrawData(), ren);
        test_shot();
        double t1 = ngp_now_ms();
        SDL_RenderPresent(ren);
        swap_ms = ngp_now_ms() - t1;
        if (!menu_open) { ngp_prof_add(NGP_T_DRAW, t1 - t0); ngp_prof_add(NGP_T_SWAP, swap_ms); }
    }
    frame_count++;
    if (const char *t = getenv("NGL_PRESENT_TEST_RESTART")) {
        if (frame_count == (size_t)atol(t)) { plat_unsetenv("NGL_PRESENT_TEST_RESTART"); menu_action = 2; }
    }
    if (const char *t = getenv("NGL_PRESENT_TEST_QUIT")) {     /* test: leave at frame N */
        if (frame_count == (size_t)atol(t)) menu_action = 1;
    }
    int a = menu_action;
    menu_action = 0;
    if (a && (menu_dirty || game_dirty)) { save_all(); menu_dirty = game_dirty = false; }
    return a;
}

void present_close(void)
{
    if (menu_dirty) save_all();
    play_time_save();
    ImGui_ImplSDLRenderer2_Shutdown();
    ImGui_ImplSDL2_Shutdown();
    ImGui::DestroyContext();
    if (picture) SDL_DestroyTexture(picture);
    picture = nullptr;
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
}
