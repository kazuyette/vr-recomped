/* Virtua Racing, recompile : rendu OpenGL ES 3 (voir vr_gles.h).
 * Transcription de rendu_gl() (vr_win32.c) : memes nuanceurs, ecrits en
 * GLSL ES 3.00, et memes etapes. Differences imposees par OpenGL ES :
 *  - le tampon multi-echantillons a la taille de TOUTE la surface (une copie
 *    depuis un tampon multi-echantillons exige des rectangles identiques) ;
 *  - le tampon G du lancer de rayons (plan en RGBA32F) demande
 *    EXT_color_buffer_float ; le traceur lui-meme demande ES 3.1. */
#include <GLES3/gl3.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "vr.h"
#include "vr_rt.h"
#include "vr_gles.h"

int  vrg_gpu = 1, vrg_aa = 4, vrg_aa_max = 4, vrg_trame = 0, vrg_format = 0, vrg_rt = 0, vrg_rt_ok = 0;
char vrg_erreur[1024], vrg_rt_erreur[1024];
double vrg_rt_ms;
unsigned vrg_sortie;                        /* framebuffer drawn into (0 = default) */

static uint8_t RGB[VR_LARG * VR_HAUT * 3];
static uint32_t FOND[VR_LARG * VR_HAUT], TETE[VR_LARG * VR_HAUT], RAMPE[64 * 32];

#define TETE_ES "#version 300 es\nprecision highp float;\nprecision highp int;\nprecision highp sampler2D;\n"
static const char *VS_TRI = TETE_ES
    "layout(location=0) in vec2 aPos; layout(location=1) in float aLum; layout(location=2) in vec4 aTeint;\n"
    "flat out vec4 vTeint; out float vLum;\n"
    "void main(){ vTeint = aTeint; vLum = aLum;\n"
    "  gl_Position = vec4(aPos.x / 248.0 - 1.0, 1.0 - aPos.y / 192.0, 0.0, 1.0); }\n";
static const char *FS_TRI = TETE_ES
    "flat in vec4 vTeint; in float vLum; out vec4 o;\n"
    "uniform sampler2D uRampe; uniform int uTrame; uniform float uEch; uniform int uRT; uniform vec2 uOrig;\n"
    "void main(){\n"
    "  int drap = int(vTeint.w + 0.5); bool moire = (drap & 1) != 0; bool plein = (drap & 2) != 0;\n"
    "  if (uRT == 1 && (drap & 4) != 0) discard;\n"
    "  if (uRT == 2 && ((drap & 4) == 0 || moire)) discard;\n"
    "  float a = 1.0;\n"
    "  if (moire){\n"
    "    if (uTrame == 1){ ivec2 p = ivec2(floor((gl_FragCoord.xy - uOrig) / uEch)); if (((p.x + p.y) & 1) == 0) discard; }\n"
    "    else a = 0.5;\n"
    "  }\n"
    "  float li = plein ? 63.0 : floor(clamp(vLum, 0.0, 255.0) * 0.25);\n"
    "  float u = (clamp(li, 0.0, 63.0) + 0.5) / 64.0;\n"
    "  o = vec4(texture(uRampe, vec2(u, (vTeint.x + 0.5) / 32.0)).r,\n"
    "           texture(uRampe, vec2(u, (vTeint.y + 0.5) / 32.0)).g,\n"
    "           texture(uRampe, vec2(u, (vTeint.z + 0.5) / 32.0)).b, a);\n"
    "}\n";
static const char *VS_G = TETE_ES
    "layout(location=0) in vec2 aPos; layout(location=1) in float aLum; layout(location=2) in vec4 aTeint;\n"
    "layout(location=3) in vec4 aPl; layout(location=4) in float aAmb;\n"
    "flat out vec4 vTeint; flat out vec4 vPl; flat out float vAmb; out float vLum;\n"
    "void main(){ vTeint = aTeint; vLum = aLum; vPl = aPl; vAmb = aAmb;\n"
    "  gl_Position = vec4(aPos.x / 248.0 - 1.0, 1.0 - aPos.y / 192.0, 0.0, 1.0); }\n";
