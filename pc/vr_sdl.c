/* Virtua Racing, native recompilation: Linux front end (SDL2 + OpenGL ES 3).
 *
 * Same machine, renderer and settings as the Windows build (vr_win32.c), the picture drawn by vr_gles.c (the
 * Android renderer, OpenGL ES 3.0, ray tracing with ES 3.1). The launcher is the in-game settings menu (O key, or
 * the controller's Guide button / Back + Start), drawn here with an embedded font (vr_police.h); the settings file
 * is the same as on Windows (donnees/reglages_pc.txt, lines this front end does not know are kept).
 *
 * The ROM set is MAME's vr.zip read in place (vr_romset.c): given on the command line, chosen in the menu or
 * dropped on the window, or vr.zip next to the executable; the old extracted files in donnees/ still work.
 * Data folder: donnees/ next to the executable when it is writable, else $XDG_DATA_HOME/virtuaracing.
 *
 * Keys (as on Windows): arrows = steering / accelerator / brake, A shift up, Z shift down, F1-F4 views, 1 start,
 * 5 coin, F9 service, F10 test, O settings, Esc quit, F11 or Alt+Enter full screen, M sound, W format, D draw
 * distance, T infinite time, R ray tracing, F5-F8 renderer / lighting / anti-aliasing / transparency.
 * Controller (SDL game controller): left stick steering, RT accelerator, LT brake, A shift up, B shift down,
 * X / Y / LB / RB views, Start, Back = coin. Wheel (any other joystick): axis 0 steering, pedal axes and shift
 * buttons set in the menu, force feedback through SDL haptic (spring / constant force / sine, as on Windows). */
#define _GNU_SOURCE
#include <SDL2/SDL.h>
#include <GLES3/gl3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <math.h>
#include <unistd.h>
#include <errno.h>
#include <sys/stat.h>
#include <limits.h>
#include "vr.h"
#include "vr_gles.h"
#include "vr_romset.h"
#include "son/vr_son.h"
#if __has_include("version.h")
#include "version.h"
#endif
#ifndef VR_VERSION
#define VR_VERSION "dev"
#endif
#ifndef VR_VERSION_FULL
#define VR_VERSION_FULL VR_VERSION
#endif
#include "vr_police.h"

static char DOSSIER[PATH_MAX], EXE_DIR[PATH_MAX], EXE[PATH_MAX];
static char **ARGV;
static SDL_Window *FEN;
static SDL_GLContext CTX;
static int QUITTER;

/* ------------------------------------------------------------------ language
   Interface strings are English in the code; launcher.ini next to the executable translates them ([lang.<code>]
   sections, "English=translation", UTF-8, \n for a new line), the code being the system language (LANG). */
#define NTR 512
static struct { char *en, *loc; } TRT[NTR]; static int NTRN;
static void deseq(char *t){
    char *o = t;
    for (char *i = t; *i; i++){
        if (i[0] == '\\' && i[1] == 'n'){ *o++ = '\n'; i++; }
        else if (i[0] == '\\' && i[1] == '\\'){ *o++ = '\\'; i++; }
        else *o++ = *i;
    }
    *o = 0;
}
static void langue_charger(void){
    char nom[PATH_MAX + 32]; snprintf(nom, sizeof nom, "%s/launcher.ini", EXE_DIR);
    FILE *f = fopen(nom, "rb"); if (!f) return;
    char l[2048], sec[64] = "", choix[16] = "auto", code[16] = "en";
    while (fgets(l, sizeof l, f)){
        char *e = l + strlen(l); while (e > l && (e[-1] == '\n' || e[-1] == '\r' || e[-1] == ' ')) *--e = 0;
        if (l[0] == '[' && strchr(l, ']')){ *strchr(l, ']') = 0; snprintf(sec, sizeof sec, "%s", l + 1); continue; }
        if (!strcmp(sec, "launcher") && !strncmp(l, "lang=", 5)) snprintf(choix, sizeof choix, "%s", l + 5);
    }
    if (strcasecmp(choix, "auto")) snprintf(code, sizeof code, "%s", choix);
    else {
        const char *v = getenv("LC_ALL"); if (!v || !*v) v = getenv("LC_MESSAGES"); if (!v || !*v) v = getenv("LANG");
        if (v && *v && strcmp(v, "C") && strcmp(v, "POSIX")){ int i = 0; for (; v[i] && v[i] != '_' && v[i] != '.' && i < 15; i++) code[i] = v[i]; code[i] = 0; }
    }
    char voulue[64]; snprintf(voulue, sizeof voulue, "lang.%s", code);
    rewind(f); sec[0] = 0;
    while (fgets(l, sizeof l, f)){
        char *e = l + strlen(l); while (e > l && (e[-1] == '\n' || e[-1] == '\r')) *--e = 0;
        char *d = l; if ((unsigned char)d[0] == 0xEF && (unsigned char)d[1] == 0xBB && (unsigned char)d[2] == 0xBF) d += 3;
        if (d[0] == '[' && strchr(d, ']')){ *strchr(d, ']') = 0; snprintf(sec, sizeof sec, "%s", d + 1); continue; }
        if (strcasecmp(sec, voulue) || d[0] == ';' || d[0] == '#') continue;
        char *eg = strchr(d, '='); if (!eg || NTRN >= NTR) continue;
        *eg = 0;
        TRT[NTRN].en = strdup(d); deseq(TRT[NTRN].en);
        TRT[NTRN].loc = strdup(eg + 1); deseq(TRT[NTRN].loc); NTRN++;
    }
    fclose(f);
}
static const char *tr(const char *en){
    for (int i = 0; i < NTRN; i++) if (!strcmp(TRT[i].en, en)) return TRT[i].loc;
    return en;
}

/* ------------------------------------------------------------------ PC settings (donnees/reglages_pc.txt) */
static int MODE_GPU = 1, IMAGES = 1, RT_ON = 0, LISSE = 0, AA = 4, TRAME = 0, FORMAT = 0, SON_MUET = 0, VIB = 1;
static int PLEIN_ECRAN = 0, VOLANT_INV = 0, V_GAZ = 2, V_FREIN = 3, V_PASSER = 5, V_RETRO = 4;   /* wheel: axes / buttons */
static char ROMSET[PATH_MAX];
static char *AUTRES[256]; static int NAUTRES;      /* lines of the file this front end does not use (kept as is) */
static const char *CLES[] = { "rendu", "images", "rayons", "eclairage", "aa", "transparences", "format", "distance", "son",
    "vibrations", "plein_ecran", "volant_inverse", "sdl_volant_gaz", "sdl_volant_frein", "sdl_volant_passer", "sdl_volant_retro",
    "reseau_mode", "port_local", "hote", "port_distant", "romset", 0 };
static int cle_connue(const char *l){
    for (int i = 0; CLES[i]; i++){ size_t n = strlen(CLES[i]); if (!strncmp(l, CLES[i], n) && (l[n] == ' ' || l[n] == '\n' || !l[n])) return 1; }
    return 0;
}
static void pc_appliquer(void){
    vr_rendu_lissage(LISSE ? 50.0f : 0.0f);
    vrg_gpu = MODE_GPU; vrg_rt = RT_ON; vrg_trame = TRAME; vrg_format = FORMAT;
    if (vrg_aa_max && AA > vrg_aa_max) AA = vrg_aa_max >= 4 ? 4 : 0;
    vrg_aa = AA;
}
static void pc_charger(void){
    char nom[PATH_MAX + 32]; snprintf(nom, sizeof nom, "%s/reglages_pc.txt", DOSSIER);
    FILE *f = fopen(nom, "r"); if (!f) return;
    char l[PATH_MAX + 64], txt[256]; int v;
    while (fgets(l, sizeof l, f)){
        if (l[0] == '#') continue;
        if (!cle_connue(l)){ if (NAUTRES < 256 && l[0] > ' ') AUTRES[NAUTRES++] = strdup(l); continue; }
        if (!strncmp(l, "romset ", 7)){ char *e = l + strlen(l); while (e > l + 7 && (e[-1] == '\n' || e[-1] == '\r')) *--e = 0; snprintf(ROMSET, sizeof ROMSET, "%s", l + 7); continue; }
        if (sscanf(l, "hote %255s", txt) == 1){ snprintf(vr_reseau_hote, sizeof vr_reseau_hote, "%s", strcmp(txt, "auto") ? txt : ""); continue; }
        char cle[64]; if (sscanf(l, "%63s %d", cle, &v) != 2) continue;
        if (!strcmp(cle, "rendu")) MODE_GPU = v == 0;
        else if (!strcmp(cle, "images") && v >= 0 && v <= 2) IMAGES = v;
        else if (!strcmp(cle, "rayons")) RT_ON = v != 0;
        else if (!strcmp(cle, "eclairage")) LISSE = v != 0;
        else if (!strcmp(cle, "aa")) AA = v == 0 ? 0 : v == 1 ? 4 : 8;
        else if (!strcmp(cle, "transparences")) TRAME = v != 0;
        else if (!strcmp(cle, "format") && v >= 0 && v <= 2) FORMAT = v;
        else if (!strcmp(cle, "distance")) vr_distance = v == 0 ? 0 : v == 1 ? 5 : 8;
        else if (!strcmp(cle, "son")) SON_MUET = v != 0;
        else if (!strcmp(cle, "vibrations") && v >= 0 && v <= 2) VIB = v;
        else if (!strcmp(cle, "plein_ecran")) PLEIN_ECRAN = v != 0;
        else if (!strcmp(cle, "volant_inverse")) VOLANT_INV = v != 0;
        else if (!strcmp(cle, "sdl_volant_gaz")) V_GAZ = v;
        else if (!strcmp(cle, "sdl_volant_frein")) V_FREIN = v;
        else if (!strcmp(cle, "sdl_volant_passer")) V_PASSER = v;
        else if (!strcmp(cle, "sdl_volant_retro")) V_RETRO = v;
        else if (!strcmp(cle, "reseau_mode") && (v == 0 || v == 1)) vr_reseau_mode = v;
        else if (!strcmp(cle, "port_local") && v > 0 && v < 65536) vr_reseau_port_local = v;
        else if (!strcmp(cle, "port_distant") && v > 0 && v < 65536) vr_reseau_port_distant = v;
    }
    fclose(f);
}
static void pc_sauver(void){
    char nom[PATH_MAX + 32]; snprintf(nom, sizeof nom, "%s/reglages_pc.txt", DOSSIER);
    FILE *f = fopen(nom, "w"); if (!f) return;
    fprintf(f, "# reglages du portage PC (menu Options, touche O)\n");
    fprintf(f, "rendu %d\nimages %d\nrayons %d\neclairage %d\naa %d\ntransparences %d\nformat %d\ndistance %d\nson %d\nvibrations %d\n",
            !MODE_GPU, IMAGES, RT_ON, LISSE, AA == 0 ? 0 : AA == 4 ? 1 : 2, TRAME, FORMAT, vr_distance == 0 ? 0 : vr_distance == 5 ? 1 : 2, SON_MUET, VIB);
    fprintf(f, "plein_ecran %d\nvolant_inverse %d\nsdl_volant_gaz %d\nsdl_volant_frein %d\nsdl_volant_passer %d\nsdl_volant_retro %d\n",
            PLEIN_ECRAN, VOLANT_INV, V_GAZ, V_FREIN, V_PASSER, V_RETRO);
    fprintf(f, "reseau_mode %d\nport_local %d\nhote %s\nport_distant %d\n", vr_reseau_mode, vr_reseau_port_local,
            vr_reseau_hote[0] ? vr_reseau_hote : "auto", vr_reseau_port_distant);
    for (int i = 0; i < NAUTRES; i++) fputs(AUTRES[i], f);
    if (ROMSET[0]) fprintf(f, "romset %s\n", ROMSET);
    fclose(f);
}

