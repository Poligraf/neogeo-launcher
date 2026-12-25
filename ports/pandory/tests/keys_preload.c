/* Test aid: presses cabinet keys in a running program (LD_PRELOAD) and prints what the game's inputs get.
 * KEYS="frame:scancode:1|0,..." (KEYS_GAME for a game the library starts; a frame is one drain of the
 * event queue). Not part of the program. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL.h>
#include "ngcd.h"

static Uint8 state[SDL_NUM_SCANCODES];
static long frame;
static int last_coin = -1, last_status = -1, last_p1 = -1;

const Uint8 *SDL_GetKeyboardState(int *n)
{
    if (n) *n = SDL_NUM_SCANCODES;
    return state;
}

int SDL_PollEvent(SDL_Event *e)
{
    static int (*real)(SDL_Event *);
    static const char *at;
    if (!real) {
        real = (int (*)(SDL_Event *))dlsym(RTLD_NEXT, "SDL_PollEvent");
        char cmd[2048] = "";
        FILE *c = fopen("/proc/self/cmdline", "r");
        size_t n = c ? fread(cmd, 1, sizeof cmd - 1, c) : 0;
        if (c) fclose(c);
        for (size_t i = 0; i < n; i++) if (!cmd[i]) cmd[i] = ' ';
        at = getenv(strstr(cmd, "--scale") ? "KEYS_GAME" : "KEYS");   /* a game the library started */
    }
    long f;
    int sc, down, used;
    if (at && sscanf(at, "%ld:%d:%d%n", &f, &sc, &down, &used) == 3 && f <= frame) {
        at += used;
        if (*at == ',') at++;
        state[sc] = (Uint8)down;
        memset(e, 0, sizeof *e);
        e->type = down ? SDL_KEYDOWN : SDL_KEYUP;
        e->key.keysym.scancode = (SDL_Scancode)sc;
        fprintf(stderr, "test: frame %ld key %d %s\n", frame, sc, down ? "down" : "up");
        return 1;
    }
    int r = real(e);
    if (!r) {
        NGCD **g = (NGCD **)dlsym(RTLD_DEFAULT, "ng");
        uint8_t *coin = (uint8_t *)dlsym(RTLD_DEFAULT, "ngl_in_coin");
        if (g && *g && coin && (*coin != last_coin || (*g)->in_status != last_status || (*g)->in_p1 != last_p1)) {
            last_coin = *coin; last_status = (*g)->in_status; last_p1 = (*g)->in_p1;
            fprintf(stderr, "test: frame %ld coin %02x status %02x p1 %02x\n", frame, last_coin, last_status, last_p1);
        }
        frame++;
    }
    return r;
}
