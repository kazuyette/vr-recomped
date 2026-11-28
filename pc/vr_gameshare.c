/* vr_gameshare.c - Virtua Racing on PC joins a link game hosted by a phone (RecompDroid Gameshare), see
 * vr_gameshare.h and recompdroid app/src/main/java/fr/lolo/recompdroid/GameShare.kt:
 *   discovery, UDP 47821: "RDGAME?" -> "RDGAME! <tcp port> <id> <version> <phone>\t<name>\t<system>\t<n/max>\t<phone id>"
 *   join, TCP: "RDJOIN1 <version>\t<pc>" -> "NOPACK" (same version) | "PACK ..." (the PC cannot use it: refused) |
 *   "FULL"; "READY"; then, when the host starts: "START <cabinet> <cabinets> <next, @ = host>", "S key=value"..., "GO".
 * Works with winsock or BSD sockets (the Linux runner vr_tete uses it for tests). */
#include "vr_gameshare.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#  include <winsock2.h>
#  include <ws2tcpip.h>
   typedef SOCKET gsock;
#  define GS_BAD INVALID_SOCKET
#  define gclose closesocket
static void gs_init(void){ static int done; if (!done){ WSADATA w; WSAStartup(MAKEWORD(2, 2), &w); done = 1; } }
#else
#  include <sys/socket.h>
#  include <sys/select.h>
#  include <netinet/in.h>
#  include <arpa/inet.h>
#  include <netdb.h>
#  include <unistd.h>
#  include <ifaddrs.h>
#  include <net/if.h>
   typedef int gsock;
#  define GS_BAD (-1)
#  define gclose close
static void gs_init(void){}
#endif

#define GS_PORT 47821

static int ready_in(gsock s, int ms){
    fd_set f; FD_ZERO(&f); FD_SET(s, &f); struct timeval t = { ms / 1000, (ms % 1000) * 1000 };
    return select((int)s + 1, &f, 0, 0, &t) > 0;
}

/* broadcast addresses: 255.255.255.255, the Wi-Fi Direct subnet, and every local IPv4 network (as /24 on Windows) */
static int targets(struct sockaddr_in *t, int max){
    int n = 0;
    memset(t, 0, sizeof *t * (size_t)max);
    const char *fixed[2] = { "255.255.255.255", "192.168.49.255" };
    for (int i = 0; i < 2 && n < max; i++){ t[n].sin_family = AF_INET; inet_pton(AF_INET, fixed[i], &t[n].sin_addr); n++; }
#ifdef _WIN32
    char hn[256]; struct addrinfo h, *ai = 0; memset(&h, 0, sizeof h); h.ai_family = AF_INET;
    if (!gethostname(hn, sizeof hn) && !getaddrinfo(hn, 0, &h, &ai)){
        for (struct addrinfo *a = ai; a && n < max; a = a->ai_next){
            t[n] = *(struct sockaddr_in *)a->ai_addr; t[n].sin_addr.s_addr |= htonl(0xFF); n++; }
        freeaddrinfo(ai);
    }
#else
    struct ifaddrs *ifa = 0;
    if (!getifaddrs(&ifa)){
        for (struct ifaddrs *i = ifa; i && n < max; i = i->ifa_next)
            if (i->ifa_broadaddr && i->ifa_addr && i->ifa_addr->sa_family == AF_INET && (i->ifa_flags & IFF_BROADCAST)){
                t[n] = *(struct sockaddr_in *)i->ifa_broadaddr; n++; }
        freeifaddrs(ifa);
    }
#endif
    return n;
}

int vrgs_find(const char *game_id, vrgs_session *out, int max, int ms){
    gs_init();
    gsock u = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP); if (u == GS_BAD) return 0;
    int on = 1; setsockopt(u, SOL_SOCKET, SO_BROADCAST, (const char *)&on, sizeof on);
    struct sockaddr_in t[20]; int nt = targets(t, 20), n = 0;
    const char *q = getenv("VRGS_HOST");           /* tests: ask one address directly (e.g. 127.0.0.1) */
    if (q && nt < 20){ memset(&t[nt], 0, sizeof t[nt]); t[nt].sin_family = AF_INET; inet_pton(AF_INET, q, &t[nt].sin_addr); nt++; }
    for (int round = 0; round * 300 < ms; round++){
        for (int i = 0; i < nt; i++){ t[i].sin_port = htons(GS_PORT); sendto(u, "RDGAME?\n", 8, 0, (struct sockaddr *)&t[i], sizeof t[i]); }
        while (ready_in(u, 300)){
            char b[600]; struct sockaddr_in from; socklen_t fl = sizeof from;
            int r = (int)recvfrom(u, b, sizeof b - 1, 0, (struct sockaddr *)&from, &fl); if (r <= 0) break;
            b[r] = 0; char *e = strchr(b, '\n'); if (e) *e = 0;
            vrgs_session s; memset(&s, 0, sizeof s);
            char rest[500] = "";
            if (sscanf(b, "RDGAME! %d %47s %31s %95s %499[^\n]", &s.port, s.id, s.version, s.host, rest) < 4) continue;
            if (strcmp(s.id, game_id)) continue;
            for (char *c = s.host; *c; c++) if (*c == '_') *c = ' ';
            { char *p = strchr(b, '\t'), *f[3] = { s.name, 0, s.players }; int k = 0;  /* \t name \t system \t n/max */
              while (p && k < 3){ char *nx = strchr(p + 1, '\t'); size_t l = nx ? (size_t)(nx - p - 1) : strlen(p + 1);
                  if (f[k]){ size_t cap = k == 0 ? sizeof s.name : sizeof s.players; if (l >= cap) l = cap - 1; memcpy(f[k], p + 1, l); f[k][l] = 0; }
                  p = nx; k++; } }
            inet_ntop(AF_INET, &from.sin_addr, s.ip, sizeof s.ip);
            int dup = 0; for (int i = 0; i < n; i++) if (!strcmp(out[i].ip, s.ip)) dup = 1;
            if (!dup && n < max) out[n++] = s;
        }
    }
    gclose(u);
    return n;
}