/* ------------------------------------------------------------------ folders and ROM set */
static int fichier_existe(const char *f){ struct stat s; return !stat(f, &s) && S_ISREG(s.st_mode); }
static int dossier_ecrivable(const char *d){ mkdir(d, 0755); return !access(d, W_OK); }
static void dossiers(void){
    ssize_t n = readlink("/proc/self/exe", EXE, sizeof EXE - 1);
    if (n <= 0) snprintf(EXE, sizeof EXE, "%s", ARGV[0]); else EXE[n] = 0;
    snprintf(EXE_DIR, sizeof EXE_DIR, "%s", EXE);
    char *b = strrchr(EXE_DIR, '/'); if (b) *b = 0; else snprintf(EXE_DIR, sizeof EXE_DIR, ".");
    snprintf(DOSSIER, sizeof DOSSIER, "%s/donnees", EXE_DIR);
    if (dossier_ecrivable(DOSSIER)) return;
    const char *x = getenv("XDG_DATA_HOME"), *h = getenv("HOME");
    if (x && *x) snprintf(DOSSIER, sizeof DOSSIER, "%s/virtuaracing", x);
    else snprintf(DOSSIER, sizeof DOSSIER, "%s/.local/share/virtuaracing", h ? h : ".");
    char p[PATH_MAX + 32]; snprintf(p, sizeof p, "%s", DOSSIER);      /* mkdir -p */
    for (char *q = p + 1; *q; q++) if (*q == '/'){ *q = 0; mkdir(p, 0755); *q = '/'; }
    mkdir(p, 0755);
}
static void romset_effectif(char *out, size_t n){
    out[0] = 0;
    if (ROMSET[0] && fichier_existe(ROMSET)){ snprintf(out, n, "%s", ROMSET); return; }
    char z[PATH_MAX + 16]; snprintf(z, sizeof z, "%s/vr.zip", EXE_DIR);
    if (fichier_existe(z)) snprintf(out, n, "%s", z);
}
static int MACHINE_OK;            /* data loaded: the NVRAM may be saved */
static void relancer(void){
    if (MACHINE_OK) vr_nvram_sauver();
    vr_reseau_fermer();
    SDL_Quit();
    execv(EXE, ARGV);
    exit(0);
}
/* file chooser: zenity or kdialog when installed (no toolkit linked in) */
static int choisir_fichier(char *out, size_t n){
    const char *cmds[] = { "zenity --file-selection --file-filter='vr.zip | *.zip' 2>/dev/null",
                           "kdialog --getopenfilename . '*.zip' 2>/dev/null", 0 };
    for (int i = 0; cmds[i]; i++){
        FILE *p = popen(cmds[i], "r"); if (!p) continue;
        char l[PATH_MAX] = ""; char *r = fgets(l, sizeof l, p); int st = pclose(p);
        if (r && st == 0){ char *e = l + strlen(l); while (e > l && (e[-1] == '\n' || e[-1] == '\r')) *--e = 0; if (l[0]){ snprintf(out, n, "%s", l); return 1; } }
        if (st != -1 && WEXITSTATUS(st) != 127) return 0;       /* the tool exists: cancelled */
    }
    return 0;
}

