/* main_android.c - Virtua Racing as a RecompDroid module (librd_virtuaracing.so).
 *
 * The RecompDroid host (recompdroid/app/src/main/cpp/include/rd_module.h) calls frame() at 57.524 Hz on its render
 * thread (OpenGL ES 3 context current) and audio() on its AAudio thread. The recompiled V60 program runs on its own
 * thread (vr_machine_lancer never returns) and calls vr_frontal_trame() at each vertical blank: there it reads the
 * controls, runs the sound board for one frame, hands the frame over to the render thread and waits. The render
 * thread draws that frame with the PC's OpenGL ES renderer (pc/vr_gles.c, same shaders as the Windows build) into an
 * off-screen target while the game is held, lets the game go on, then shows the target scaled to the screen. The
 * host clock paces the game, as in the Scud Race module this one is modelled on.
 *
 * ROM set: MAME vr.zip, picked in RecompDroid and read in place (pc/vr_romset.c): nothing is extracted.
 * Cabinet memory (nvram.bin, eeprom.bin) lives in host->data_dir, as in the PC's donnees folder.
 * Link play: the PC's link board (pc/vr_reseau.c, "simple" mode): the master waits on port 15112, the slave finds it on
 * the local network by itself; a phone can race a PC. Needs RecompDroid 0.6.2 (network permissions, multicast lock).
 * Not here yet: rumble (no host API), ray tracing tuning. */
#define _GNU_SOURCE
#include "vr.h"
#include "vr_rt.h"
#include "vr_gles.h"
#include "vr_romset.h"
#include "son/vr_son.h"
#include "rd_module.h"
#include <GLES3/gl3.h>
#include <EGL/egl.h>
#include <math.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sched.h>

#ifndef VR_VERSION
#define VR_VERSION "0.0.0"
#endif

static const rd_host_api *g_host;

/* ------------------------------------------------------------------ settings (gear on the game's card)
 * Display: the PC options (launcher "Graphics" tab). Game: the cabinet settings (test menu = launcher "Game" tab),
 * written to the EEPROM at each start when they differ. */