static const char *FS_G = TETE_ES
    "flat in vec4 vTeint; flat in vec4 vPl; flat in float vAmb; in float vLum;\n"
    "layout(location=0) out vec4 o0; layout(location=1) out vec4 o1; layout(location=2) out vec4 o2;\n"
    "uniform sampler2D uRampe;\n"
    "vec3 rampe(float li){ float u = (clamp(li, 0.0, 63.0) + 0.5) / 64.0;\n"
    "  return vec3(texture(uRampe, vec2(u, (vTeint.x + 0.5) / 32.0)).r, texture(uRampe, vec2(u, (vTeint.y + 0.5) / 32.0)).g,\n"
    "              texture(uRampe, vec2(u, (vTeint.z + 0.5) / 32.0)).b); }\n"
    "void main(){\n"
    "  int drap = int(vTeint.w + 0.5);\n"
    "  if ((drap & 4) == 0 || (drap & 1) != 0) discard;\n"
    "  bool plein = (drap & 2) != 0;\n"
    "  vec3 lit = rampe(plein ? 63.0 : floor(clamp(vLum, 0.0, 255.0) * 0.25));\n"
    "  o0 = vPl;\n"
    "  o1 = vec4(lit, plein ? 0.5 : 1.0);\n"
    "  o2 = vec4(plein ? lit : rampe(floor(clamp(vAmb, 0.0, 255.0) * 0.25)), 1.0);\n"
    "}\n";
static const char *FS_RT = TETE_ES
    "in vec2 vUv; out vec4 o; uniform sampler2D uT;\n"
    "void main(){ o = texture(uT, vUv); }\n";
static const char *VS_IMG = TETE_ES
    "layout(location=0) in vec2 aPos; out vec2 vUv;\n"
    "void main(){ vUv = vec2(aPos.x * 0.5 + 0.5, 0.5 - aPos.y * 0.5); gl_Position = vec4(aPos, 0.0, 1.0); }\n";
static const char *VS_COPIE = TETE_ES
    "layout(location=0) in vec2 aPos; out vec2 vUv;\n"
    "void main(){ vUv = aPos * 0.5 + 0.5; gl_Position = vec4(aPos, 0.0, 1.0); }\n";
static const char *FS_IMG = TETE_ES
    "in vec2 vUv; out vec4 o; uniform sampler2D uT;\n"
    "void main(){ o = texture(uT, vUv); if (o.a < 0.5) discard; }\n";

static GLuint PROG_TRI, PROG_IMG, VAO_TRI, VAO_IMG, BUF_TRI, BUF_IMG;
static GLuint TEX_FOND, TEX_TETE, TEX_RAMPE, TEX_LOGICIEL;
static GLuint FBO, RBO; static int FBO_L, FBO_H, FBO_AA;
static GLuint FBO_R, TEX_R, PROG_COPIE; static GLint U_COPIE;   /* resolution de l anticrenelage */
static GLint U_RAMPE, U_TRAME, U_ECH, U_T, U_RT, U_TRT, U_ORIG;
static GLuint PROG_RT, PROG_G, GFBO, GT[3]; static int GW, GH, RT_DIV = 1; static GLint U_GRAMPE;