static int send_line(gsock s, const char *l){
    char b[600]; int n = snprintf(b, sizeof b, "%s\n", l);
    return send(s, b, n, 0) == n;
}
/* one line (without its end), waiting at most ms per part (ms < 0: until *cancel); 0 on error / cancel */
static int recv_line(gsock s, char *b, int n, int ms, volatile int *cancel){
    int o = 0;
    for (;;){
        if (cancel && *cancel) return 0;
        if (!ready_in(s, ms < 0 ? 250 : ms)){ if (ms < 0) continue; return 0; }
        char c; if (recv(s, &c, 1, 0) != 1) return 0;
        if (c == '\n') break;
        if (c != '\r' && o < n - 1) b[o++] = c;
    }
    b[o] = 0; return 1;
}

int vrgs_join(const vrgs_session *s, const char *version, const char *pc_name, vrgs_start *st,
              volatile int *cancel, void (*status)(int), char *err, int en){
    gs_init();
    err[0] = 0; memset(st, 0, sizeof *st);
    if (strcmp(s->version, version)){ snprintf(err, en, "the phone has version %s, this PC %s", s->version, version); return VRGS_VERSION; }
    if (status) status(VRGS_ST_CONNECT);
    gsock k = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP); if (k == GS_BAD){ snprintf(err, en, "socket"); return VRGS_FAIL; }
    struct sockaddr_in a; memset(&a, 0, sizeof a); a.sin_family = AF_INET; a.sin_port = htons((unsigned short)s->port);
    inet_pton(AF_INET, s->ip, &a.sin_addr);
    int rc = VRGS_FAIL; char l[600], pc[96];
    snprintf(pc, sizeof pc, "%s", pc_name && *pc_name ? pc_name : "PC");
    for (char *c = pc; *c; c++) if (*c == '\t' || *c == '\n') *c = ' ';
    if (connect(k, (struct sockaddr *)&a, sizeof a)){ snprintf(err, en, "cannot connect to the phone"); goto out; }
    snprintf(l, sizeof l, "RDJOIN1 %s\t%s", version, pc);
    if (!send_line(k, l) || !recv_line(k, l, sizeof l, 60000, cancel)){ snprintf(err, en, "no answer from the phone"); goto out; }
    if (!strcmp(l, "FULL")){ rc = VRGS_FULL; snprintf(err, en, "the game is full"); goto out; }
    if (!strncmp(l, "PACK ", 5)){ rc = VRGS_VERSION; snprintf(err, en, "the phone has another version"); send_line(k, "ERR the PC needs the same version"); goto out; }
    if (strcmp(l, "NOPACK")){ snprintf(err, en, "%s", l); goto out; }
    if (!send_line(k, "READY")){ snprintf(err, en, "connection lost"); goto out; }
    if (status) status(VRGS_ST_LOBBY);
    if (!recv_line(k, l, sizeof l, -1, cancel)){ rc = cancel && *cancel ? VRGS_CANCEL : VRGS_FAIL; if (rc == VRGS_FAIL) snprintf(err, en, "the phone left"); goto out; }
    if (sscanf(l, "START %d %d %63s", &st->id, &st->count, st->next) != 3){ snprintf(err, en, "%s", l); goto out; }
    if (!strcmp(st->next, "@")) snprintf(st->next, sizeof st->next, "%s", s->ip);
    while (recv_line(k, l, sizeof l, 10000, cancel) && strcmp(l, "GO")) {}     /* S key=value: Android settings, not used */
    rc = VRGS_OK;
out:
    gclose(k);
    return rc;
}