static const char SETTINGS_SPEC[] =
    "#tab|video|Display|Affichage\n"
    "#tab|game|Game|Jeu\n"
    "#tab|net|Network|R\xc3\xa9seau\n"
    "#link|8\n"                               /* RecompDroid Gameshare: up to 8 cabinets in a ring (as the original) */
    "net/buffer|4|Link buffer (master frames in flight: more absorbs Wi-Fi hiccups, the other car shows a bit later)|"
        "Tampon r\xc3\xa9seau (images d'avance du ma\xc3\xaetre : plus = absorbe les \xc3\xa0-coups du Wi-Fi, l'autre voiture un peu plus tard)|"
        "2 (original)=2,3=3,4=4,6=6,8=8|2 (d'origine)=2,3=3,4=4,6=6,8=8\n"
    "video/scale|1|Resolution|R\xc3\xa9solution|Original 496x384=1,2x=2,3x=3,Screen=0|Originale 496x384=1,2x=2,3x=3,\xc3\x89" "cran=0\n"
    "video/msaa|2|Anti-aliasing|Anticr\xc3\xa9nelage|Off=0,2x=2,4x=4|Non=0,2x=2,4x=4\n"
    "video/smooth|1|Smoothness|Fluidit\xc3\xa9|Original (30 fps)=0,Interpolated (60 fps)=1|D'origine (30 images/s)=0,Interpol\xc3\xa9" "es (60 images/s)=1\n"
    "video/render|0|3D renderer|Rendu 3D|GPU=0,Software (original picture)=1|GPU=0,Logiciel (image d'origine)=1\n"
    "video/lighting|0|Lighting|\xc3\x89" "clairage|Original (flat)=0,Smooth=1|D'origine (facettes)=0,Liss\xc3\xa9=1\n"
    "video/transp|0|Transparency|Transparences|Smooth=0,Original dithering=1|Liss\xc3\xa9" "es=0,Tramage d'origine=1\n"
    "video/format|0|Picture format|Format d'affichage|Game's monitor setting=0,4:3=1,16:9=2|R\xc3\xa9glage \xc3\xa9" "cran du jeu=0,4:3=1,16:9=2\n"
    "video/distance|1|Draw distance|Distance d'affichage|Original=0,x2=1,x3=2|D'origine=0,x2=1,x3=2\n"
    "video/rt|0|Ray tracing (shadows, reflections; heavy)|Lancer de rayons (ombres, reflets ; lourd)|Off=0,On=1|Non=0,Oui=1\n"
    "game/coin|26|Coins / credits|Pi\xc3\xa8" "ces / cr\xc3\xa9" "dits|Free play=26,1 coin 1 credit=0,1 coin 2 credits=5,2 coins 1 credit=11,3 coins 1 credit=16|"
        "Partie gratuite=26,1 pi\xc3\xa8" "ce 1 cr\xc3\xa9" "dit=0,1 pi\xc3\xa8" "ce 2 cr\xc3\xa9" "dits=5,2 pi\xc3\xa8" "ces 1 cr\xc3\xa9" "dit=11,3 pi\xc3\xa8" "ces 1 cr\xc3\xa9" "dit=16\n"
    "game/credits|1|Credits to start|Cr\xc3\xa9" "dits pour commencer|1=1,2=2,3=3,4=4,5=5|1=1,2=2,3=3,4=4,5=5\n"
    "game/difficulty|1|Difficulty|Difficult\xc3\xa9|Easy=0,Normal=1,Hard=2,Hardest=3|Facile=0,Normale=1,Difficile=2,Tr\xc3\xa8s difficile=3\n"
    "game/course|0|Course select|Choix du circuit|Players' choice=0,Beginner (Big Forest)=1,Medium (Bay Bridge)=2,Expert (Acropolis)=3|"
        "Au choix des joueurs=0,Beginner (Big Forest)=1,Medium (Bay Bridge)=2,Expert (Acropolis)=3\n"
    "game/mode|0|Race mode|Mode de course|Normal=0,Grand Prix=1|Normal=0,Grand Prix=1\n"
    "game/color|0|Car colour|Couleur de la voiture|Red=0,Blue=1,Yellow=2,Green=3,Black=4,Pink=5,Light blue=6,Orange=7|"
        "Rouge=0,Bleu=1,Jaune=2,Vert=3,Noir=4,Rose=5,Bleu ciel=6,Orange=7\n"
    "game/country|2|Country|Pays|Japan=0,USA=1,Export=2|Japon=0,\xc3\x89tats-Unis=1,Export=2\n"
    "game/monitor|1|Monitor|\xc3\x89" "cran|4:3=0,16:9 wide=1|4:3=0,16:9 large=1\n"
    "game/cabinet|1|Cabinet type|Type de borne|Special=0,Standard=1,Upright=2|Sp\xc3\xa9" "ciale=0,Standard=1,Verticale=2\n"
    "game/time|0|Timer|Chrono|Normal=0,Infinite time (cheat)=1|Normal=0,Temps infini (triche)=1\n"
    /* link play, as the PC's Network tab: same Wi-Fi, same port on both sides; the slave finds the master */
    "net/role|0|Link play (same Wi-Fi as the other cabinet, PC or phone)|Jeu en r\xc3\xa9seau (m\xc3\xaame Wi-Fi que l'autre borne, PC ou t\xc3\xa9l\xc3\xa9phone)|"
        "Off=0,Cabinet 1 (master)=1,Cabinet 2 (slave)=2|D\xc3\xa9sactiv\xc3\xa9=0,Borne 1 (ma\xc3\xaetre)=1,Borne 2 (esclave)=2\n";

/* cabinet setting -> EEPROM setting byte (40DC80 + k, same keys as the PC launcher, vr_win32.c BORNE[]) */
static const struct { const char *key; int k, base, lo, hi; } GAME_KEYS[] = {
    {"game/credits", 0x15, 0, 1, 5}, {"game/coin", 0x10, 0, 0, 26}, {"game/color", 0x22, 0, 0, 7},
    {"game/course", 0x21, 0, 0, 3}, {"game/mode", 0x23, 0, 0, 1}, {"game/country", 0x1B, 0, 0, 2},
    {"game/monitor", 0x0B, 0, 0, 1}, {"game/cabinet", 0x1A, 0, 0, 2}, {"game/difficulty", 0x20, 0, 0, 3}};
static int SCALE = 1, MSAA = 2, SMOOTH = 1;

