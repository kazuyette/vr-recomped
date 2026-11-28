/* Generation of the game's translated program on the player's machine (build option VR_JEU_EXTERNE).
 *
 * The published executable holds no code of the game (see vr_jeu.c). At first start, and again after an update,
 * it runs the generator that ships next to it, on the player's own ROM set:
 *     <exe folder>/gen/tools/genvr.py <vr.zip> --dasm <gen/vrdasm> --work <donnees/gen_travail> --out <donnees>
 * with gen/python/python.exe on Windows (embedded Python) and python3 elsewhere (or gen/python/bin/python3).
 * The result, donnees/gen_all_pc.c and donnees/tgp_prog.h, is compiled at every start by vr_jeu.c.
 * donnees/gen.stamp holds the version that generated them: another version generates again.
 * The generator prints "@ <percent> <message>" lines; they go to the caller's progress function.
 */
#ifdef VR_JEU_EXTERNE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#define SEP "\\"
#else
#include <unistd.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <poll.h>
#define SEP "/"
#endif

typedef void (*vr_gen_progres_t)(void *u, int pct, const char *msg);

static int existe(const char *p){ FILE *f = fopen(p, "rb"); if (f) fclose(f); return f != 0; }

/* 1 when donnees holds the translated program made by this version */
int vr_gen_a_jour(const char *donnees, const char *version){
    char p[1200], l[128] = "";
    snprintf(p, sizeof p, "%s" SEP "gen_all_pc.c", donnees); if (!existe(p)) return 0;
    snprintf(p, sizeof p, "%s" SEP "tgp_prog.h", donnees); if (!existe(p)) return 0;
    snprintf(p, sizeof p, "%s" SEP "gen.stamp", donnees);
    FILE *f = fopen(p, "r"); if (!f) return 0;
    if (!fgets(l, sizeof l, f)) l[0] = 0;
    fclose(f);
    l[strcspn(l, "\r\n")] = 0;
    return !strcmp(l, version);
}

/* one line of the generator's output */
static void ligne(const char *l, vr_gen_progres_t cb, void *u, char *err, size_t nerr){
    if (l[0] == '@' && l[1] == ' '){
        int pct = atoi(l + 2); const char *m = strchr(l + 2, ' ');
        if (cb) cb(u, pct, m ? m + 1 : "");
        return;
    }
    if (!l[0]) return;
    /* keep the last lines: they explain a failure */
    size_t a = strlen(err), b = strlen(l);
    if (b + 2 >= nerr) { snprintf(err, nerr, "%s", l + b - (nerr - 2)); return; }
    if (a + b + 2 >= nerr){ size_t c = a + b + 2 - nerr; memmove(err, err + c, a - c + 1); a -= c; }
    if (a){ err[a++] = '\n'; err[a] = 0; }
    memcpy(err + a, l, b + 1);
}

/* splits the bytes read into lines */
typedef struct { char l[1024]; size_t n; } tampon_t;
static void lire(tampon_t *t, const char *b, size_t n, vr_gen_progres_t cb, void *u, char *err, size_t nerr){
    for (size_t i = 0; i < n; i++){
        if (b[i] == '\n' || b[i] == '\r'){ t->l[t->n] = 0; ligne(t->l, cb, u, err, nerr); t->n = 0; }
        else if (t->n < sizeof t->l - 1) t->l[t->n++] = b[i];
    }
}

/* Runs the generator. exe_dossier: folder of the executable (holds gen/). 0 = done; otherwise err holds the
   reason (the generator's last lines). cb is also called with pct < 0 while waiting, to keep a window alive. */