static GLuint nuanceur(GLenum type, const char *src){
    GLuint s = glCreateShader(type); glShaderSource(s, 1, &src, 0); glCompileShader(s);
    GLint ok; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok){ glGetShaderInfoLog(s, sizeof vrg_erreur, 0, vrg_erreur); return 0; }
    return s;
}
static GLuint programme(const char *vs, const char *fs){
    GLuint v = nuanceur(GL_VERTEX_SHADER, vs), f = nuanceur(GL_FRAGMENT_SHADER, fs);
    if (!v || !f) return 0;
    GLuint p = glCreateProgram(); glAttachShader(p, v); glAttachShader(p, f); glLinkProgram(p);
    GLint ok; glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok){ glGetProgramInfoLog(p, sizeof vrg_erreur, 0, vrg_erreur); return 0; }
    return p;
}
static GLuint texture_vide(int l, int h){
    GLuint t; glGenTextures(1, &t); glBindTexture(GL_TEXTURE_2D, t);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, l, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, 0);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return t;
}
int vrg_init(void){
    vrg_erreur[0] = 0;
    PROG_TRI = programme(VS_TRI, FS_TRI); if (!PROG_TRI) return 0;
    PROG_IMG = programme(VS_IMG, FS_IMG); if (!PROG_IMG) return 0;
    PROG_COPIE = programme(VS_COPIE, FS_RT); if (!PROG_COPIE) return 0;
    U_COPIE = glGetUniformLocation(PROG_COPIE, "uT");
    U_RAMPE = glGetUniformLocation(PROG_TRI, "uRampe"); U_TRAME = glGetUniformLocation(PROG_TRI, "uTrame");
    U_ECH = glGetUniformLocation(PROG_TRI, "uEch"); U_T = glGetUniformLocation(PROG_IMG, "uT");
    U_RT = glGetUniformLocation(PROG_TRI, "uRT"); U_ORIG = glGetUniformLocation(PROG_TRI, "uOrig");
    /* lancer de rayons : ES 3.1 + tampon G flottant */
    const char *ext = (const char *)glGetString(GL_EXTENSIONS);
    GLint maj = 0, min = 0; glGetIntegerv(GL_MAJOR_VERSION, &maj); glGetIntegerv(GL_MINOR_VERSION, &min);
    int flottant = ext && strstr(ext, "GL_EXT_color_buffer_float");
    PROG_RT = programme(VS_IMG, FS_RT);
    if (PROG_RT) U_TRT = glGetUniformLocation(PROG_RT, "uT");
    PROG_G = programme(VS_G, FS_G);
    if (PROG_G) U_GRAMPE = glGetUniformLocation(PROG_G, "uRampe");
    if (maj * 10 + min < 31) snprintf(vrg_rt_erreur, sizeof vrg_rt_erreur, "OpenGL ES %d.%d (3.1 requis)", maj, min);
    else if (!flottant) snprintf(vrg_rt_erreur, sizeof vrg_rt_erreur, "EXT_color_buffer_float absent");
    else if (!PROG_G || !PROG_RT) snprintf(vrg_rt_erreur, sizeof vrg_rt_erreur, "tampon G : %s", vrg_erreur);
    else vrg_rt_ok = vr_rt_init(vrg_rt_erreur, sizeof vrg_rt_erreur);
    vrg_erreur[0] = 0;
    glGenVertexArrays(1, &VAO_TRI); glBindVertexArray(VAO_TRI);
    glGenBuffers(1, &BUF_TRI); glBindBuffer(GL_ARRAY_BUFFER, BUF_TRI);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(vr_sommet), (void *)0);
    glVertexAttribPointer(1, 1, GL_FLOAT, GL_FALSE, sizeof(vr_sommet), (void *)8);
    glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_FALSE, sizeof(vr_sommet), (void *)12);
    glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, sizeof(vr_sommet), (void *)16);
    glVertexAttribPointer(4, 1, GL_FLOAT, GL_FALSE, sizeof(vr_sommet), (void *)32);
    for (int i = 0; i < 5; i++) glEnableVertexAttribArray((GLuint)i);
    glGenVertexArrays(1, &VAO_IMG); glBindVertexArray(VAO_IMG);
    static const float plein[8] = { -1,-1, 1,-1, -1,1, 1,1 };
    glGenBuffers(1, &BUF_IMG); glBindBuffer(GL_ARRAY_BUFFER, BUF_IMG);
    glBufferData(GL_ARRAY_BUFFER, sizeof plein, plein, GL_STATIC_DRAW);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 8, (void *)0);
    glEnableVertexAttribArray(0);
    glBindVertexArray(0);
    TEX_FOND = texture_vide(VR_LARG, VR_HAUT); TEX_TETE = texture_vide(VR_LARG, VR_HAUT);
    TEX_LOGICIEL = texture_vide(VR_LARG, VR_HAUT); TEX_RAMPE = texture_vide(64, 32);
    glGetIntegerv(GL_MAX_SAMPLES, &vrg_aa_max);
    if (vrg_aa > vrg_aa_max) vrg_aa = vrg_aa_max >= 4 ? 4 : 0;
    return 1;
}
/* tampon multi-echantillons, taille de la surface */
static void fbo_preparer(int l, int h){
    if (FBO && l == FBO_L && h == FBO_H && vrg_aa == FBO_AA) return;
    if (FBO){ glDeleteFramebuffers(1, &FBO); glDeleteRenderbuffers(1, &RBO); FBO = RBO = 0; }
    if (FBO_R){ glDeleteFramebuffers(1, &FBO_R); glDeleteTextures(1, &TEX_R); FBO_R = TEX_R = 0; }
    FBO_L = l; FBO_H = h; FBO_AA = vrg_aa;
    if (vrg_aa <= 0) return;
    glGenRenderbuffers(1, &RBO); glBindRenderbuffer(GL_RENDERBUFFER, RBO);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, vrg_aa, GL_RGBA8, l, h);
    glGenFramebuffers(1, &FBO); glBindFramebuffer(GL_FRAMEBUFFER, FBO);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, RBO);
    int ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    /* la surface d affichage n est pas toujours en RGBA8 (RGBX, 565...) :
       une copie multi-echantillons vers elle serait refusee. On resout dans
       une texture RGBA8, puis on la dessine. */
    if (ok){
        TEX_R = texture_vide(l, h);
        glGenFramebuffers(1, &FBO_R); glBindFramebuffer(GL_FRAMEBUFFER, FBO_R);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, TEX_R, 0);
        ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    }
    if (!ok){
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glDeleteFramebuffers(1, &FBO); glDeleteRenderbuffers(1, &RBO); FBO = RBO = 0; vrg_aa = 0;
        if (FBO_R){ glDeleteFramebuffers(1, &FBO_R); glDeleteTextures(1, &TEX_R); FBO_R = TEX_R = 0; }
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}
static void envoyer(GLuint tex, int l, int h, const void *px){
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, l, h, GL_RGBA, GL_UNSIGNED_BYTE, px);
}
static void image(GLuint tex){
    glUseProgram(PROG_IMG); glBindVertexArray(VAO_IMG);
    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, tex); glUniform1i(U_T, 0);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}