/* ------------------------------------------------------------------ frame hand-over (game thread <-> render) */
static sem_t g_ready, g_go, g_done;
static atomic_int g_quit, g_paused;
static pthread_t g_game;
static pthread_mutex_t g_in_mx = PTHREAD_MUTEX_INITIALIZER;
static rd_input g_in;

/* sound ring: stereo s16 frames written by the game thread, read by the AAudio thread */
#define RING (1 << 15)
static int16_t g_ring[RING * 2];
static atomic_uint g_rw, g_rr;
static int g_son;

static double now_s(void){ struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }

/* Android keeps threads that wait every frame on its slow cores: the game and render threads go to the faster ones */
static void big_cores(const char *who)
{
    int maxf[16], n = 0, lo = 0x7FFFFFFF;
    for (; n < 16; n++){
        char p[96]; snprintf(p, sizeof p, "/sys/devices/system/cpu/cpu%d/cpufreq/cpuinfo_max_freq", n);
        FILE *f = fopen(p, "r"); if (!f) break;
        if (fscanf(f, "%d", &maxf[n]) != 1) maxf[n] = 0;
        fclose(f); if (maxf[n] < lo) lo = maxf[n];
    }
    cpu_set_t set; CPU_ZERO(&set); int cnt = 0;
    for (int i = 0; i < n; i++) if (maxf[i] > lo){ CPU_SET(i, &set); cnt++; }
    if (cnt && sched_setaffinity(0, sizeof set, &set) == 0) g_host->log(RD_LOG_INFO, "%s thread on %d faster cores of %d", who, cnt, n);
}

/* ------------------------------------------------------------------ controls (game thread)
 * Same bits as the PC (vr_win32.c lire_commandes): [8] 01 coin, 04 test, 08 service, 10 start, 20/40/80 views 1-3;
 * [9] 01 view 4, 10 shift down, 20 shift up; all active low. */
#define VOLANT_MAX 80
static void apply_controls(void)
{
    static int volant_num;                          /* digital steering eases in / out like the PC keyboard */
    rd_input in;
    pthread_mutex_lock(&g_in_mx); in = g_in; pthread_mutex_unlock(&g_in_mx);
    uint32_t b = in.buttons;
    uint8_t b0 = 0xFF, b1 = 0xFF;
    if (b & RD_BTN_COIN) b0 &= ~0x01; if (b & RD_BTN_TEST) b0 &= ~0x04; if (b & RD_BTN_SERVICE) b0 &= ~0x08;
    if (b & RD_BTN_START) b0 &= ~0x10; if (b & RD_BTN_X) b0 &= ~0x20; if (b & RD_BTN_Y) b0 &= ~0x40;
    if (b & RD_BTN_UP) b0 &= ~0x80; if (b & RD_BTN_DOWN) b1 &= ~0x01;
    if (b & RD_BTN_L) b1 &= ~0x10; if (b & RD_BTN_R) b1 &= ~0x20;
    int g = (b & RD_BTN_LEFT) != 0, d = (b & RD_BTN_RIGHT) != 0;
    if (g && !d)      { volant_num -= 4; if (volant_num < -VOLANT_MAX) volant_num = -VOLANT_MAX; }
    else if (d && !g) { volant_num += 4; if (volant_num >  VOLANT_MAX) volant_num =  VOLANT_MAX; }
    else if (volant_num > 0){ volant_num -= 6; if (volant_num < 0) volant_num = 0; }
    else if (volant_num < 0){ volant_num += 6; if (volant_num > 0) volant_num = 0; }
    float s = in.axis[RD_AXIS_STEER];
    int volant = fabsf(s) > 0.001f ? (int)lroundf(s * VOLANT_MAX) : volant_num;
    if (volant < -VOLANT_MAX) volant = -VOLANT_MAX; if (volant > VOLANT_MAX) volant = VOLANT_MAX;
    float gaz = in.axis[RD_AXIS_ACCEL], frein = in.axis[RD_AXIS_BRAKE];
    if (b & RD_BTN_A) gaz = 1; if (b & RD_BTN_B) frein = 1;
    if (gaz < 0) gaz = 0; if (gaz > 1) gaz = 1; if (frein < 0) frein = 0; if (frein > 1) frein = 1;
    vr_entrees[0] = (uint8_t)(0x80 + volant);
    vr_entrees[1] = (uint8_t)(1 + (int)(gaz * 254.0f));
    vr_entrees[2] = (uint8_t)(1 + (int)(frein * 254.0f));
    vr_entrees[8] = b0; vr_entrees[9] = b1;
}

