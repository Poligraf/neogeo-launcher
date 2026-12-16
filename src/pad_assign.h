/* Which gamepad each player uses: a player with a chosen pad (its SDL GUID, settings pad_id) gets the first
 * connected pad of that kind; every player still without one gets the next free pad in connection order. Used by
 * the game window (main.c) and the library's controls pages, so both show the same assignment. */
#pragma once
#include <SDL.h>
#include <string.h>

static inline void ngl_pad_guid(SDL_GameController *c, char *out, int size)
{
    out[0] = 0;
    if (!c) return;
    SDL_JoystickGetGUIDString(SDL_JoystickGetGUID(SDL_GameControllerGetJoystick(c)), out, size);
}

/* open: connected pads in connection order; ids[p]: chosen GUID or "" ; out[p]: the result */
static inline void ngl_pad_assign(SDL_GameController *const *open, int n, const char *const *ids, int players,
                                  SDL_GameController **out)
{
    char used[16] = { 0 };
    for (int p = 0; p < players; p++) out[p] = NULL;
    for (int p = 0; p < players; p++) {
        if (!ids[p] || !ids[p][0]) continue;
        for (int i = 0; i < n && i < 16; i++) {
            char g[40];
            ngl_pad_guid(open[i], g, sizeof g);
            if (!used[i] && !strcmp(g, ids[p])) { out[p] = open[i]; used[i] = 1; break; }
        }
    }
    for (int p = 0; p < players; p++) {
        if (out[p]) continue;
        for (int i = 0; i < n && i < 16; i++)
            if (!used[i]) { out[p] = open[i]; used[i] = 1; break; }
    }
}