/* ------------------------------------------------------------------ text and panels (menu, messages) */
static GLuint P_PROG, P_VAO, P_VBO, P_TEX; static GLint P_U_TAILLE, P_U_TEX;
typedef struct { float x, y, u, v, r, g, b, a; } pv_t;
static pv_t *PV; static int PVN, PVCAP;
static int SW, SH;                 /* drawable size */
static float EM = 20;              /* text height in pixels */
static GLuint p_shader(GLenum t, const char *s){ GLuint h = glCreateShader(t); glShaderSource(h, 1, &s, 0); glCompileShader(h); return h; }
static void panneau_init(void){
    static const char *VS = "#version 300 es\nlayout(location=0) in vec2 p; layout(location=1) in vec2 t; layout(location=2) in vec4 c;\n"
        "uniform vec2 taille; out vec2 vt; out vec4 vc;\n"
        "void main(){ vt = t; vc = c; gl_Position = vec4(p.x / taille.x * 2.0 - 1.0, 1.0 - p.y / taille.y * 2.0, 0.0, 1.0); }\n";
    static const char *FS = "#version 300 es\nprecision mediump float; in vec2 vt; in vec4 vc; uniform sampler2D tex; out vec4 o;\n"
        "void main(){ float a = vt.x < 0.0 ? 1.0 : texture(tex, vt).r; o = vec4(vc.rgb, vc.a * a); }\n";
    P_PROG = glCreateProgram();
    glAttachShader(P_PROG, p_shader(GL_VERTEX_SHADER, VS)); glAttachShader(P_PROG, p_shader(GL_FRAGMENT_SHADER, FS));
    glLinkProgram(P_PROG);
    P_U_TAILLE = glGetUniformLocation(P_PROG, "taille"); P_U_TEX = glGetUniformLocation(P_PROG, "tex");
    glGenVertexArrays(1, &P_VAO); glBindVertexArray(P_VAO);
    glGenBuffers(1, &P_VBO); glBindBuffer(GL_ARRAY_BUFFER, P_VBO);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(pv_t), (void *)0); glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(pv_t), (void *)8); glEnableVertexAttribArray(1);
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(pv_t), (void *)16); glEnableVertexAttribArray(2);
    glBindVertexArray(0);
    unsigned char *a = malloc(VRP_W * VRP_H);
    for (int i = 0; i < VRP_W * VRP_H / 2; i++){ a[2*i] = (VRP_PIX[i] & 15) * 17; a[2*i+1] = (VRP_PIX[i] >> 4) * 17; }
    glGenTextures(1, &P_TEX); glBindTexture(GL_TEXTURE_2D, P_TEX);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, VRP_W, VRP_H, 0, GL_RED, GL_UNSIGNED_BYTE, a);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    free(a);
}
static void pv_quad(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, const float *c){
    if (PVN + 6 > PVCAP){ PVCAP = PVCAP ? PVCAP * 2 : 4096; PV = realloc(PV, (size_t)PVCAP * sizeof *PV); }
    pv_t q[4] = { { x0, y0, u0, v0, c[0], c[1], c[2], c[3] }, { x1, y0, u1, v0, c[0], c[1], c[2], c[3] },
                  { x0, y1, u0, v1, c[0], c[1], c[2], c[3] }, { x1, y1, u1, v1, c[0], c[1], c[2], c[3] } };
    PV[PVN++] = q[0]; PV[PVN++] = q[1]; PV[PVN++] = q[2]; PV[PVN++] = q[2]; PV[PVN++] = q[1]; PV[PVN++] = q[3];
}
static void rect(float x, float y, float w, float h, const float *c){ pv_quad(x, y, x + w, y + h, -1, 0, -1, 0, c); }
/* next code point of a UTF-8 string (Latin-1 drawn, U+2026 as "...", the rest as '?') */
static int u8_suivant(const char **s){
    const unsigned char *p = (const unsigned char *)*s; int c = *p++;
    if (c >= 0xC0){
        int n = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : 1; c &= 0x3F >> n;
        for (int i = 0; i < n && (*p & 0xC0) == 0x80; i++) c = (c << 6) | (*p++ & 0x3F);
    }
    *s = (const char *)p; return c;
}
static float glyphe(float x, float y, int c, float k, const float *col){
    if (c < 32 || c > 255 || (c >= 127 && c < 160)) c = '?';
    int i = c - 32; float u0 = (float)((i % 16) * VRP_CW) / VRP_W, v0 = (float)((i / 16) * VRP_CH) / VRP_H;
    float du = (float)VRP_CW / VRP_W, dv = (float)VRP_CH / VRP_H;
    float top = y - VRP_BASE * k;
    if (c != ' ') pv_quad(x - 2 * k, top, x + (VRP_CW - 2) * k, top + VRP_CH * k, u0, v0, u0 + du, v0 + dv, col);
    return VRP_ADV[i] * k;
}
static float texte_largeur(const char *s, float h){
    float k = h / 28.0f, w = 0;
    while (*s){ int c = u8_suivant(&s); if (c == '\n') break; if (c == 0x2026) w += 3 * VRP_ADV['.' - 32] * k; else w += VRP_ADV[(c < 32 || c > 255 || (c >= 127 && c < 160) ? '?' : c) - 32] * k; }
    return w;
}
/* text with its baseline at y; returns the x after it */
static float texte(float x, float y, const char *s, float h, const float *col){
    float k = h / 28.0f;
    while (*s){
        int c = u8_suivant(&s);
        if (c == '\n') break;
        if (c == 0x2026){ for (int i = 0; i < 3; i++) x += glyphe(x, y, '.', k, col); continue; }
        x += glyphe(x, y, c, k, col);
    }
    return x;
}
/* wrapped text: returns the height used */
static float texte_bloc(float x, float y, float w, const char *s, float h, const float *col){
    char ligne[512]; float y0 = y;
    while (*s){
        int n = 0, coupe = -1;
        while (s[n] && s[n] != '\n'){
            char t[512]; int m = n + 1; while (s[m] && (s[m] & 0xC0) == 0x80) m++;
            if (m >= (int)sizeof t) break;
            memcpy(t, s, (size_t)m); t[m] = 0;
            if (texte_largeur(t, h) > w && coupe > 0) break;
            if (s[n] == ' ') coupe = n;
            n = m;
        }
        int fin = (s[n] && s[n] != '\n' && coupe > 0) ? coupe : n;
        if (fin >= (int)sizeof ligne) fin = sizeof ligne - 1;
        memcpy(ligne, s, (size_t)fin); ligne[fin] = 0;
        texte(x, y + h, ligne, h, col); y += h * 1.35f;
        s += fin; if (*s == ' ' || *s == '\n') s++;
    }
    return y - y0;
}
static void panneau_dessiner(void){
    if (!PVN) return;
    glBindFramebuffer(GL_FRAMEBUFFER, 0); glViewport(0, 0, SW, SH);
    glDisable(GL_DEPTH_TEST); glDisable(GL_SCISSOR_TEST); glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glUseProgram(P_PROG); glUniform2f(P_U_TAILLE, (float)SW, (float)SH); glUniform1i(P_U_TEX, 0);
    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, P_TEX);
    glBindVertexArray(P_VAO); glBindBuffer(GL_ARRAY_BUFFER, P_VBO);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)PVN * (GLsizeiptr)sizeof *PV, PV, GL_STREAM_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, PVN);
    glBindVertexArray(0); glDisable(GL_BLEND);
    PVN = 0;
}
static const float C_FOND[4] = { 0.06f, 0.07f, 0.10f, 0.92f }, C_BARRE[4] = { 0.16f, 0.18f, 0.24f, 1 }, C_SEL[4] = { 0.20f, 0.36f, 0.70f, 1 },
                   C_TXT[4] = { 0.92f, 0.93f, 0.95f, 1 }, C_GRIS[4] = { 0.62f, 0.65f, 0.70f, 1 }, C_JAUNE[4] = { 1.0f, 0.82f, 0.25f, 1 },
                   C_NOIR[4] = { 0, 0, 0, 1 };

/* ------------------------------------------------------------------ sound (SDL queue; it paces the game, as waveOut on Windows) */
static SDL_AudioDeviceID SON; static int SON_OK;
#define SON_AVANCE 4                     /* frames queued ahead (~70 ms) */
static void son_init(void){
    if (vr_son_init(DOSSIER)) return;
    SDL_AudioSpec v, o; SDL_zero(v);
    v.freq = VR_SON_TAUX; v.format = AUDIO_S16SYS; v.channels = 2; v.samples = 512;
    SON = SDL_OpenAudioDevice(NULL, 0, &v, &o, 0);
    if (!SON){ fprintf(stderr, "sound: %s\n", SDL_GetError()); return; }
    extern void (*vr_rappel_son)(uint8_t);
    vr_rappel_son = vr_son_octet;
    SDL_PauseAudioDevice(SON, 0);
    SON_OK = 1;
}
static void son_trame(void){
    static int16_t b[2048];
    int n = vr_son_trame(b);
    if (!SON_OK) return;
    if (SON_MUET) memset(b, 0, (size_t)n * 4);
    if (SDL_GetQueuedAudioSize(SON) < 12u * 835 * 4) SDL_QueueAudio(SON, b, (Uint32)n * 4);
}
static int son_en_file(void){ return SON_OK ? (int)(SDL_GetQueuedAudioSize(SON) / (835 * 4)) : 0; }