int vr_gen_lancer(const char *exe_dossier, const char *zip, const char *donnees, const char *version,
                  vr_gen_progres_t cb, void *u, char *err, size_t nerr){
    char g[1200], py[1300], script[1300], dasm[1300], travail[1300];
    err[0] = 0;
    snprintf(g, sizeof g, "%s" SEP "gen", exe_dossier);
    snprintf(script, sizeof script, "%s" SEP "tools" SEP "genvr.py", g);
    snprintf(travail, sizeof travail, "%s" SEP "gen_travail", donnees);
    if (!existe(script)){ snprintf(err, nerr, "missing: %s", script); return -1; }
    if (!zip || !zip[0]){ snprintf(err, nerr, "no ROM set (vr.zip) chosen"); return -1; }
#ifdef _WIN32
    snprintf(py, sizeof py, "%s\\python\\python.exe", g);
    snprintf(dasm, sizeof dasm, "%s\\vrdasm.exe", g);
    if (!existe(py)){ snprintf(err, nerr, "missing: %s", py); return -1; }
    char cmd[8000];
    snprintf(cmd, sizeof cmd, "\"%s\" -E -s -B \"%s\" \"%s\" --dasm \"%s\" --work \"%s\" --out \"%s\" --stamp \"%s\"",
             py, script, zip, dasm, travail, donnees, version);
    SECURITY_ATTRIBUTES sa = { sizeof sa, 0, TRUE };
    HANDLE rd, wr;
    if (!CreatePipe(&rd, &wr, &sa, 0)){ snprintf(err, nerr, "CreatePipe failed"); return -1; }
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOA si; memset(&si, 0, sizeof si); si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES; si.hStdOutput = wr; si.hStdError = wr; si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    PROCESS_INFORMATION pi;
    if (!CreateProcessA(0, cmd, 0, 0, TRUE, CREATE_NO_WINDOW, 0, 0, &si, &pi)){
        CloseHandle(rd); CloseHandle(wr); snprintf(err, nerr, "cannot start %s", py); return -1;
    }
    CloseHandle(wr);
    tampon_t t = { "", 0 };
    for (;;){
        DWORD dispo = 0, n = 0; char b[4096];
        if (!PeekNamedPipe(rd, 0, 0, 0, &dispo, 0)) break;            /* closed: the generator ended */
        if (!dispo){ if (cb) cb(u, -1, 0); Sleep(15); continue; }
        if (!ReadFile(rd, b, dispo < sizeof b ? dispo : sizeof b, &n, 0) || !n) break;
        lire(&t, b, n, cb, u, err, nerr);
    }
    t.l[t.n] = 0; ligne(t.l, cb, u, err, nerr);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1; GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess); CloseHandle(pi.hThread); CloseHandle(rd);
    if (code) { if (!err[0]) snprintf(err, nerr, "the generator failed (code %lu)", (unsigned long)code); return -1; }
#else
    snprintf(py, sizeof py, "%s/python/bin/python3", g);
    if (!existe(py)) snprintf(py, sizeof py, "python3");
    snprintf(dasm, sizeof dasm, "%s/vrdasm", g);
    int p[2]; if (pipe(p)){ snprintf(err, nerr, "pipe failed"); return -1; }
    pid_t pid = fork();
    if (pid < 0){ close(p[0]); close(p[1]); snprintf(err, nerr, "fork failed"); return -1; }
    if (!pid){
        dup2(p[1], 1); dup2(p[1], 2); close(p[0]); close(p[1]);
        execlp(py, py, "-E", "-s", "-B", script, zip, "--dasm", dasm, "--work", travail, "--out", donnees,
               "--stamp", version, (char *)0);
        printf("cannot start %s (install Python 3)\n", py);
        _exit(127);
    }
    close(p[1]);
    tampon_t t = { "", 0 };
    for (;;){
        struct pollfd q = { p[0], POLLIN, 0 };
        int r = poll(&q, 1, 15);
        if (r == 0){ if (cb) cb(u, -1, 0); continue; }
        if (r < 0) break;
        char b[4096]; ssize_t n = read(p[0], b, sizeof b);
        if (n <= 0) break;
        lire(&t, b, (size_t)n, cb, u, err, nerr);
    }
    t.l[t.n] = 0; ligne(t.l, cb, u, err, nerr);
    close(p[0]);
    int st = 0; waitpid(pid, &st, 0);
    if (!WIFEXITED(st) || WEXITSTATUS(st)){ if (!err[0]) snprintf(err, nerr, "the generator failed"); return -1; }
#endif
    if (!vr_gen_a_jour(donnees, version)){ if (!err[0]) snprintf(err, nerr, "the generator wrote nothing"); return -1; }
    err[0] = 0;
    return 0;
}
#endif