static void sound_frame(void)
{
    static int16_t buf[2048];
    if (!g_son) return;
    int n = vr_son_trame(buf);
    unsigned w = atomic_load(&g_rw), r = atomic_load(&g_rr);
    if (w - r + (unsigned)n > RING - 16) return;    /* the reader stalled (pause): drop */
    for (int i = 0; i < n; i++){ unsigned k = (w + (unsigned)i) & (RING - 1); g_ring[2*k] = buf[2*i]; g_ring[2*k+1] = buf[2*i+1]; }
    atomic_store(&g_rw, w + (unsigned)n);
}

static void link_log(void);
/* the link state text is Latin-1 (PC window title): plain ASCII for the log */
static void ascii(char *t)
{
    for (unsigned char *q = (unsigned char *)t; *q; q++) if (*q > 127)
        *q = *q == 0x85 ? '.' : (*q >= 0xE0 && *q <= 0xE5) ? 'a' : *q == 0xE7 ? 'c' : (*q >= 0xEC && *q <= 0xEF) ? 'i' : 'e';
}
/* called by the machine at each vertical blank, on the game thread */
void vr_frontal_trame(void)
{
    if (atomic_load(&g_quit)){ vr_nvram_sauver(); sem_post(&g_done); pthread_exit(NULL); }
    if (vr_trame() % 600 == 0) vr_nvram_sauver();                 /* every ~10 s */
    apply_controls();
    sound_frame();
    link_log();
    sem_post(&g_ready);                                           /* the render thread draws this frame... */
    while (!atomic_load(&g_quit)){                                /* ...and lets the game go on */
        struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts);
        ts.tv_nsec += 100 * 1000000; if (ts.tv_nsec >= 1000000000){ ts.tv_sec++; ts.tv_nsec -= 1000000000; }
        if (sem_timedwait(&g_go, &ts) == 0) break;
    }
    if (atomic_load(&g_quit)){ vr_nvram_sauver(); sem_post(&g_done); pthread_exit(NULL); }
}
/* link state changes go to the log (game thread, at each vblank) */
static void link_log(void)
{
    static char prec[128];
    if (!vr_reseau_actif || !strcmp(prec, vr_reseau_etat)) return;
    snprintf(prec, sizeof prec, "%s", vr_reseau_etat);
    char t[128]; snprintf(t, sizeof t, "%s", vr_reseau_etat);
    ascii(t);
    g_host->log(RD_LOG_INFO, "link (frame %u): %s", vr_trame(), t);
}
static void *game_main(void *p)
{
    (void)p;
    big_cores("game");
    g_host->log(RD_LOG_INFO, "game starts");
    vr_machine_lancer();                                          /* does not return while the game runs */
    g_host->log(RD_LOG_ERROR, "game returned");
    sem_post(&g_done);
    return NULL;
}
static void erreur_machine(const char *m){ if (g_host) g_host->log(RD_LOG_ERROR, "%s", m); }

/* ------------------------------------------------------------------ audio (AAudio thread) */
static void audio(int16_t *out, int frames)
{
    unsigned r = atomic_load(&g_rr), w = atomic_load(&g_rw);
    if (w - r > 4 * 835 + 512) r = w - 3 * 835;                   /* too far behind (after a pause): catch up */
    for (int i = 0; i < frames; i++){
        if (r != w && !atomic_load(&g_paused)){ unsigned k = r & (RING - 1); out[2*i] = g_ring[2*k]; out[2*i+1] = g_ring[2*k+1]; r++; }
        else out[2*i] = out[2*i+1] = 0;
    }
    atomic_store(&g_rr, r);
}

/* ------------------------------------------------------------------ drawing (render thread) */
static int g_gl_tried, g_gl_ok;
static GLuint g_fbo, g_tex; static int g_tw, g_th;
static GLuint g_prog, g_vao, g_vbo; static GLint g_u;
static const char *VS = "#version 300 es\nlayout(location=0) in vec2 p; out vec2 uv;\n"
                        "void main(){ uv = p * 0.5 + 0.5; gl_Position = vec4(p, 0.0, 1.0); }\n";
static const char *FS = "#version 300 es\nprecision mediump float; in vec2 uv; out vec4 o; uniform sampler2D t;\n"
                        "void main(){ o = vec4(texture(t, uv).rgb, 1.0); }\n";