/* ------------------------------------------------------------------ controls */
static SDL_GameController *PAD; static SDL_Joystick *VOL; static SDL_Haptic *HAP;
static int VOL_REPOS[16], VOL_REPOS_OK, HAP_RESSORT = -1, HAP_FORCE = -1, HAP_SINUS = -1;
static char VOL_NOM[128];
#define VOLANT_MAX 80
static int volant_clavier, volant_envoye;
static void manettes_ouvrir(void){
    for (int i = 0; i < SDL_NumJoysticks(); i++){
        if (SDL_IsGameController(i)){ if (!PAD) PAD = SDL_GameControllerOpen(i); }
        else if (!VOL){
            VOL = SDL_JoystickOpen(i);
            if (VOL){
                snprintf(VOL_NOM, sizeof VOL_NOM, "%s", SDL_JoystickName(VOL) ? SDL_JoystickName(VOL) : "?");
                HAP = SDL_HapticOpenFromJoystick(VOL);
                if (HAP && SDL_HapticSetAutocenter(HAP, 0) < 0) { /* not every wheel has it */ }
                VOL_REPOS_OK = 0;
            }
        }
    }
}
static void manettes_fermer(void){
    if (HAP){ SDL_HapticClose(HAP); HAP = 0; HAP_RESSORT = HAP_FORCE = HAP_SINUS = -1; }
    if (VOL){ SDL_JoystickClose(VOL); VOL = 0; }
    if (PAD){ SDL_GameControllerClose(PAD); PAD = 0; }
}
static int touche(SDL_Scancode s){ const Uint8 *k = SDL_GetKeyboardState(0); return k[s]; }
static int touche_k(SDL_Keycode c){ return touche(SDL_GetScancodeFromKey(c)); }
/* pedal: distance from its rest position (taken at start), 0..1 */
static float pedale(int axe){
    if (!VOL || axe < 0 || axe >= SDL_JoystickNumAxes(VOL) || axe >= 16) return 0;
    int v = SDL_JoystickGetAxis(VOL, axe), r = VOL_REPOS[axe];
    float d = v > r ? (float)(v - r) / (32767.0f - r + 1) : (float)(r - v) / (r + 32768.0f + 1);
    return d < 0.04f ? 0 : d > 1 ? 1 : d;
}
static void lire_commandes(void){
    float gaz = 0, frein = 0; uint8_t b0 = 0xFF, b1 = 0xFF;
    int g = touche(SDL_SCANCODE_LEFT), d = touche(SDL_SCANCODE_RIGHT);
    if (g && !d)      { volant_clavier -= 4; if (volant_clavier < -VOLANT_MAX) volant_clavier = -VOLANT_MAX; }
    else if (d && !g) { volant_clavier += 4; if (volant_clavier >  VOLANT_MAX) volant_clavier =  VOLANT_MAX; }
    else if (volant_clavier > 0){ volant_clavier -= 6; if (volant_clavier < 0) volant_clavier = 0; }
    else if (volant_clavier < 0){ volant_clavier += 6; if (volant_clavier > 0) volant_clavier = 0; }
    int volant = volant_clavier;
    if (touche(SDL_SCANCODE_UP)) gaz = 1;
    if (touche(SDL_SCANCODE_DOWN)) frein = 1;
    /* port bits: b0 = 01 coin, 04 test, 08 service, 10 start, 20/40/80 views 1-3; b1 = 01 view 4, 10 shift down, 20 shift up */
    if (touche_k(SDLK_5)) b0 &= ~0x01; if (touche(SDL_SCANCODE_F10)) b0 &= ~0x04; if (touche(SDL_SCANCODE_F9)) b0 &= ~0x08;
    if (touche_k(SDLK_1)) b0 &= ~0x10; if (touche(SDL_SCANCODE_F1)) b0 &= ~0x20; if (touche(SDL_SCANCODE_F2)) b0 &= ~0x40;
    if (touche(SDL_SCANCODE_F3)) b0 &= ~0x80; if (touche(SDL_SCANCODE_F4)) b1 &= ~0x01;
    if (touche_k(SDLK_z)) b1 &= ~0x10; if (touche_k(SDLK_a)) b1 &= ~0x20;
    if (PAD){
        float x = SDL_GameControllerGetAxis(PAD, SDL_CONTROLLER_AXIS_LEFTX) / 32767.0f, a = fabsf(x);
        if (a > 1) a = 1;
        if (a > 0.12f){ int v = (int)((a - 0.12f) / 0.88f * VOLANT_MAX + 0.5f); volant = x < 0 ? -v : v; }
        float rt = SDL_GameControllerGetAxis(PAD, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) / 32767.0f;
        float lt = SDL_GameControllerGetAxis(PAD, SDL_CONTROLLER_AXIS_TRIGGERLEFT) / 32767.0f;
        if (rt > gaz) gaz = rt; if (lt > frein) frein = lt;
        #define PB(btn) SDL_GameControllerGetButton(PAD, SDL_CONTROLLER_BUTTON_##btn)
        if (PB(BACK)) b0 &= ~0x01; if (PB(START)) b0 &= ~0x10;
        if (PB(X)) b0 &= ~0x20; if (PB(Y)) b0 &= ~0x40; if (PB(LEFTSHOULDER)) b0 &= ~0x80; if (PB(RIGHTSHOULDER)) b1 &= ~0x01;
        if (PB(B)) b1 &= ~0x10; if (PB(A)) b1 &= ~0x20;
        #undef PB
    }
    if (VOL){
        int na = SDL_JoystickNumAxes(VOL);
        if (!VOL_REPOS_OK){ for (int i = 0; i < na && i < 16; i++) VOL_REPOS[i] = SDL_JoystickGetAxis(VOL, i); VOL_REPOS_OK = 1; }
        if (!volant && na > 0){ float x = SDL_JoystickGetAxis(VOL, 0) / 32767.0f; volant = (int)(x * VOLANT_MAX + (x < 0 ? -0.5f : 0.5f)); }
        float vg = pedale(V_GAZ), vf = pedale(V_FREIN);
        if (vg > gaz) gaz = vg; if (vf > frein) frein = vf;
        if (V_PASSER >= 0 && SDL_JoystickGetButton(VOL, V_PASSER)) b1 &= ~0x20;
        if (V_RETRO >= 0 && SDL_JoystickGetButton(VOL, V_RETRO)) b1 &= ~0x10;
    }
    if (volant < -VOLANT_MAX) volant = -VOLANT_MAX; if (volant > VOLANT_MAX) volant = VOLANT_MAX;
    if (gaz > 1) gaz = 1; if (frein > 1) frein = 1;
    volant_envoye = volant;
    vr_entrees[0] = (uint8_t)(0x80 + volant);
    vr_entrees[1] = (uint8_t)(1 + (int)(gaz * 254.0f));
    vr_entrees[2] = (uint8_t)(1 + (int)(frein * 254.0f));
    vr_entrees[8] = b0; vr_entrees[9] = b1;
}
/* force feedback (wheel) and rumble (controller): the drive board orders (C00022), only in race, as on Windows */
static void haptique(int type, int *id, int niveau, int dir){
    if (!HAP) return;
    if (!(SDL_HapticQuery(HAP) & (unsigned)type)) return;
    SDL_HapticEffect e; SDL_zero(e);
    e.type = (Uint16)type;
    if (type == SDL_HAPTIC_SPRING){
        e.condition.length = SDL_HAPTIC_INFINITY;
        for (int a = 0; a < 3; a++){ e.condition.right_sat[a] = e.condition.left_sat[a] = 0xFFFF;
            e.condition.right_coeff[a] = e.condition.left_coeff[a] = (Sint16)niveau; }
    } else if (type == SDL_HAPTIC_CONSTANT){
        e.constant.length = SDL_HAPTIC_INFINITY; e.constant.direction.type = SDL_HAPTIC_CARTESIAN;
        e.constant.direction.dir[0] = dir; e.constant.level = (Sint16)niveau;
    } else {
        e.periodic.length = SDL_HAPTIC_INFINITY; e.periodic.period = 60; e.periodic.magnitude = (Sint16)niveau;
    }
    if (*id < 0){ *id = SDL_HapticNewEffect(HAP, &e); if (*id >= 0) SDL_HapticRunEffect(HAP, *id, SDL_HAPTIC_INFINITY); }
    else SDL_HapticUpdateEffect(HAP, *id, &e);
}
static void vibrations(void){
    uint8_t c = vr_volant_cmd; int f = c & 15, t = c >> 4;
    int course = vr_memoire()[0x501138] == 0x14;
    float gain = VIB == 0 ? 0.0f : VIB == 2 ? 1.0f : 0.7f;
    if (HAP){
        static int pr = -1, pf = 0x7FFFFFFF, ps = -1;
        int r = 1500, fc = 0, sn = 0;
        if (course){
            if (t == 1 || t == 3) r = 1000 + f * 600; else if (t == 2) r = 0;
            if (t == 4) sn = (int)(f * 10000 / 15 * 0.6f);
            if (t == 5) fc = f * 10000 / 15; if (t == 6) fc = -f * 10000 / 15;
        }
        r = (int)(r * gain); fc = (int)(fc * gain * (VOLANT_INV ? -1 : 1)); sn = (int)(sn * gain);
        if (r != pr){ haptique(SDL_HAPTIC_SPRING, &HAP_RESSORT, r * 32767 / 10000, 0); pr = r; }
        if (fc != pf){ haptique(SDL_HAPTIC_CONSTANT, &HAP_FORCE, abs(fc) * 32767 / 10000, fc < 0 ? 1 : -1); pf = fc; }
        if (sn != ps){ haptique(SDL_HAPTIC_SINE, &HAP_SINUS, sn * 32767 / 10000, 0); ps = sn; }
    }
    if (!PAD) return;
    static uint8_t prec; static int duree;
    if (c != prec){ prec = c; duree = 0; } else if (duree < 1000) duree++;
    float choc = 1.0f - duree / 25.0f; if (choc < 0.6f) choc = 0.6f;
    float gg = 0, dd = 0;
    if (VIB && course){
        switch (t){
        case 4: gg = f / 15.0f * 0.8f; dd = f / 15.0f * 0.5f; break;
        case 5: gg = f / 15.0f * choc; dd = f / 15.0f * 0.3f * choc; break;
        case 6: gg = f / 15.0f * 0.3f * choc; dd = f / 15.0f * choc; break;
        }
        float k = VIB == 2 ? 1.0f : 0.6f; gg *= k; dd *= k;
    }
    SDL_GameControllerRumble(PAD, (Uint16)(gg * 65535), (Uint16)(dd * 65535), 200);
}

/* ------------------------------------------------------------------ in-game settings menu (the launcher) */
typedef struct {
    const char *nom;            /* English label (translated by tr) */
    int type;                   /* 0 choice, 1 text field, 2 action, 3 caption */
    int n;                      /* number of choices */
    const char *const *opts;    /* choice labels (NULL: drawn by texte_choix) */
    int (*lire)(void); void (*ecrire)(int);
    char *txt; size_t ntxt;     /* text field */
    void (*agir)(void);         /* action */
    int k;                      /* cabinet setting byte, or -1 */
    int relance;                /* takes effect at the next start */
} ligne_t;
static const char *const O_CREDITS[] = { "1 credit", "2 credits", "3 credits", "4 credits", "5 credits" };
static const char *const O_COULEUR[] = { "Red", "Blue", "Yellow", "Green", "Black", "Pink", "Light blue", "Orange" };
static const char *const O_CIRCUIT[] = { "Players' choice", "Beginner (Big Forest)", "Medium (Bay Bridge)", "Expert (Acropolis)" };
static const char *const O_MODE[]    = { "Normal", "Grand Prix" };
static const char *const O_PAYS[]    = { "Japan", "USA", "Export" };
static const char *const O_ECRAN[]   = { "4:3 normal", "16:9 wide" };
static const char *const O_BORNE[]   = { "Special", "Standard", "Upright", "2 players linked" };
static const char *const O_DIFF[]    = { "Easy", "Normal", "Hard", "Hardest" };
static const char *const O_RENDU[]   = { "GPU (high resolution)", "Software (original picture)" };
static const char *const O_ECL[]     = { "Original (flat)", "Smooth" };
static const char *const O_AA[]      = { "None", "4x", "8x" };
static const char *const O_TRANSP[]  = { "Smooth", "Original dithering" };
static const char *const O_FORMAT[]  = { "Game's monitor setting", "4:3 forced", "16:9 forced" };
static const char *const O_DIST[]    = { "Original", "×2", "×3" };
static const char *const O_SON[]     = { "On", "Off" };
static const char *const O_TEMPS[]   = { "Normal", "Infinite time (cheat)" };
static const char *const O_VIB[]     = { "Off", "Normal", "Strong" };
static const char *const O_RT[]      = { "Off", "On (shadows, reflections)" };
static const char *const O_IMAGES[]  = { "Original (30 fps)", "Interpolated (60 fps)", "Interpolated (screen refresh rate)" };
static const char *const O_RESEAU[]  = { "Off (single cabinet)", "Cabinet 1 (master)", "Cabinet 2 (slave)" };
static const char *const O_OUINON[]  = { "Off", "On" };
static const char *const O_PLEIN[]   = { "Window", "Full screen" };
static const char *const O_SIMPLE[]  = { "Simple (port, automatic search)", "MAME-compatible ring" };

