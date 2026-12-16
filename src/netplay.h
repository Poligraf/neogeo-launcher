/* Online play with rollback (GekkoNet, third_party/gekkonet): both machines run the whole game with both
 * players' inputs; each sends its own player's inputs per frame over UDP. A missing remote input is predicted;
 * a wrong prediction makes the session load the state of an earlier frame and run the frames since again with
 * the real inputs (the states are kept in memory by state_keep/state_put_back, see savestate.h).
 *
 * Own UDP socket (one per session): GekkoNet's packets and the handshake. Prototype stage: a headless test only
 * (NGL_NETPLAY, see netplay.c). */
#ifndef NETPLAY_H
#define NETPLAY_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* One player's input for a frame: the joystick byte (as ng->in_p1) and NP_START / NP_SELECT / NP_COIN */
typedef struct { uint8_t joy, buttons; } np_input;
enum { NP_START = 1, NP_SELECT = 2, NP_COIN = 4 };

/* Online play needs the same start on every side: no memory card and no backup data file, a fixed clock.
   Call before the machine starts. */
void netplay_prepare(void);

/* The settings that change a game's course and are not part of its state: player 1's (the host's) count */
typedef struct {
    int8_t  mvs, free_play, region;
    int16_t cpu_speed;
    int32_t dip_opt[10], dip_count[2];
} np_settings;

/* Lobby, run by the library before the games start: the host waits for the others, a joiner knows the host's
   address (host or host:port, 7000 when left out). Both bind `port` (the game binds it again later). */
typedef struct {
    int  state;            /* 0 waiting, 1 every player is there (spec ready), -1 failed (netplay_error) */
    int  joined, players;  /* players there so far (the host included) */
    int  player;           /* this side's player number from 0 (-1 not yet known) */
    char spec[200];        /* for the game's --netplay once ready */
} np_lobby;
bool netplay_lobby_host(int port, int players, uint32_t game_id);
bool netplay_lobby_join(const char *host, int port, uint32_t game_id);
void netplay_lobby_poll(np_lobby *l);
void netplay_lobby_close(bool leaving);   /* leaving: tell the others (the session does not start) */
/* Two players by codes, no port forwarding (ICE, libjuice): the host's code goes to the other player, who
   answers with a code of its own. stun: "host[:port]" asked for this computer's public address. Then poll as the
   lobby (np_lobby; state 1 gives the spec for --netplay). */
bool netplay_code_host(int port, uint32_t game_id, const char *stun);
bool netplay_code_join(int port, uint32_t game_id, const char *stun, const char *host_code);
const char *netplay_code_local(void);          /* this side's code, NULL while still looking for addresses */
bool netplay_code_answer(const char *answer);  /* host: the other player's code */
void netplay_code_poll(np_lobby *l);
void netplay_code_close(void);

/* this machine's address in its local network ("192.168.1.20") */
bool netplay_local_ip(char *out, size_t size);

/* A session. spec: player:host:port,host:port[,host:port,host:port], every player's address, this side's own
   included (player counts from 0; 3 or 4 players only with the four-player board). delay: frames this side's
   input is held back (fewer rollbacks). False: netplay_error() says why. */
bool netplay_begin(const char *spec, uint32_t game_id, int delay, const np_settings *settings);
/* the handshake, a step per call: 0 still waiting, 1 every side agreed (game, launcher version, players), -1
   failed (netplay_error). settings: this side's (player 1's are the ones that count). */
int netplay_connect(void);
/* after the handshake: the settings every side plays with (player 1's) */
void netplay_host_settings(np_settings *out);
/* one pass: this side's input for its next frame; runs the frames GekkoNet asks for (rollbacks included, those
   neither drawn nor heard) with step(). Returns the number of new frames to show (0: waiting, or this side ran
   ahead and leaves a frame out when may_wait), -1 when the session ended (netplay_error) */
int netplay_frame(const np_input *local, void (*step)(void), bool may_wait);
typedef struct {
    long frames, rerun, desyncs;
    unsigned rollbacks, last_rollback, max_rollback, stalls;
    float avg_rollback, ping_ms, frames_ahead;
} np_stats;
void netplay_stats(np_stats *st);
int netplay_local_player(void);
int netplay_players(void);
const char *netplay_error(void);
void netplay_end(void);

/* Headless test, after netplay_begin and netplay_connect: NGL_NETPLAY_DELAY=frames (default 2),
   NGL_NETPLAY_LAG=ms[:jitter[:loss%]] for test conditions, NGL_HASHLOG=file ("frame hash" per frame run; the
   last line of a frame is the real one). Runs `frames` frames in real time; local(frame, &in) gives this side's
   input; confirmed() after each new frame. Returns 0 on success. */
int netplay_headless(long frames, void (*step)(void), void (*local)(long frame, np_input *in), void (*confirmed)(void));

#ifdef __cplusplus
}
#endif
#endif