static GLuint shader(GLenum ty, const char *src)
{
    GLuint s = glCreateShader(ty); glShaderSource(s, 1, &src, 0); glCompileShader(s);
    GLint ok = 0; glGetShaderiv(s, GL_COMPILE_STATUS, &ok); return ok ? s : 0;
}
static void gl_init(void)
{
    g_gl_tried = 1;
    g_host->log(RD_LOG_INFO, "GPU: %s / %s", (const char *)glGetString(GL_RENDERER), (const char *)glGetString(GL_VERSION));
    if (!vrg_init()){ g_host->log(RD_LOG_ERROR, "renderer refused: %s", vrg_erreur); return; }
    g_host->log(RD_LOG_INFO, "renderer ready; ray tracing %s %s", vrg_rt_ok ? "available" : "unavailable", vrg_rt_ok ? "" : vrg_rt_erreur);
    GLuint v = shader(GL_VERTEX_SHADER, VS), f = shader(GL_FRAGMENT_SHADER, FS);
    g_prog = glCreateProgram(); glAttachShader(g_prog, v); glAttachShader(g_prog, f); glLinkProgram(g_prog);
    GLint ok = 0; glGetProgramiv(g_prog, GL_LINK_STATUS, &ok);
    if (!v || !f || !ok){ g_host->log(RD_LOG_ERROR, "present shader refused"); return; }
    g_u = glGetUniformLocation(g_prog, "t");
    static const float quad[8] = { -1,-1, 1,-1, -1,1, 1,1 };
    glGenVertexArrays(1, &g_vao); glBindVertexArray(g_vao);
    glGenBuffers(1, &g_vbo); glBindBuffer(GL_ARRAY_BUFFER, g_vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof quad, quad, GL_STATIC_DRAW);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 8, (void *)0); glEnableVertexAttribArray(0);
    glBindVertexArray(0);
    g_gl_ok = 1;
}
/* off-screen picture at rw x rh (the displayed zone's shape) */
static void target(int rw, int rh)
{
    if (rw == g_tw && rh == g_th) return;
    if (!g_fbo){ glGenFramebuffers(1, &g_fbo); glGenTextures(1, &g_tex); }
    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, g_tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, rw, rh, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindFramebuffer(GL_FRAMEBUFFER, g_fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_tex, 0);
    glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    g_tw = rw; g_th = rh;
    g_host->log(RD_LOG_INFO, "picture %dx%d, MSAA %d", rw, rh, vrg_aa);
}