static void basculer_plein_ecran(void){
    PLEIN_ECRAN = !PLEIN_ECRAN;
    SDL_SetWindowFullscreen(FEN, PLEIN_ECRAN ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
}
#define GETSET(nom, expr_lire, stmt_ecrire) static int l_##nom(void){ return (expr_lire); } static void e_##nom(int v){ stmt_ecrire; }
GETSET(rendu, !MODE_GPU, MODE_GPU = v == 0)
GETSET(images, IMAGES, IMAGES = v)
GETSET(rt, RT_ON, RT_ON = v)
GETSET(ecl, LISSE, LISSE = v)
GETSET(aa, AA == 0 ? 0 : AA == 4 ? 1 : 2, AA = v == 0 ? 0 : v == 1 ? 4 : 8)
GETSET(transp, TRAME, TRAME = v)
GETSET(format, FORMAT, FORMAT = v)
GETSET(dist, vr_distance == 0 ? 0 : vr_distance == 5 ? 1 : 2, vr_distance = v == 0 ? 0 : v == 1 ? 5 : 8)
GETSET(plein, PLEIN_ECRAN, if (v != PLEIN_ECRAN) basculer_plein_ecran())
GETSET(son, SON_MUET, SON_MUET = v)
GETSET(vib, VIB, VIB = v)
GETSET(temps, vr_temps_infini, vr_temps_infini = v)
GETSET(inv, VOLANT_INV, VOLANT_INV = v)
GETSET(vgaz, V_GAZ + 1, V_GAZ = v - 1)
GETSET(vfrein, V_FREIN + 1, V_FREIN = v - 1)
GETSET(vpasser, V_PASSER + 1, V_PASSER = v - 1)
GETSET(vretro, V_RETRO + 1, V_RETRO = v - 1)
GETSET(rmode, vr_reseau_mode, vr_reseau_mode = v)
static int l_role(void){ int r = vr_reglage_lire(0x0C); return r > 2 ? 0 : r; }
static void e_role(int v){ vr_reglage_ecrire(0x0C, v); }
static char T_PORT[16], T_HOTE[128], T_PORT2[16];
static int MENU_FIN, MENU_RELANCE;
static void a_romset(void){
    char f[PATH_MAX];
    if (choisir_fichier(f, sizeof f)){ snprintf(ROMSET, sizeof ROMSET, "%s", f); pc_sauver(); relancer(); }
}
static void a_relancer(void){ MENU_FIN = 1; MENU_RELANCE = 1; }
static void a_quitter(void){ MENU_FIN = 1; QUITTER = 1; }

#define NONG 5
static const char *const ONG[NONG] = { "Game (cabinet)", "Graphics", "Sound and controls", "Network", "System" };
static ligne_t LIG[NONG][24]; static int NLIG[NONG];
static void l_ajout(int o, ligne_t l){ LIG[o][NLIG[o]++] = l; }
static void menu_construire(void){
    memset(NLIG, 0, sizeof NLIG);
    static const struct { const char *nom; int k, base, n; const char *const *opts; } B[] = {
        { "Credits to start", 0x15, 1, 5, O_CREDITS }, { "Coin chute", 0x10, 0, 27, 0 }, { "Car colour", 0x22, 0, 8, O_COULEUR },
        { "Course select", 0x21, 0, 4, O_CIRCUIT }, { "Race mode", 0x23, 0, 2, O_MODE }, { "Country", 0x1B, 0, 3, O_PAYS },
        { "Monitor", 0x0B, 0, 2, O_ECRAN }, { "Cabinet type", 0x1A, 0, 4, O_BORNE }, { "Difficulty", 0x20, 0, 4, O_DIFF } };
    for (unsigned i = 0; i < sizeof B / sizeof B[0]; i++)
        l_ajout(0, (ligne_t){ B[i].nom, 0, B[i].n, B[i].opts, 0, 0, 0, 0, 0, B[i].k | (B[i].base << 8), 0 });
    l_ajout(0, (ligne_t){ "Timer", 0, 2, O_TEMPS, l_temps, e_temps, .k = -1 });
    l_ajout(1, (ligne_t){ "3D renderer", 0, 2, O_RENDU, l_rendu, e_rendu, .k = -1 });
    l_ajout(1, (ligne_t){ "Smoothness", 0, 3, O_IMAGES, l_images, e_images, .k = -1 });
    l_ajout(1, (ligne_t){ "Ray tracing", 0, 2, O_RT, l_rt, e_rt, .k = -1 });
    l_ajout(1, (ligne_t){ "Lighting", 0, 2, O_ECL, l_ecl, e_ecl, .k = -1 });
    l_ajout(1, (ligne_t){ "Anti-aliasing", 0, 3, O_AA, l_aa, e_aa, .k = -1 });
    l_ajout(1, (ligne_t){ "Transparency", 0, 2, O_TRANSP, l_transp, e_transp, .k = -1 });
    l_ajout(1, (ligne_t){ "Picture format", 0, 3, O_FORMAT, l_format, e_format, .k = -1 });
    l_ajout(1, (ligne_t){ "Draw distance", 0, 3, O_DIST, l_dist, e_dist, .k = -1 });
    l_ajout(1, (ligne_t){ "Display", 0, 2, O_PLEIN, l_plein, e_plein, .k = -1 });
    l_ajout(2, (ligne_t){ "Sound", 0, 2, O_SON, l_son, e_son, .k = -1 });
    l_ajout(2, (ligne_t){ "Controller rumble", 0, 3, O_VIB, l_vib, e_vib, .k = -1 });
    l_ajout(2, (ligne_t){ "Wheel accelerator axis", 0, 9, 0, l_vgaz, e_vgaz, .k = -1 });
    l_ajout(2, (ligne_t){ "Wheel brake axis", 0, 9, 0, l_vfrein, e_vfrein, .k = -1 });
    l_ajout(2, (ligne_t){ "Wheel shift up button", 0, 17, 0, l_vpasser, e_vpasser, .k = -1 });
    l_ajout(2, (ligne_t){ "Wheel shift down button", 0, 17, 0, l_vretro, e_vretro, .k = -1 });
    l_ajout(2, (ligne_t){ "Reverse the force feedback direction", 0, 2, O_OUINON, l_inv, e_inv, .k = -1 });
    l_ajout(3, (ligne_t){ "Role of this cabinet", 0, 3, O_RESEAU, l_role, e_role, .k = -1, .relance = 1 });
    l_ajout(3, (ligne_t){ "Port", 1, .txt = T_PORT, .ntxt = sizeof T_PORT, .k = -1, .relance = 1 });
    l_ajout(3, (ligne_t){ "Master's address", 1, .txt = T_HOTE, .ntxt = sizeof T_HOTE, .k = -1, .relance = 1 });
    l_ajout(3, (ligne_t){ "Link mode", 0, 2, O_SIMPLE, l_rmode, e_rmode, .k = -1, .relance = 1 });
    l_ajout(3, (ligne_t){ "Other side's port (MAME)", 1, .txt = T_PORT2, .ntxt = sizeof T_PORT2, .k = -1, .relance = 1 });
    l_ajout(4, (ligne_t){ "Choose the ROM set (vr.zip)...", 2, .agir = a_romset, .k = -1 });
    l_ajout(4, (ligne_t){ "Restart the game", 2, .agir = a_relancer, .k = -1 });
    l_ajout(4, (ligne_t){ "Quit", 2, .agir = a_quitter, .k = -1 });
}
static int ligne_lire(const ligne_t *l){
    if (l->k >= 0) return vr_reglage_lire(l->k & 0xFF) - (l->k >> 8);
    return l->lire ? l->lire() : 0;
}
static void ligne_ecrire(const ligne_t *l, int v){
    if (l->k >= 0){ if (vr_reglage_lire(l->k & 0xFF) != v + (l->k >> 8)) vr_reglage_ecrire(l->k & 0xFF, v + (l->k >> 8)); return; }
    if (l->ecrire) l->ecrire(v);
}
/* coin chute n: "chute 1 / chute 2" read in the ROM tables (as vr_win32.c) */
static void texte_monnayeur(int n, char *t, size_t taille){
    const uint8_t *M = vr_memoire();
    #define LIT32(a) ((uint32_t)M[a] | ((uint32_t)M[(a)+1] << 8) | ((uint32_t)M[(a)+2] << 16) | ((uint32_t)M[(a)+3] << 24))
    uint32_t a1 = LIT32(0xFC81FAu + 4u*n), a2 = LIT32(0xFC8266u + 4u*n);
    #undef LIT32
    char s1[40] = "", s2[40] = "";
    for (int i = 0; i < 39 && a1 && M[a1 + i]; i++) s1[i] = (char)M[a1 + i];
    for (int i = 0; i < 39 && a2 && M[a2 + i]; i++) s2[i] = (char)M[a2 + i];
    if (strstr(s1, "FREE")) snprintf(t, taille, "%s", tr("Free play"));
    else snprintf(t, taille, "%s  /  %s", s1, s2);
}
static void texte_choix(const ligne_t *l, int v, char *t, size_t n){
    if (l->opts){ snprintf(t, n, "%s", (v >= 0 && v < l->n) ? tr(l->opts[v]) : "?"); return; }
    if (l->k == (0x10 | (0 << 8))){ texte_monnayeur(v, t, n); return; }
    if (v == 0) snprintf(t, n, "%s", tr("None"));
    else if (l->n == 9) snprintf(t, n, tr("Axis %d"), v - 1);
    else snprintf(t, n, tr("Button %d"), v - 1);
}
static void dessiner_jeu(void);
static void menu(void){
    static int ong, sel, edition;
    if (SON_OK) SDL_PauseAudioDevice(SON, 1);
    SDL_GameControllerRumble(PAD, 0, 0, 0);
    snprintf(T_PORT, sizeof T_PORT, "%d", vr_reseau_port_local);
    snprintf(T_HOTE, sizeof T_HOTE, "%s", vr_reseau_hote);
    snprintf(T_PORT2, sizeof T_PORT2, "%d", vr_reseau_port_distant);
    menu_construire();
    MENU_FIN = 0; MENU_RELANCE = 0; edition = 0;
    int relance_demandee = 0;
    char note[256] = "";
    while (!MENU_FIN){
        SDL_Event e;
        while (SDL_PollEvent(&e)){
            ligne_t *l = sel < NLIG[ong] ? &LIG[ong][sel] : 0;
            int haut = 0, bas = 0, gauche = 0, droite = 0, valider = 0, fermer = 0, ong_moins = 0, ong_plus = 0;
            if (e.type == SDL_QUIT){ QUITTER = 1; MENU_FIN = 1; }
            else if (e.type == SDL_TEXTINPUT && edition && l && l->type == 1){
                size_t n = strlen(l->txt); if (n + strlen(e.text.text) < l->ntxt) strcat(l->txt, e.text.text);
            } else if (e.type == SDL_KEYDOWN){
                SDL_Keycode k = e.key.keysym.sym;
                if (edition){
                    if (k == SDLK_BACKSPACE && l){ size_t n = strlen(l->txt); while (n && (l->txt[n-1] & 0xC0) == 0x80) n--; if (n) l->txt[n-1] = 0; }
                    else if (k == SDLK_RETURN || k == SDLK_KP_ENTER || k == SDLK_ESCAPE){ edition = 0; SDL_StopTextInput(); if (l && l->relance) relance_demandee = 1; }
                    continue;
                }
                if (k == SDLK_UP) haut = 1; else if (k == SDLK_DOWN) bas = 1;
                else if (k == SDLK_LEFT) gauche = 1; else if (k == SDLK_RIGHT) droite = 1;
                else if (k == SDLK_RETURN || k == SDLK_KP_ENTER || k == SDLK_SPACE) valider = 1;
                else if (k == SDLK_ESCAPE || k == SDLK_o) fermer = 1;
                else if (k == SDLK_TAB){ if (e.key.keysym.mod & KMOD_SHIFT) ong_moins = 1; else ong_plus = 1; }
                else if (k == SDLK_PAGEUP) ong_moins = 1; else if (k == SDLK_PAGEDOWN) ong_plus = 1;
            } else if (e.type == SDL_CONTROLLERBUTTONDOWN){
                switch (e.cbutton.button){
                case SDL_CONTROLLER_BUTTON_DPAD_UP: haut = 1; break;
                case SDL_CONTROLLER_BUTTON_DPAD_DOWN: bas = 1; break;
                case SDL_CONTROLLER_BUTTON_DPAD_LEFT: gauche = 1; break;
                case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: droite = 1; break;
                case SDL_CONTROLLER_BUTTON_A: valider = 1; break;
                case SDL_CONTROLLER_BUTTON_B: case SDL_CONTROLLER_BUTTON_GUIDE: case SDL_CONTROLLER_BUTTON_START: fermer = 1; break;
                case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: ong_moins = 1; break;
                case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: ong_plus = 1; break;
                }
            } else if (e.type == SDL_DROPFILE){
                snprintf(ROMSET, sizeof ROMSET, "%s", e.drop.file); SDL_free(e.drop.file); pc_sauver(); relancer();
            } else if (e.type == SDL_CONTROLLERDEVICEADDED || e.type == SDL_JOYDEVICEADDED || e.type == SDL_JOYDEVICEREMOVED){
                manettes_fermer(); manettes_ouvrir();
            }
            if (ong_moins || ong_plus){ ong = (ong + (ong_plus ? 1 : NONG - 1)) % NONG; sel = 0; note[0] = 0; }
            if (haut && NLIG[ong]) sel = (sel + NLIG[ong] - 1) % NLIG[ong];
            if (bas && NLIG[ong]) sel = (sel + 1) % NLIG[ong];
            l = sel < NLIG[ong] ? &LIG[ong][sel] : 0;
            if (l && l->type == 0 && (gauche || droite || valider)){
                int v = ligne_lire(l), n = l->n;
                v = (v + (gauche ? n - 1 : 1)) % n; if (v < 0) v = 0;
                ligne_ecrire(l, v); pc_appliquer();
                if (l->relance) relance_demandee = 1;
            } else if (l && l->type == 1 && valider){ edition = 1; SDL_StartTextInput(); }
            else if (l && l->type == 2 && valider) l->agir();
            if (fermer) MENU_FIN = 1;
            if (relance_demandee) snprintf(note, sizeof note, "%s", tr("Network settings take effect at the next start (System page: Restart the game)."));
        }
        /* drawing: the paused game, then the panel */
        dessiner_jeu();
        float em = EM, pw = SW * 0.94f; if (pw > em * 40) pw = em * 40;
        float lh = em * 1.6f, ph = em * 4.2f + 14 * lh; if (ph > SH * 0.95f) ph = SH * 0.95f;
        float px = (SW - pw) / 2, py = (SH - ph) / 2;
        rect(0, 0, (float)SW, (float)SH, (const float[4]){ 0, 0, 0, 0.45f });
        rect(px, py, pw, ph, C_FOND);
        char t[256]; snprintf(t, sizeof t, tr("Virtua Racing - Launcher - version %s"), VR_VERSION_FULL);
        texte(px + em, py + em * 1.4f, t, em * 0.95f, C_JAUNE);
        float tx = px + em * 0.5f, ty = py + em * 2.0f;
        for (int o = 0; o < NONG; o++){
            float w = texte_largeur(tr(ONG[o]), em * 0.85f) + em;
            rect(tx, ty, w, em * 1.5f, o == ong ? C_SEL : C_BARRE);
            texte(tx + em * 0.5f, ty + em * 1.1f, tr(ONG[o]), em * 0.85f, C_TXT);
            tx += w + em * 0.25f;
        }
        /* value column after the page's longest label (at most 60 % of the panel; longer labels get smaller) */
        float lmax = 0;
        for (int i = 0; i < NLIG[ong]; i++) if (LIG[ong][i].type != 2){ float w = texte_largeur(tr(LIG[ong][i].nom), em * 0.85f); if (w > lmax) lmax = w; }
        float xv = px + em * 2 + lmax; if (xv < px + pw * 0.40f) xv = px + pw * 0.40f; if (xv > px + pw * 0.60f) xv = px + pw * 0.60f;
        float y = ty + em * 2.0f;
        for (int i = 0; i < NLIG[ong]; i++){
            ligne_t *l = &LIG[ong][i];
            if (i == sel) rect(px + em * 0.4f, y, pw - em * 0.8f, lh, C_BARRE);
            const float *c = i == sel ? C_TXT : C_GRIS;
            float hl = em * 0.85f, wl = texte_largeur(tr(l->nom), hl);
            if (l->type != 2 && wl > xv - px - em * 2) hl *= (xv - px - em * 2) / wl;
            texte(px + em, y + lh * 0.72f, tr(l->nom), hl, c);
            if (l->type == 0){
                char v[160]; texte_choix(l, ligne_lire(l), v, sizeof v);
                char w[200]; snprintf(w, sizeof w, i == sel ? "<  %s  >" : "%s", v);
                texte(xv, y + lh * 0.72f, w, em * 0.85f, i == sel ? C_JAUNE : C_TXT);
            } else if (l->type == 1){
                char w[200]; snprintf(w, sizeof w, "%s%s", l->txt[0] ? l->txt : (l->txt == T_HOTE ? tr("(automatic)") : ""), edition && i == sel ? "_" : "");
                rect(xv - em * 0.3f, y + lh * 0.12f, px + pw - xv - em * 0.7f, lh * 0.76f, edition && i == sel ? C_SEL : C_NOIR);
                texte(xv, y + lh * 0.72f, w, em * 0.85f, C_TXT);
            }
            y += lh;
        }
        if (ong == 4){
            char z[PATH_MAX], w[PATH_MAX + 64]; romset_effectif(z, sizeof z);
            snprintf(w, sizeof w, "%s: %s", tr("ROM set (vr.zip)"), z[0] ? z : tr("(files in donnees)"));
            y += em * 0.5f; y += texte_bloc(px + em, y, pw - em * 2, w, em * 0.7f, C_GRIS);
            snprintf(w, sizeof w, "%s %s", tr("Settings are saved in:"), DOSSIER);
            y += texte_bloc(px + em, y, pw - em * 2, w, em * 0.7f, C_GRIS);
            y += texte_bloc(px + em, y, pw - em * 2, tr("You can also drop vr.zip on the window."), em * 0.7f, C_GRIS);
        }
        if (ong == 3){
            char ip[64], w[160]; vr_reseau_adresse_locale(ip, sizeof ip);
            snprintf(w, sizeof w, tr("This PC's address: %s"), ip);
            y += em * 0.5f; y += texte_bloc(px + em, y, pw - em * 2, w, em * 0.7f, C_GRIS);
            if (vr_reseau_actif) y += texte_bloc(px + em, y, pw - em * 2, vr_reseau_etat, em * 0.7f, C_GRIS);
        }
        if (note[0]) texte_bloc(px + em, py + ph - em * 2.9f, pw - em * 2, note, em * 0.7f, C_JAUNE);
        texte_bloc(px + em, py + ph - em * 1.6f, pw - em * 2,
                   tr("Up/Down: choose  Left/Right: change  Tab: next page  Esc: close (controller: D-pad, A, LB/RB, B)"), em * 0.65f, C_GRIS);
        panneau_dessiner();
        SDL_GL_SwapWindow(FEN);
        SDL_Delay(15);
    }
    if (edition) SDL_StopTextInput();
    { int v = atoi(T_PORT); if (v > 0 && v < 65536) vr_reseau_port_local = v;
      v = atoi(T_PORT2); if (v > 0 && v < 65536) vr_reseau_port_distant = v;
      char *q = T_HOTE; while (*q == ' ') q++; snprintf(vr_reseau_hote, sizeof vr_reseau_hote, "%s", strcmp(q, "auto") ? q : ""); }
    pc_appliquer(); pc_sauver();
    if (SON_OK){ SDL_ClearQueuedAudio(SON); SDL_PauseAudioDevice(SON, 0); }
    if (MENU_RELANCE) relancer();
}

/* ------------------------------------------------------------------ drawing and pacing */
static int RENDU_INTERP; static double RENDU_T; static Uint64 T_TICK;
static int INTERVALLE = -1;
static unsigned n_images, n_rendus; static Uint64 t_fps;
static int interp_actif(void){ return MODE_GPU && IMAGES > 0; }
static void dessiner_jeu(void){
    SDL_GL_GetDrawableSize(FEN, &SW, &SH);
    EM = SH / 26.0f; if (EM < 14) EM = 14; if (EM > 40) EM = 40;
    vrg_sortie = 0; vrg_interp = RENDU_INTERP; vrg_T = RENDU_T;
    vrg_dessiner(SW, SH);
}
static void rendu_gl(void){
    int iv = IMAGES == 2;
    if (iv != INTERVALLE){ SDL_GL_SetSwapInterval(iv); INTERVALLE = iv; }
    dessiner_jeu();
    SDL_GL_SwapWindow(FEN);
    n_rendus++;
}
static void rendu_trame(void){
    RENDU_INTERP = interp_actif();
    if (RENDU_INTERP){
        vr_interp_noter(vr_memoire(), vr_liste_affichee(), vr_rendu3d_actif(), vr_trame());
        T_TICK = SDL_GetPerformanceCounter();
        RENDU_T = (double)vr_trame() - (IMAGES == 2 ? 2 : 1);
    }
    rendu_gl();
}
static int rendu_entre_deux(void){
    if (!RENDU_INTERP || IMAGES != 2) return 0;
    double f = (double)(SDL_GetPerformanceCounter() - T_TICK) * VR_TRAME_HZ / (double)SDL_GetPerformanceFrequency();
    if (f > 0.999) f = 0.999; if (f < 0) f = 0;
    RENDU_T = (double)vr_trame() - 2 + f;
    rendu_gl();
    return 1;
}
static void titre(void){
    if (++n_images < 60) return;
    static Uint64 prec;
    Uint64 t = SDL_GetPerformanceCounter();
    double s = prec ? (double)(t - prec) / SDL_GetPerformanceFrequency() : 1;
    prec = t;
    char w[400];
    int l = snprintf(w, sizeof w, "Virtua Racing %s - %.1f %s", VR_VERSION, (interp_actif() ? n_rendus : n_images / 2.0) / s, tr("fps"));
    if (interp_actif()) l += snprintf(w + l, sizeof w - l, " (%s)", tr("interpolated"));
    if (!MODE_GPU) l += snprintf(w + l, sizeof w - l, " - %s", tr("software"));
    else {
        l += snprintf(w + l, sizeof w - l, " - GPU, %s, ", tr(LISSE ? "smooth lighting" : "original lighting"));
        if (AA) l += snprintf(w + l, sizeof w - l, "AA x%d", AA); else l += snprintf(w + l, sizeof w - l, "%s", tr("no AA"));
        if (RT_ON) l += snprintf(w + l, sizeof w - l, " - %s", vrg_rt_ok ? tr("ray tracing") : tr("ray tracing unavailable"));
    }
    if (!SON_OK) l += snprintf(w + l, sizeof w - l, " - %s", tr("no sound")); else if (SON_MUET) l += snprintf(w + l, sizeof w - l, " - %s", tr("sound muted"));
    if (vr_temps_infini) l += snprintf(w + l, sizeof w - l, " - %s", tr("INFINITE TIME"));
    if (VOL) l += snprintf(w + l, sizeof w - l, " - %s %+d", tr("wheel"), volant_envoye);
    if (vr_reseau_actif) l += snprintf(w + l, sizeof w - l, " - %s: %s", tr("link"), vr_reseau_etat);
    SDL_SetWindowTitle(FEN, w);
    n_images = 0; n_rendus = 0; (void)t_fps;
}
static void quitter(void){
    pc_sauver();
    vr_volant_cmd = 0; VIB = 0; vibrations();          /* no rumble left running (after saving: VIB is a setting) */
    manettes_fermer();
    vr_nvram_sauver(); vr_reseau_fermer();
    SDL_Quit();
    exit(0);
}
static int OUVRIR_MENU;
static void evenements(void){
    SDL_Event e;
    while (SDL_PollEvent(&e)){
        switch (e.type){
        case SDL_QUIT: QUITTER = 1; break;
        case SDL_KEYDOWN: {
            SDL_Keycode k = e.key.keysym.sym;
            if (k == SDLK_ESCAPE) QUITTER = 1;
            else if (k == SDLK_F11 || (k == SDLK_RETURN && (e.key.keysym.mod & KMOD_ALT))) basculer_plein_ecran();
            else if (k == SDLK_o) OUVRIR_MENU = 1;
            else if (k == SDLK_F5) { MODE_GPU = !MODE_GPU; pc_appliquer(); }
            else if (k == SDLK_F6) { LISSE = !LISSE; pc_appliquer(); }
            else if (k == SDLK_F7) { AA = AA == 0 ? 4 : AA == 4 ? 8 : 0; pc_appliquer(); }
            else if (k == SDLK_F8) { TRAME = !TRAME; pc_appliquer(); }
            else if (k == SDLK_m) SON_MUET = !SON_MUET;
            else if (k == SDLK_w) { FORMAT = (FORMAT + 1) % 3; pc_appliquer(); }
            else if (k == SDLK_d) vr_distance = vr_distance == 0 ? 5 : vr_distance == 5 ? 8 : 0;
            else if (k == SDLK_t) vr_temps_infini = !vr_temps_infini;
            else if (k == SDLK_r) { RT_ON = !RT_ON; pc_appliquer(); }
            break; }
        case SDL_CONTROLLERBUTTONDOWN:
            if (e.cbutton.button == SDL_CONTROLLER_BUTTON_GUIDE) OUVRIR_MENU = 1;
            else if (PAD && ((e.cbutton.button == SDL_CONTROLLER_BUTTON_START && SDL_GameControllerGetButton(PAD, SDL_CONTROLLER_BUTTON_BACK)) ||
                             (e.cbutton.button == SDL_CONTROLLER_BUTTON_BACK && SDL_GameControllerGetButton(PAD, SDL_CONTROLLER_BUTTON_START))))
                OUVRIR_MENU = 1;
            break;
        case SDL_CONTROLLERDEVICEADDED: case SDL_JOYDEVICEADDED: case SDL_JOYDEVICEREMOVED: case SDL_CONTROLLERDEVICEREMOVED:
            manettes_fermer(); manettes_ouvrir(); break;
        case SDL_DROPFILE:
            snprintf(ROMSET, sizeof ROMSET, "%s", e.drop.file); SDL_free(e.drop.file); pc_sauver(); relancer(); break;
        }
    }
}
static Uint64 PROCHAINE;
void vr_frontal_trame(void){
    evenements();
    if (QUITTER) quitter();
    if (OUVRIR_MENU){ OUVRIR_MENU = 0; menu(); PROCHAINE = 0; if (QUITTER) quitter(); }
    lire_commandes();
    vibrations();
    rendu_trame();
    titre();
    if (vr_trame() % 600 == 0) vr_nvram_sauver();
    /* original pace: 16 MHz / (656 x 424) = 57.52 Hz; the sound queue leads when there is sound */
    son_trame();
    if (SON_OK){
        for (int garde = 0; son_en_file() > SON_AVANCE && garde < 200; garde++) if (!rendu_entre_deux()) SDL_Delay(1);
    } else {
        Uint64 f = SDL_GetPerformanceFrequency(), pas = (Uint64)(f / VR_TRAME_HZ), t = SDL_GetPerformanceCounter();
        if (!PROCHAINE || t > PROCHAINE + f / 4) PROCHAINE = t;
        PROCHAINE += pas;
        for (;;){
            t = SDL_GetPerformanceCounter();
            if (t >= PROCHAINE) break;
            Uint64 reste = PROCHAINE - t;
            if (reste > f / 250 && rendu_entre_deux()) continue;
            if (reste > f / 500) SDL_Delay(1);
        }
    }
}
static void erreur_machine(const char *m){ SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Virtua Racing", m, FEN); }

/* ------------------------------------------------------------------ no ROM set: say so and wait for one */
static void ecran_sans_romset(void){
    for (;;){
        SDL_Event e;
        while (SDL_PollEvent(&e)){
            if (e.type == SDL_QUIT || (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_ESCAPE)) exit(1);
            if (e.type == SDL_DROPFILE){ snprintf(ROMSET, sizeof ROMSET, "%s", e.drop.file); SDL_free(e.drop.file); pc_sauver(); relancer(); }
            if ((e.type == SDL_KEYDOWN && (e.key.keysym.sym == SDLK_RETURN || e.key.keysym.sym == SDLK_SPACE)) ||
                (e.type == SDL_CONTROLLERBUTTONDOWN && e.cbutton.button == SDL_CONTROLLER_BUTTON_A)) a_romset();
            if (e.type == SDL_CONTROLLERDEVICEADDED){ manettes_fermer(); manettes_ouvrir(); }
        }
        SDL_GL_GetDrawableSize(FEN, &SW, &SH);
        EM = SH / 26.0f; if (EM < 14) EM = 14; if (EM > 40) EM = 40;
        glBindFramebuffer(GL_FRAMEBUFFER, 0); glViewport(0, 0, SW, SH);
        glClearColor(0.06f, 0.07f, 0.10f, 1); glClear(GL_COLOR_BUFFER_BIT);
        float x = EM * 1.5f, w = SW - EM * 3, y = EM * 1.5f;
        char t[256]; snprintf(t, sizeof t, tr("Virtua Racing - Launcher - version %s"), VR_VERSION_FULL);
        texte(x, y + EM, t, EM, C_JAUNE); y += EM * 2.5f;
        y += texte_bloc(x, y, w, tr("Virtua Racing's ROM set (MAME's vr.zip) was not found."), EM * 0.85f, C_TXT);
        y += EM * 0.5f;
        y += texte_bloc(x, y, w, tr("Put vr.zip next to the vr program, give it on the command line, or choose it here."), EM * 0.85f, C_TXT);
        y += EM;
        texte_bloc(x, y, w, tr("Drop vr.zip on this window, or press Enter to choose it (Esc: quit)."), EM * 0.85f, C_JAUNE);
        panneau_dessiner();
        SDL_GL_SwapWindow(FEN);
        SDL_Delay(30);
    }
}

#ifdef VR_JEU_EXTERNE
/* ------------------------------------------------------------------ the game's program (first start)
   This program holds no code of the game (vr_jeu.c): at first start and after an update the generator in
   gen/ next to it translates the player's ROM set (vr_gen.c). Needs python3 (or gen/python/bin/python3). */
int vr_gen_a_jour(const char *donnees, const char *version);
int vr_gen_lancer(const char *exe_dossier, const char *zip, const char *donnees, const char *version,
                  void (*cb)(void *, int, const char *), void *u, char *err, size_t nerr);
static int GEN_PCT; static char GEN_MSG[160];
static void gen_ecran(void *u, int pct, const char *msg){
    (void)u;
    if (pct >= 0){ GEN_PCT = pct; snprintf(GEN_MSG, sizeof GEN_MSG, "%s", tr(msg)); }
    SDL_Event e;
    while (SDL_PollEvent(&e)) if (e.type == SDL_QUIT) exit(1);
    SDL_GL_GetDrawableSize(FEN, &SW, &SH);
    EM = SH / 26.0f; if (EM < 14) EM = 14; if (EM > 40) EM = 40;
    glBindFramebuffer(GL_FRAMEBUFFER, 0); glViewport(0, 0, SW, SH);
    glClearColor(0.06f, 0.07f, 0.10f, 1); glClear(GL_COLOR_BUFFER_BIT);
    float x = EM * 1.5f, w = SW - EM * 3, y = EM * 1.5f;
    texte(x, y + EM, tr("Virtua Racing - first start"), EM, C_JAUNE); y += EM * 2.5f;
    y += texte_bloc(x, y, w, tr("Translating your ROM set into native code (once, after each update)."), EM * 0.85f, C_TXT);
    y += EM * 0.5f;
    y += texte_bloc(x, y, w, GEN_MSG, EM * 0.85f, C_GRIS);
    y += EM * 0.5f;
    rect(x, y, w, EM, C_NOIR); rect(x, y, w * GEN_PCT / 100.0f, EM, C_JAUNE);
    panneau_dessiner();
    SDL_GL_SwapWindow(FEN);
}
static void jeu_genere(void){
    if (vr_gen_a_jour(DOSSIER, VR_VERSION_FULL)) return;
    char z[PATH_MAX]; romset_effectif(z, sizeof z);
    if (!z[0]) return;                         /* no ROM set: ecran_sans_romset asks for one */
    char err[1600];
    gen_ecran(0, 0, "Starting");
    if (vr_gen_lancer(EXE_DIR, z, DOSSIER, VR_VERSION_FULL, gen_ecran, 0, err, sizeof err)){
        char m[2200]; snprintf(m, sizeof m, "%s\n\n%s", tr("Virtua Racing could not translate the ROM set:"), err);
        fprintf(stderr, "%s\n", m);
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Virtua Racing", m, FEN);
        exit(1);
    }
}
#endif

/* ------------------------------------------------------------------ start */
static int creer_fenetre(void){
    static const int VERS[][2] = { { 3, 2 }, { 3, 1 }, { 3, 0 } };
    for (unsigned i = 0; i < 3; i++){
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, VERS[i][0]);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, VERS[i][1]);
        SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
        if (!FEN){
            FEN = SDL_CreateWindow("Virtua Racing " VR_VERSION, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, VR_LARG * 2, VR_HAUT * 2,
                                   SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI | (PLEIN_ECRAN ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0));
            if (!FEN) return 0;
        }
        CTX = SDL_GL_CreateContext(FEN);
        if (CTX) return 1;
    }
    return 0;
}
int main(int argc, char **argv){
    ARGV = argv;
    dossiers();
    langue_charger();
    SDL_SetHint(SDL_HINT_VIDEO_X11_NET_WM_BYPASS_COMPOSITOR, "0");
    SDL_SetHint(SDL_HINT_OPENGL_ES_DRIVER, "1");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER | SDL_INIT_JOYSTICK | SDL_INIT_HAPTIC) < 0 &&
        SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER | SDL_INIT_JOYSTICK) < 0){
        fprintf(stderr, "SDL: %s\n", SDL_GetError()); return 1;
    }
    vr_distance = 5;
    pc_charger();
    /* a .zip given on the command line becomes the ROM set */
    for (int i = 1; i < argc; i++){
        const char *x = strrchr(argv[i], '.');
        if (x && !strcasecmp(x, ".zip") && fichier_existe(argv[i])){ char *r = realpath(argv[i], 0); snprintf(ROMSET, sizeof ROMSET, "%s", r ? r : argv[i]); free(r); pc_sauver(); }
    }
    if (!creer_fenetre()){
        char m[512]; snprintf(m, sizeof m, "OpenGL ES 3 : %s", SDL_GetError());
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Virtua Racing", m, 0); return 1;
    }
    SDL_GL_MakeCurrent(FEN, CTX);
    panneau_init();
    manettes_ouvrir();
    { char z[PATH_MAX]; romset_effectif(z, sizeof z); if (z[0] && vr_romset_ouvrir(z)) vr_fichier_memoire = vr_romset_fichier; }
#ifdef VR_JEU_EXTERNE
    jeu_genere();
#endif
    if (vr_machine_init(DOSSIER) || vr_rendu_init(DOSSIER)) ecran_sans_romset();
    MACHINE_OK = 1;
    if (!vrg_init()){
        char m[1200]; snprintf(m, sizeof m, "%s\n\n%s", tr("GPU rendering unavailable, using the software renderer.\n\n%s"), vrg_erreur);
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, "Virtua Racing", m, FEN);
        MODE_GPU = 0;
    }
    pc_appliquer();
    extern void (*vr_rappel_erreur)(const char *);
    vr_rappel_erreur = erreur_machine;
    son_init();
    { int role = vr_reglage_eeprom(0x0C); vr_reseau_actif = role == 1 || role == 2; }
    t_fps = SDL_GetPerformanceCounter();
    vr_machine_lancer();          /* does not return while the game runs */
    quitter();
    return 0;
}