int vrg_format_large(void){
    return vrg_format == 2 || (vrg_format == 0 && vr_memoire()[0x40DC8B] == 1);
}
void vrg_zone(int W, int H, int *x, int *y, int *w, int *h){
    int ax = vrg_format_large() ? 16 : 4, ay = vrg_format_large() ? 9 : 3;
    *w = W; *h = W * ay / ax;
    if (*h > H){ *h = H; *w = H * ax / ay; }
    *x = (W - *w) / 2; *y = (H - *h) / 2;
}
static int tampon_g(int l, int h){
    if (l <= 0 || h <= 0) return 0;
    if (GFBO && l == GW && h == GH) return 1;
    if (GFBO){ glDeleteFramebuffers(1, &GFBO); glDeleteTextures(3, GT); GFBO = 0; }
    GW = l; GH = h;
    glGenTextures(3, GT);
    for (int i = 0; i < 3; i++){
        glBindTexture(GL_TEXTURE_2D, GT[i]);
        glTexImage2D(GL_TEXTURE_2D, 0, i == 0 ? GL_RGBA32F : GL_RGBA8, l, h, 0, GL_RGBA, i == 0 ? GL_FLOAT : GL_UNSIGNED_BYTE, 0);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    }
    glGenFramebuffers(1, &GFBO); glBindFramebuffer(GL_FRAMEBUFFER, GFBO);
    for (int i = 0; i < 3; i++) glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0 + i, GL_TEXTURE_2D, GT[i], 0);
    static const GLenum B[3] = { GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT0 + 1, GL_COLOR_ATTACHMENT0 + 2 };
    glDrawBuffers(3, B);
    int ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (!ok){ glDeleteFramebuffers(1, &GFBO); glDeleteTextures(3, GT); GFBO = 0; GW = GH = 0; }
    return ok;
}
int vrg_interp; double vrg_T;
void vrg_dessiner(int W, int H){
    int x, y, w, h; vrg_zone(W, H, &x, &y, &w, &h);
    if (w <= 0 || h <= 0) return;
    const uint8_t *mem = vr_memoire();
    const vr_sommet *tri = 0; int n = 0;
    int rt = vrg_gpu && vrg_rt && vrg_rt_ok;
    if (vrg_gpu){
        vr_rendu_rt_actif(rt);
        if (vrg_interp) n = vr_rendu_gpu_interp(mem, vrg_T, FOND, TETE, &tri);
        else n = vr_rendu_gpu_debut(mem, vr_liste_affichee(), vr_rendu3d_actif(), FOND, TETE, &tri);
        if (rt){
            const vr_rt_tri *t; const vr_rt_lot *L; int nl, lt;
            vr_rendu_rt_scene(&t, &L, &nl, &lt);
            if (lt >= 0) vr_rt_preparer_lancer(t + L[lt].t0, L[lt].tn);
        }
        vr_rendu_gpu_fin();
        vr_rendu_rampe(mem, RAMPE);
    } else {
        vr_rendu(mem, vr_liste_affichee(), vr_rendu3d_actif(), RGB);
        for (int i = 0; i < VR_LARG * VR_HAUT; i++)
            FOND[i] = (uint32_t)RGB[i*3] | ((uint32_t)RGB[i*3+1] << 8) | ((uint32_t)RGB[i*3+2] << 16) | 0xFF000000u;
    }
    fbo_preparer(W, H);
    glBindFramebuffer(GL_FRAMEBUFFER, FBO ? FBO : vrg_sortie);
    glViewport(0, 0, W, H);
    glDisable(GL_SCISSOR_TEST); glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT);
    glViewport(x, y, w, h);
    glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE); glDisable(GL_BLEND);
    if (!vrg_gpu){
        envoyer(TEX_LOGICIEL, VR_LARG, VR_HAUT, FOND); image(TEX_LOGICIEL);
    } else {
        envoyer(TEX_FOND, VR_LARG, VR_HAUT, FOND);
        envoyer(TEX_TETE, VR_LARG, VR_HAUT, TETE);
        envoyer(TEX_RAMPE, 64, 32, RAMPE);
        image(TEX_FOND);
        const vr_rt_tri *rtt = 0; const vr_rt_lot *lots = 0; int nlots = 0, lt = -1;
        if (n > 0){
            glBindVertexArray(VAO_TRI); glBindBuffer(GL_ARRAY_BUFFER, BUF_TRI);
            glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)n * (GLsizeiptr)sizeof(vr_sommet), tri, GL_STREAM_DRAW);
        }
        glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, TEX_RAMPE);
        if (rt && n > 0){
            vr_rendu_rt_scene(&rtt, &lots, &nlots, &lt);
            if (lt >= 0){
                const vr_rt_lot *L = &lots[lt];
                int gw = w / RT_DIV, gh = h / RT_DIV;
                if (tampon_g(gw, gh)){
                    glBindFramebuffer(GL_FRAMEBUFFER, GFBO); glViewport(0, 0, gw, gh);
                    static const GLfloat zero[4] = { 0, 0, 0, 0 };
                    glClearBufferfv(GL_COLOR, 0, zero); glClearBufferfv(GL_COLOR, 1, zero); glClearBufferfv(GL_COLOR, 2, zero);
                    glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, TEX_RAMPE);
                    glUseProgram(PROG_G); glUniform1i(U_GRAMPE, 1);
                    glDrawArrays(GL_TRIANGLES, L->s0, L->sn);
                    vr_rt_preparer_attendre();
                    if (!vr_rt_tracer(L, TEX_RAMPE, GT[0], GT[1], GT[2], gw, gh)) lt = -1;
                    glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, TEX_RAMPE);
                } else lt = -1;
                glBindFramebuffer(GL_FRAMEBUFFER, FBO ? FBO : vrg_sortie); glViewport(x, y, w, h);
                int frais; double ms = vr_rt_ms(&frais);
                if (frais){
                    vrg_rt_ms = ms;
                    /* gouverneur : un telephone a moins de marge qu un PC (~6 ms) */
                    if (ms > 7.0){ if (vr_rt_spp > 1) vr_rt_spp--; else if (RT_DIV < 2) RT_DIV = 2; }
                    else if (ms < 3.0){ if (RT_DIV > 1 && ms < 2.0) RT_DIV = 1; else if (vr_rt_spp < 2) vr_rt_spp++; }
                }
            }
        }
        if (rt) vr_rt_preparer_attendre();
        glUseProgram(PROG_TRI); glBindVertexArray(VAO_TRI);
        glUniform1i(U_RAMPE, 1); glUniform1i(U_TRAME, vrg_trame);
        glUniform1f(U_ECH, (float)w / (float)VR_LARG); glUniform2f(U_ORIG, (float)x, (float)y);
        glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        if (lt >= 0){
            const vr_rt_lot *L = &lots[lt];
            glUniform1i(U_RT, 0);
            if (L->s0 > 0) glDrawArrays(GL_TRIANGLES, 0, L->s0);
            glUniform1i(U_RT, 2); glDrawArrays(GL_TRIANGLES, L->s0, L->sn);
            unsigned tm, ta; vr_rt_textures(&tm, &ta);
            glUseProgram(PROG_RT); glBindVertexArray(VAO_IMG);
            glActiveTexture(GL_TEXTURE0); glUniform1i(U_TRT, 0);
            glBlendFunc(GL_DST_COLOR, GL_ZERO); glBindTexture(GL_TEXTURE_2D, tm); glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
            glBlendFunc(GL_ONE, GL_ONE);        glBindTexture(GL_TEXTURE_2D, ta); glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            glUseProgram(PROG_TRI); glBindVertexArray(VAO_TRI);
            glUniform1i(U_RT, 1); glDrawArrays(GL_TRIANGLES, L->s0, L->sn);
            glUniform1i(U_RT, 0);
            if (n > L->s0 + L->sn) glDrawArrays(GL_TRIANGLES, L->s0 + L->sn, n - L->s0 - L->sn);
        } else if (n > 0){ glUniform1i(U_RT, 0); glDrawArrays(GL_TRIANGLES, 0, n); }
        glDisable(GL_BLEND);
        image(TEX_TETE);
    }
    if (FBO){
        glBindFramebuffer(GL_READ_FRAMEBUFFER, FBO); glBindFramebuffer(GL_DRAW_FRAMEBUFFER, FBO_R);
        glBlitFramebuffer(0, 0, W, H, 0, 0, W, H, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        glBindFramebuffer(GL_FRAMEBUFFER, vrg_sortie); glViewport(0, 0, W, H);
        glUseProgram(PROG_COPIE); glBindVertexArray(VAO_IMG);
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, TEX_R); glUniform1i(U_COPIE, 0);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
    glViewport(0, 0, W, H);
    glBindVertexArray(0);
}