static double pf_t0, pf_draw, pf_game_wait; static int pf_n, pf_new;
static void frame(const rd_input *in)
{
    pthread_mutex_lock(&g_in_mx); g_in = *in; pthread_mutex_unlock(&g_in_mx);
    if (!g_gl_tried){ gl_init(); big_cores("render"); }
    EGLDisplay dpy = eglGetCurrentDisplay(); EGLSurface su = eglGetCurrentSurface(EGL_DRAW);
    EGLint W = 0, H = 0; eglQuerySurface(dpy, su, EGL_WIDTH, &W); eglQuerySurface(dpy, su, EGL_HEIGHT, &H);
    if (W <= 0 || H <= 0) return;
    int x, y, w, h; vrg_zone(W, H, &x, &y, &w, &h);
    int rh = SCALE <= 0 ? h : VR_HAUT * SCALE; if (rh > h) rh = h;
    int rw = (int)((double)w * rh / h + 0.5);
    struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_nsec += 40 * 1000000; if (ts.tv_nsec >= 1000000000){ ts.tv_sec++; ts.tv_nsec -= 1000000000; }
    double t0 = now_s();
    int got = sem_timedwait(&g_ready, &ts) == 0;
    double t1 = now_s();
    if (got){                                                     /* a new frame; the game is held meanwhile */
        if (g_gl_ok){
            /* in-between pictures: the game draws at 30 Hz; with one frame of delay, every frame gets its own scene */
            vrg_interp = SMOOTH && vrg_gpu;
            if (vrg_interp){ vr_interp_noter(vr_memoire(), vr_liste_affichee(), vr_rendu3d_actif(), vr_trame()); vrg_T = (double)vr_trame() - 1; }
            target(rw, rh); vrg_sortie = g_fbo; vrg_dessiner(rw, rh); vrg_sortie = 0;
        }
        else if (vr_rendu3d_actif()) vr_rendu_envois(vr_memoire(), vr_liste_affichee());
        sem_post(&g_go);
        pf_new++;
    }
    double t2 = now_s();
    glBindFramebuffer(GL_FRAMEBUFFER, 0); glViewport(0, 0, W, H);
    glDisable(GL_SCISSOR_TEST); glDisable(GL_BLEND); glDisable(GL_DEPTH_TEST);
    glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT);
    if (g_gl_ok && g_tex){
        glViewport(x, H - y - h, w, h);
        glUseProgram(g_prog); glBindVertexArray(g_vao);
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, g_tex); glUniform1i(g_u, 0);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        glBindVertexArray(0); glViewport(0, 0, W, H);
    }
    static int errs;
    for (GLenum e; errs < 10 && (e = glGetError()) != GL_NO_ERROR; errs++) g_host->log(RD_LOG_ERROR, "GL error 0x%04X", e);
    /* timing line every 2 s (shown by RecompDroid) */
    pf_n++; pf_draw += got ? t2 - t1 : 0; pf_game_wait += t1 - t0;
    double t = now_s(); if (pf_t0 == 0) pf_t0 = t;
    if (t - pf_t0 >= 2.0){
        char net[200] = "";
        if (vr_reseau_actif){                                     /* link state, ASCII (the PC text has accents) */
            snprintf(net, sizeof net, " | link: %s", vr_reseau_etat);
            ascii(net);
        }
        g_host->log(RD_LOG_INFO, "perf: %.1f fps | draw %.1f ms | wait for the game %.1f ms | %dx%d MSAA %d%s%s",
                    pf_new / (t - pf_t0), pf_new ? pf_draw * 1e3 / pf_new : 0.0, pf_game_wait * 1e3 / pf_n, g_tw, g_th, vrg_aa,
                    vrg_rt && vrg_rt_ok ? " | ray tracing on" : "", net);
        pf_t0 = t; pf_n = pf_new = 0; pf_draw = pf_game_wait = 0;
    }
}

/* ------------------------------------------------------------------ entry points */
/* text value of a host setting (rd_setting_str of newer rd_module.h, kept here to build against older headers) */
static int setting_text(const rd_host_api *h, const char *key, char *buf, size_t n)
{
    size_t k = strlen(key);
    for (const char *p = h && h->settings ? h->settings : ""; *p; ){
        if (!strncmp(p, key, k) && p[k] == '='){
            const char *v = p + k + 1, *e = strchr(v, '\n'); size_t l = e ? (size_t)(e - v) : strlen(v);
            if (l >= n) l = n - 1;
            memcpy(buf, v, l); buf[l] = 0; return 1;
        }
        p = strchr(p, '\n'); if (!p) break; p++;
    }
    return 0;
}
#ifdef VR_JEU_EXTERNE
/* The module holds no code of the game (pc/vr_jeu.c): the PC launcher put the program translated from the player's
   vr.zip (gen_all_pc.c, tgp_prog.h) in the .rdpack, which RecompDroid unpacked next to this library. */
