/* vr_gameshare.h - Virtua Racing on PC joins a link game hosted by a phone (RecompDroid Gameshare, 0.13.0+).
 * Protocol: recompdroid GameShare.kt. The PC never receives the game (it has it): it needs the same version. */
#ifndef VR_GAMESHARE_H
#define VR_GAMESHARE_H

typedef struct {
    char ip[64], id[48], version[32], host[96], name[96], players[16];
    int  port;
} vrgs_session;

typedef struct {
    int  id, count;            /* this cabinet (2.. for the PC, a guest) and cabinets in the ring */
    char next[64];             /* the next cabinet's address (the host's when the PC is the last one) */
} vrgs_start;

enum { VRGS_OK = 0, VRGS_FAIL = -1, VRGS_VERSION = -2, VRGS_FULL = -3, VRGS_CANCEL = -4 };
enum { VRGS_ST_CONNECT, VRGS_ST_LOBBY };

/* Sessions of game `game_id` answering on the local networks within `ms` milliseconds; returns how many (<= max). */
int vrgs_find(const char *game_id, vrgs_session *out, int max, int ms);

/* Joins `s` and waits for the host's start (cancel: set *cancel != 0 from another thread). status(stage) is called
 * from this thread. Returns VRGS_OK with *st filled, or a VRGS_ error; err gets a short English reason. */
int vrgs_join(const vrgs_session *s, const char *version, const char *pc_name, vrgs_start *st,
              volatile int *cancel, void (*status)(int stage), char *err, int en);
#endif