#include <dlfcn.h>
static char PACK[1024];
static void *fichier_jeu(const char *nom, size_t *taille){
    if (strcmp(nom, "gen_all_pc.c") && strcmp(nom, "tgp_prog.h")) return vr_romset_fichier(nom, taille);
    char p[1200]; snprintf(p, sizeof p, "%s/%s", PACK, nom);
    FILE *f = fopen(p, "rb"); if (!f) return 0;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    void *b = n > 0 ? malloc((size_t)n) : 0;
    if (!b || fread(b, 1, (size_t)n, f) != (size_t)n){ fclose(f); free(b); return 0; }
    fclose(f); if (taille) *taille = (size_t)n; return b;
}
#endif
static int init(const rd_host_api *host)
{
    g_host = host;
    if (!host->game_path){ host->log(RD_LOG_ERROR, "no ROM set given (vr.zip)"); return -1; }
    host->log(RD_LOG_INFO, "Virtua Racing %s: reading ROM set %s", VR_VERSION, host->game_path);
    if (!vr_romset_ouvrir(host->game_path)){ host->log(RD_LOG_ERROR, "ROM set: %s", vr_romset_erreur()); return -1; }
    vr_fichier_memoire = vr_romset_fichier;
#ifdef VR_JEU_EXTERNE
    { Dl_info di; PACK[0] = 0;
      if (dladdr((void *)init, &di) && di.dli_fname){ snprintf(PACK, sizeof PACK, "%s", di.dli_fname); char *q = strrchr(PACK, '/'); if (q) *q = 0; }
      char p[1200]; snprintf(p, sizeof p, "%s/gen_all_pc.c", PACK);
      if (access(p, R_OK)){
          host->log(RD_LOG_ERROR, "this pack has no translated program (%s): make it again with the PC launcher "
                    "(\"Generate the Android version\", Virtua Racing 1.4.4 or later)", p);
          return -1;
      }
      vr_fichier_memoire = fichier_jeu; }
#endif
    if (vr_machine_init(host->data_dir) || vr_rendu_init(host->data_dir)){
#ifdef VR_JEU_EXTERNE
        { const char *vr_jeu_erreur(void); const char *e = vr_jeu_erreur();
          if (e && e[0]){ host->log(RD_LOG_ERROR, "translated program: %s (pack made by another version? make it again "
                                    "with the PC launcher of the same version)", e); return -1; } }
#endif
        host->log(RD_LOG_ERROR, "ROM set incomplete: %s", vr_romset_erreur()); return -1;
    }
    extern void (*vr_rappel_erreur)(const char *);
    vr_rappel_erreur = erreur_machine;
    /* display settings */
    SCALE = rd_setting_int(host, "video/scale", 1); if (SCALE < 0) SCALE = 0; if (SCALE > 4) SCALE = 4;
    MSAA = rd_setting_int(host, "video/msaa", 2);
    vrg_aa = MSAA == 0 ? 0 : MSAA <= 2 ? 2 : 4;
    vrg_gpu = rd_setting_int(host, "video/render", 0) == 0;
    SMOOTH = rd_setting_int(host, "video/smooth", 1) != 0;
    vr_rendu_lissage(rd_setting_int(host, "video/lighting", 0) ? 50.0f : 0.0f);
    vrg_trame = rd_setting_int(host, "video/transp", 0) != 0;
    vrg_format = rd_setting_int(host, "video/format", 0); if (vrg_format < 0 || vrg_format > 2) vrg_format = 0;
    { int d = rd_setting_int(host, "video/distance", 1); vr_distance = d == 0 ? 0 : d == 1 ? 5 : 8; }
    vrg_rt = rd_setting_int(host, "video/rt", 0) != 0;
    vr_temps_infini = rd_setting_int(host, "game/time", 0) != 0;
    /* cabinet settings: from the EEPROM (game reads it at boot), written when they differ; no link board here */
    vr_reglages_depuis_eeprom();
    int n = 0;
    for (unsigned i = 0; i < sizeof GAME_KEYS / sizeof GAME_KEYS[0]; i++){
        int v = rd_setting_int(host, GAME_KEYS[i].key, -1000);
        if (v < GAME_KEYS[i].lo || v > GAME_KEYS[i].hi) continue;
        if (vr_reglage_eeprom(GAME_KEYS[i].k) != v + GAME_KEYS[i].base){ vr_reglage_ecrire(GAME_KEYS[i].k, v + GAME_KEYS[i].base); n++; }
    }
    /* LINK ID (0x0C): the game reads it at boot and waits for the other cabinet when it is 1 or 2 */
    int role = rd_setting_int(host, "net/role", 0); if (role < 0 || role > 2) role = 0;
    /* Wi-Fi Direct group made by RecompDroid (0.10.0, "link play without a network"): the role comes from the group
       (host = cabinet 1, guest = cabinet 2) and the slave connects to the host's address, no LAN discovery */
    char pair[64] = "";
    int direct = setting_text(host, "rd.link", pair, sizeof pair) && !strcmp(pair, "direct");
    /* Gameshare (RecompDroid 0.13.0): cabinet number and next cabinet of a ring of up to 8 phones */
    int ring_id = direct ? rd_setting_int(host, "rd.link.id", 0) : 0;
    char ring_next[64] = "";
    if (ring_id >= 1 && ring_id <= 8 && setting_text(host, "rd.link.next", ring_next, sizeof ring_next)) role = ring_id == 1 ? 1 : 2;
    else ring_id = 0;
    if (direct && !ring_id){
        role = rd_setting_int(host, "rd.link.owner", 0) ? 1 : 2;
        if (!setting_text(host, "rd.link.peer", pair, sizeof pair)) snprintf(pair, sizeof pair, "192.168.49.1");
    }
    if (vr_reglage_eeprom(0x0C) != role){ vr_reglage_ecrire(0x0C, role); n++; }
    host->log(RD_LOG_INFO, "%d cabinet settings written", n);
    vr_reseau_actif = role != 0;
    vr_reseau_mode = 0;                                           /* simple mode: one connection, LAN discovery */
    vr_reseau_port_local = vr_reseau_port_distant = 15112;
    vr_reseau_hote[0] = 0;
    if (direct && role == 2 && !ring_id) snprintf(vr_reseau_hote, sizeof vr_reseau_hote, "%s", pair);
    vr_reseau_avance = rd_setting_int(host, "net/buffer", 4); if (vr_reseau_avance < 1) vr_reseau_avance = 1; if (vr_reseau_avance > 10) vr_reseau_avance = 10;
    int ring_count = ring_id ? rd_setting_int(host, "rd.link.count", 0) : 0;
    if (ring_id && ring_count == 2){                              /* two cabinets: the simple mode (one connection, */
        char peer[64] = "";                                       /* two frames in flight: Wi-Fi jitter tolerated) */
        if (role == 2 && setting_text(host, "rd.link.peer", peer, sizeof peer)) snprintf(vr_reseau_hote, sizeof vr_reseau_hote, "%s", peer);
        host->log(RD_LOG_INFO, "link play (Gameshare): cabinet %d of 2, simple mode, master %s", ring_id, role == 2 ? peer : "here");
    } else if (ring_id){                                          /* MAME's ring: listen here, send to the next one */
        vr_reseau_mode = 1;
        snprintf(vr_reseau_hote, sizeof vr_reseau_hote, "%s", ring_next);
        host->log(RD_LOG_INFO, "link play (Gameshare): cabinet %d of %d, next %s", ring_id, rd_setting_int(host, "rd.link.count", 0), ring_next);
    }
    if (direct && !ring_id) host->log(RD_LOG_INFO, "link play over Wi-Fi Direct: %s, host %s", role == 1 ? "hosting" : "joined", pair);
    if (role){ char ip[64]; vr_reseau_adresse_locale(ip, sizeof ip);
               host->log(RD_LOG_INFO, "link play: cabinet %d (%s), this device %s, port %d", role, role == 1 ? "master" : "slave", ip, vr_reseau_port_local); }
    /* sound board */
    if (vr_son_init(host->data_dir) == 0){ extern void (*vr_rappel_son)(uint8_t); vr_rappel_son = vr_son_octet; g_son = 1; }
    else host->log(RD_LOG_WARN, "sound board data missing: no sound");
    sem_init(&g_ready, 0, 0); sem_init(&g_go, 0, 0); sem_init(&g_done, 0, 0);
    pthread_attr_t a; pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, 64u << 20);                    /* the recompiled V60 code wants a deep stack */
    int rc = pthread_create(&g_game, &a, game_main, NULL);
    pthread_attr_destroy(&a);
    if (rc){ host->log(RD_LOG_ERROR, "cannot start the game thread (error %d)", rc); return -1; }
    return 0;
}
static void pause_(int p){ atomic_store(&g_paused, p); }
static void shutdown_(void)
{
    atomic_store(&g_quit, 1);
    sem_post(&g_go);
    struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts); ts.tv_sec += 2;
    if (sem_timedwait(&g_done, &ts) != 0) g_host->log(RD_LOG_WARN, "game thread did not stop; cabinet memory may not be saved");
    /* global state stays: RecompDroid ends the game's process after shutdown */
}

static const rd_module_info g_info = {
    RD_ABI_VERSION, "virtuaracing", "Virtua Racing", "Sega Model 1", VR_VERSION, "vr.zip",
    VR_LARG, VR_HAUT, 4.0f / 3.0f, (float)VR_TRAME_HZ, VR_SON_TAUX, RD_FLAG_GL | RD_FLAG_LINK, SETTINGS_SPEC
};
static const rd_module g_module = { &g_info, init, frame, audio, pause_, shutdown_ };

RD_EXPORT const rd_module *rd_get_module(void){ return &g_module; }
