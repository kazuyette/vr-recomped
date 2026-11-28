/* Virtua Racing, recompile pour PC : remaster par lancer de rayons.
 *
 * Porte du traceur de vfplay (projet Virtua Fighter, gputrace.c, meme
 * auteur) : nuanceur de calcul OpenGL 4.3, BVH a coupe mediane reconstruit a
 * chaque image, positions d echantillonnage fixes, touches a egalite de
 * profondeur departagees par l ordre du peintre.
 *
 * RENDU HYBRIDE. La visibilite reste celle du materiel : la scene est tramee
 * dans l ordre du peintre, comme toujours, et cette passe ecrit aussi un
 * tampon G (plan du triangle en espace camera, couleur eclairee, couleur a
 * l ombre). Le nuanceur de calcul ne lance que les rayons SECONDAIRES
 * depuis ce tampon (ombre, occlusion, reflet) et rend deux images, M et A :
 * image finale = trame * M + A. Premier essai (rayons primaires compris,
 * comme vfplay) : 72 ms par image a 992 x 558 sur la RTX 3050 de kazuyette, avec
 * en prime les desaccords entre profondeur et ordre du peintre. Les rayons
 * primaires etaient le gros du cout ; les supprimer regle les deux.
 *
 * Ce que le traceur fait de plus que le materiel, et rien d autre :
 *  - vraies ombres portees du soleil (la direction de lumiere du jeu) ; une
 *    surface a l ombre retombe vers sa luminance AMBIANTE, celle que la
 *    formule du materiel lui donnerait sans le terme diffus. Les ombres
 *    tramees du jeu (polygones en damier) sont retirees ;
 *  - occlusion ambiante de contact (petit rayon, borne en unites du jeu) ;
 *  - reflet discret du decor sur la piste (Schlick, attenue avec la
 *    distance) et un leger speculaire.
 * La couleur de base reste celle du materiel : la teinte 5 bits lue dans la
 * rampe de la carte, a la luminance calculee par la formule du materiel.
 * Le traceur MODULE cette couleur, il ne la recalcule pas.
 *
 * Espace camera de VR : x a droite, y en haut, z devant ; ecran 496 x 384 :
 * sx = xc + x/z*zoomx + viewx, sy = yc - (y/z*zoomy + viewy). */
#ifdef _WIN32
#include <windows.h>
#include <GL/gl.h>
#define CS_TETE "#version 430\n"
typedef HANDLE fil_t;
#define FIL_FN(nom, arg) static DWORD WINAPI nom(LPVOID arg)
static int fil_creer(fil_t *h, LPTHREAD_START_ROUTINE f, void *a){ *h = CreateThread(0, 0, f, a, 0, 0); return *h != 0; }
static void fil_joindre(fil_t h){ WaitForSingleObject(h, INFINITE); CloseHandle(h); }
static double rt_ms_maintenant(void){ LARGE_INTEGER f, t; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t); return (double)t.QuadPart * 1000.0 / (double)f.QuadPart; }
#else
/* Android / Linux : OpenGL ES 3.1 (nuanceurs de calcul), fils POSIX */
#include <GLES3/gl31.h>
#include <EGL/egl.h>
#include <pthread.h>
#include <time.h>
#define CS_TETE "#version 310 es\nprecision highp float;\nprecision highp int;\nprecision highp sampler2D;\nprecision highp image2D;\n"
typedef pthread_t fil_t;
#define FIL_FN(nom, arg) static void *nom(void *arg)
static int fil_creer(fil_t *h, void *(*f)(void *), void *a){ return pthread_create(h, 0, f, a) == 0; }
static void fil_joindre(fil_t h){ pthread_join(h, 0); }
static double rt_ms_maintenant(void){ struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000.0 + t.tv_nsec / 1e6; }
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdint.h>
#include "vr.h"
#include "vr_rt.h"

#define GL_COMPUTE_SHADER 0x91B9
#define GL_SHADER_STORAGE_BUFFER 0x90D2
#define GL_DYNAMIC_DRAW 0x88E8
#define GL_COMPILE_STATUS 0x8B81
#define GL_LINK_STATUS 0x8B82
#define GL_WRITE_ONLY 0x88B9
#define GL_RGBA8 0x8058
#define GL_RGBA16F 0x881A
#define GL_SHADER_IMAGE_ACCESS_BARRIER_BIT 0x20
#define GL_TEXTURE_FETCH_BARRIER_BIT 0x08
#define GL_TIME_ELAPSED 0x88BF
#define GL_QUERY_RESULT 0x8866
#define GL_QUERY_RESULT_AVAILABLE 0x8867
#define GL_TEXTURE0 0x84C0
#define GL_CLAMP_TO_EDGE 0x812F

#ifndef APIENTRY
#define APIENTRY
#endif
typedef char GLch; typedef ptrdiff_t GLsip;
#define F(ret, nom, args) typedef ret (APIENTRY *t_##nom) args; static t_##nom p_##nom;
F(GLuint, glCreateShader, (GLenum))
F(void, glShaderSource, (GLuint, GLsizei, const GLch *const*, const GLint *))
F(void, glCompileShader, (GLuint))
F(void, glGetShaderiv, (GLuint, GLenum, GLint *))
F(void, glGetShaderInfoLog, (GLuint, GLsizei, GLsizei *, GLch *))
F(GLuint, glCreateProgram, (void))
F(void, glAttachShader, (GLuint, GLuint))
F(void, glLinkProgram, (GLuint))
F(void, glGetProgramiv, (GLuint, GLenum, GLint *))
F(void, glGetProgramInfoLog, (GLuint, GLsizei, GLsizei *, GLch *))
F(void, glUseProgram, (GLuint))
F(void, glDeleteShader, (GLuint))
F(void, glGenBuffers, (GLsizei, GLuint *))
F(void, glBindBuffer, (GLenum, GLuint))
F(void, glBufferData, (GLenum, GLsip, const void *, GLenum))
F(void, glBindBufferBase, (GLenum, GLuint, GLuint))
F(void, glDispatchCompute, (GLuint, GLuint, GLuint))
F(void, glMemoryBarrier, (GLbitfield))
F(void, glBindImageTexture, (GLuint, GLuint, GLint, GLboolean, GLint, GLenum, GLenum))
F(void, glTexStorage2D, (GLenum, GLsizei, GLenum, GLsizei, GLsizei))
F(GLint, glGetUniformLocation, (GLuint, const GLch *))
F(void, glUniform1i, (GLint, GLint))
F(void, glUniform1f, (GLint, GLfloat))
F(void, glUniform3f, (GLint, GLfloat, GLfloat, GLfloat))
F(void, glUniform4f, (GLint, GLfloat, GLfloat, GLfloat, GLfloat))
F(void, glActiveTexture, (GLenum))
F(void, glGenQueries, (GLsizei, GLuint *))
F(void, glBeginQuery, (GLenum, GLuint))
F(void, glEndQuery, (GLenum))
F(void, glGetQueryObjectiv, (GLuint, GLenum, GLint *))
F(void, glGetQueryObjectui64v, (GLuint, GLenum, unsigned long long *))
#undef F

#ifdef _WIN32
static void *gl_get(const char *nom){
    void *p = (void *)wglGetProcAddress(nom);
    if (!p || p == (void *)1 || p == (void *)2 || p == (void *)3 || p == (void *)(intptr_t)-1){
        HMODULE m = GetModuleHandleA("opengl32.dll");
        p = m ? (void *)GetProcAddress(m, nom) : 0;
    }
    return p;
}
#else
/* OpenGL ES : le minuteur GPU est l extension EXT_disjoint_timer_query */
static void *gl_get(const char *nom){
    const char *x = (const char *)glGetString(GL_EXTENSIONS);
    if (strstr(nom, "Quer")){
        if (!x || !strstr(x, "GL_EXT_disjoint_timer_query")) return 0;
        char n2[96]; snprintf(n2, sizeof n2, "%sEXT", nom);
        return (void *)eglGetProcAddress(n2);
    }
    return (void *)eglGetProcAddress(nom);
}
#endif

/* ------------------------------------------------------------ nuanceur */
static const char *CS =
CS_TETE
"layout(local_size_x = 8, local_size_y = 8) in;\n"
"layout(rgba16f, binding = 0) uniform writeonly image2D uV;\n"  /* visibilite, occlusion, reflet (bruts) */
"layout(rgba8, binding = 1) uniform writeonly image2D uA;\n"
"uniform sampler2D uG0, uG1, uG2;\n"   /* tampon G : plan ; couleur eclairee + drapeau ; couleur a l ombre */
"struct Tri { vec4 p0; vec4 e1; vec4 e2; vec4 n; vec4 lum; vec4 col; };\n"
"struct Node { vec4 bmin; vec4 bmax; ivec4 links; };\n"
"layout(std430, binding = 1) readonly buffer Tris  { Tri  tris[];  };\n"
"layout(std430, binding = 2) readonly buffer Nodes { Node nodes[]; };\n"
"uniform sampler2D uRampe;\n"
"uniform int uNNodes, uSpp, uQual, uW, uH;\n"
"uniform float uXc, uYc, uZx, uZy, uVx, uVy;\n"
"uniform vec3 uLight;\n"        /* vers la source */
"uniform vec4 uReg;\n"          /* force de l ombre, rayon AO max, portee du reflet, portee des ombres */
"const float TIE = 1e-4;\n"
/* ORDRE DU PEINTRE : sur la piste, marquages et bandes sont des polygones
   COPLANAIRES poses sur le bitume ; le materiel les departage par l ordre de
   dessin. Deux touches a moins de TIE en relatif sont a egalite, et le rang
   (n.w) tranche : le dernier dessine gagne, comme sur la carte.
   Mesure sur la scene des stands (trame 2000, 248 x 192) : 1,3 % des pixels
   donnaient un gagnant different du peintre ; parmi eux, les surfaces
   PARALLELES (|n.n'| > 0,9 : bandes, liseres, pieces rapportees) sont
   decalees de 0,02 unite en mediane, jusqu a 7 % de la profondeur pres de la
   camera. Pour elles la fenetre d egalite passe a 0,06 + 0,8 % de t : il en
   reste 8 sur 56. Les autres desaccords (surfaces non paralleles, ecart ~1
   unite) sont les erreurs du tri par polygone du materiel : la on garde la
   vraie profondeur. */
"bool boite(int ni, vec3 o, vec3 inv, float tmax){\n"
"  vec3 ta = (nodes[ni].bmin.xyz - o) * inv, tb = (nodes[ni].bmax.xyz - o) * inv;\n"
"  vec3 lo = min(ta, tb), hi = max(ta, tb);\n"
"  return max(max(lo.x, lo.y), max(lo.z, 0.0)) <= min(min(hi.x, hi.y), min(hi.z, tmax));\n"
"}\n"
"float touche(int ti, vec3 o, vec3 d, float tmax, out vec2 uv){\n"
"  vec3 e1 = tris[ti].e1.xyz, e2 = tris[ti].e2.xyz;\n"
"  vec3 p = cross(d, e2); float det = dot(e1, p);\n"
"  if (abs(det) < 1e-12) return -1.0;\n"
"  float inv = 1.0 / det; vec3 s = o - tris[ti].p0.xyz;\n"
"  float u = dot(s, p) * inv; if (u < 0.0 || u > 1.0) return -1.0;\n"
"  vec3 q = cross(s, e1); float v = dot(d, q) * inv;\n"
"  if (v < 0.0 || u + v > 1.0) return -1.0;\n"
"  float t = dot(e2, q) * inv; uv = vec2(u, v);\n"
"  return (t > 1e-5 && t < tmax) ? t : -1.0;\n"
"}\n"
/* tous = 0 : les faces de dos (drap & 2) sont ignorees -- le materiel ne
   les dessine pas, un rayon primaire ou reflechi ne doit pas les voir */
"int tracer(vec3 o, vec3 d, int tous, float tmax, out float bt, out vec2 buv){\n"
"  bt = tmax; int best = -1; buv = vec2(0.0);\n"
"  if (uNNodes == 0) return -1;\n"
"  vec3 inv = 1.0 / max(abs(d), vec3(1e-20)) * sign(d + vec3(1e-30));\n"
"  int pile[64]; int sp = 0; pile[sp++] = 0;\n"
"  while (sp > 0){\n"
"    int ni = pile[--sp];\n"
"    float lim = bt + (tous == 0 ? max(bt * TIE, 0.06 + bt * 0.008) : bt * TIE);\n"
"    if (!boite(ni, o, inv, lim)) continue;\n"
"    int n = nodes[ni].links.w;\n"
"    if (n > 0){\n"
"      int f = nodes[ni].links.z;\n"
"      for (int i = 0; i < n; i++){\n"
"        int ti = f + i;\n"
"        if (tous == 0 && (int(tris[ti].col.w) & 2) != 0) continue;\n"
"        lim = bt + (tous == 0 ? max(bt * TIE, 0.06 + bt * 0.008) : bt * TIE);\n"
"        vec2 uv; float t = touche(ti, o, d, lim, uv);\n"
"        if (t <= 0.0) continue;\n"
"        if (best < 0){ bt = t; best = ti; buv = uv; continue; }\n"
"        float w = bt * TIE;\n"
"        if (tous == 0 && abs(dot(tris[ti].n.xyz, tris[best].n.xyz)) > 0.9) w = max(w, 0.06 + bt * 0.008);\n"
"        if (t < bt - w || (t < bt + w && tris[ti].n.w > tris[best].n.w)){ bt = t; best = ti; buv = uv; }\n"
"      }\n"
"    } else if (sp + 2 <= 64){\n"
"      int ax = nodes[ni].links.z;\n"
"      if (d[ax] > 0.0){ pile[sp++] = nodes[ni].links.y; pile[sp++] = nodes[ni].links.x; }\n"
"      else { pile[sp++] = nodes[ni].links.x; pile[sp++] = nodes[ni].links.y; }\n"
"    }\n"
"  }\n"
"  return best;\n"
"}\n"
"bool occulte(vec3 o, vec3 d, float tmax){\n"
"  if (uNNodes == 0) return false;\n"
"  vec3 inv = 1.0 / max(abs(d), vec3(1e-20)) * sign(d + vec3(1e-30));\n"
"  int pile[64]; int sp = 0; pile[sp++] = 0;\n"
"  while (sp > 0){\n"
"    int ni = pile[--sp];\n"
"    if (!boite(ni, o, inv, tmax)) continue;\n"
"    int n = nodes[ni].links.w;\n"
"    if (n > 0){\n"
"      int f = nodes[ni].links.z; vec2 uv;\n"
"      for (int i = 0; i < n; i++) if (touche(f + i, o, d, tmax, uv) > 0.0) return true;\n"
"    } else if (sp + 2 <= 64){ pile[sp++] = nodes[ni].links.x; pile[sp++] = nodes[ni].links.y; }\n"
"  }\n"
"  return false;\n"
"}\n"
/* la rampe de la carte : luminance 0..255 -> 64 paliers, une rampe par
   composante (rouge, vert, bleu dans les canaux r, g, b de la texture) */
"vec3 rampe(vec3 c5, float lum){\n"
"  float u = (clamp(floor(clamp(lum, 0.0, 255.0) * 0.25), 0.0, 63.0) + 0.5) / 64.0;\n"
"  return vec3(texture(uRampe, vec2(u, (c5.x + 0.5) / 32.0)).r,\n"
"              texture(uRampe, vec2(u, (c5.y + 0.5) / 32.0)).g,\n"
"              texture(uRampe, vec2(u, (c5.z + 0.5) / 32.0)).b);\n"
"}\n"
"float lumi(int ti, vec2 uv){\n"
"  vec4 l = tris[ti].lum;\n"
"  if ((int(tris[ti].col.w) & 1) != 0) return 255.0;\n"
"  return l.x * (1.0 - uv.x - uv.y) + l.y * uv.x + l.z * uv.y;\n"
"}\n"
"void main(){\n"
"  ivec2 pix = ivec2(gl_GlobalInvocationID.xy);\n"
"  if (pix.x >= uW || pix.y >= uH) return;\n"
"  ivec2 gp = ivec2(pix.x, uH - 1 - pix.y);\n"   /* le tampon G est une image OpenGL : ligne 0 en bas */
"  vec4 g1 = texelFetch(uG1, gp, 0);\n"
"  if (g1.a < 0.25){ imageStore(uV, pix, vec4(1.0, 0.0, 0.0, 0.0)); imageStore(uA, pix, vec4(0.0)); return; }\n"
"  vec4 pl = texelFetch(uG0, gp, 0);\n"
"  vec3 lit = g1.rgb, ombre = texelFetch(uG2, gp, 0).rgb;\n"
"  bool plein = g1.a < 0.75;\n"
"  float px = (float(pix.x) + 0.5) * 496.0 / float(uW), py = (float(pix.y) + 0.5) * 384.0 / float(uH);\n"
"  vec3 d = normalize(vec3((px - uXc - uVx) / uZx, (uYc - py - uVy) / uZy, 1.0));\n"
"  vec3 n = pl.xyz; float dn = dot(n, d);\n"
"  if (abs(dn) < 1e-6){ imageStore(uV, pix, vec4(1.0, 0.0, 0.0, 0.0)); imageStore(uA, pix, vec4(0.0)); return; }\n"
"  float t = pl.w / dn;\n"
"  if (!(t > 0.0)){ imageStore(uV, pix, vec4(1.0, 0.0, 0.0, 0.0)); imageStore(uA, pix, vec4(0.0)); return; }\n"
"  vec3 p = d * t, po = p + n * (t * 4e-4 + 2e-3);\n"
/* motif FIXE par pixel (4 x 4 entrelace) : l erreur d echantillonnage
   devient un motif regulier, pas un grain */
"  int m = (pix.x & 3) + 4 * (pix.y & 3);\n"
"  const float ORD[16] = float[16](0.,8.,2.,10.,12.,4.,14.,6.,3.,11.,1.,9.,15.,7.,13.,5.);\n"
"  float rot = ORD[m] / 16.0 * 6.2831853;\n"
"  vec3 c = lit, add = vec3(0.0);\n"
"  float ndl = dot(n, uLight), vis = 1.0;\n"
"  if (!plein && ndl > 0.0){\n"
"    vec3 tx = normalize(abs(uLight.y) < 0.9 ? cross(uLight, vec3(0,1,0)) : cross(uLight, vec3(1,0,0)));\n"
"    vec3 ty = cross(uLight, tx);\n"
"    float s = 0.0;\n"
"    for (int k = 0; k < uSpp; k++){\n"
"      float a = rot + float(k) * 6.2831853 / float(uSpp), r = 0.6 + 0.4 * fract(float(k) * 0.618 + ORD[m] / 16.0);\n"
"      vec3 l = normalize(uLight + (tx * cos(a) + ty * sin(a)) * (0.03 * r));\n"
"      s += occulte(po, l, uReg.w) ? 0.0 : 1.0;\n"
"    }\n"
"    vis = s / float(uSpp);\n"

"    if (vis > 0.0){ float h = dot(n, normalize(uLight - d)); if (h > 0.0) add += vec3(pow(h, 40.0) * 0.20 * vis); }\n"
"  }\n"
"  float occ = 0.0;\n"
"  if (uQual >= 2 && !plein){\n"
"    vec3 tu = normalize(abs(n.y) < 0.9 ? cross(n, vec3(0,1,0)) : cross(n, vec3(1,0,0))), tv = cross(n, tu);\n"
"    float r = min(t * 0.15, uReg.y);\n"
"    for (int k = 0; k < uSpp; k++){\n"
"      float fi = (float(k) + 0.5) / float(uSpp), ph = rot + float(k) * 2.39996;\n"
"      float sr = sqrt(fi), cr = sqrt(1.0 - fi);\n"
"      vec3 bd = normalize(tu * (cos(ph) * sr) + tv * (sin(ph) * sr) + n * cr);\n"
"      if (occulte(po, bd, r)) occ += 0.7;\n"
"    }\n"
"    occ /= float(uSpp);\n"
"  }\n"
"  float sol = smoothstep(0.80, 0.95, n.y);\n"
"  float ndv = clamp(-dot(n, d), 0.0, 1.0);\n"
"  float rim = pow(1.0 - ndv, 3.0) * 0.12 * (1.0 - sol);\n"
"  add = add * (1.0 - sol) + lit * rim;\n"
"  float kr = 0.0; vec3 refl = vec3(0.0);\n"
"  if (uQual >= 1 && sol > 0.0){\n"
"    float f = pow(1.0 - ndv, 5.0);\n"
"    kr = (0.04 + 0.30 * f) * sol;\n"
"    if (kr > 0.05){\n"
"      vec3 rd = reflect(d, n); float rt; vec2 ruv;\n"
"      int ri = tracer(po, rd, 0, uReg.z, rt, ruv);\n"
"      if (ri >= 0){\n"
"        kr *= max(1.0 - rt / uReg.z, 0.0) * max(1.0 - t / (uReg.w * 2.0), 0.0);\n"
"        refl = rampe(tris[ri].col.xyz, lumi(ri, ruv));\n"
"      } else kr = 0.0;\n"
"    } else kr = 0.0;\n"
"  }\n"
/* sortie : V (visibilite, occlusion, poids du reflet) BRUTS, filtres par la
   seconde passe qui en tire M ; A = speculaire, liseré et reflet. Image
   finale = trame * M + A. */
"  vec3 A = add * (1.0 - kr) + refl * kr;\n"
"  imageStore(uV, pix, vec4(vis, occ, kr, 1.0));\n"
"  imageStore(uA, pix, vec4(clamp(A, 0.0, 1.0), 1.0));\n"
"}\n";

/* Seconde passe : filtre bilateral 5 x 5 de la visibilite et de
   l occlusion. Le motif 4 x 4 des rayons d ombre, laisse brut, se voyait en
   pointille sur les penombres (capture de kazuyette, 27/09) ; un voisinage de 5 x 5
   couvre une periode entiere du motif, donc le moyenne exactement. Les
   voisins ne comptent que s ils sont sur le meme plan (normale proche et
   point du voisin a moins de 2 % de la profondeur du plan courant) : pas de
   fuite d ombre de la voiture vers la piste. */
static const char *CS2 =
CS_TETE
"layout(local_size_x = 8, local_size_y = 8) in;\n"
"layout(rgba8, binding = 0) uniform writeonly image2D uM;\n"
"uniform sampler2D uV, uG0, uG1, uG2;\n"
"uniform int uW, uH;\n"
"uniform float uXc, uYc, uZx, uZy, uVx, uVy;\n"
"uniform vec4 uReg;\n"
"vec3 rayon(ivec2 q){\n"
"  float px = (float(q.x) + 0.5) * 496.0 / float(uW), py = (float(q.y) + 0.5) * 384.0 / float(uH);\n"
"  return vec3((px - uXc - uVx) / uZx, (uYc - py - uVy) / uZy, 1.0);\n"
"}\n"
"void main(){\n"
"  ivec2 pix = ivec2(gl_GlobalInvocationID.xy);\n"
"  if (pix.x >= uW || pix.y >= uH) return;\n"
"  ivec2 gp = ivec2(pix.x, uH - 1 - pix.y);\n"
"  vec4 g1 = texelFetch(uG1, gp, 0);\n"
"  if (g1.a < 0.25){ imageStore(uM, pix, vec4(1.0)); return; }\n"
"  vec4 pl = texelFetch(uG0, gp, 0);\n"
"  vec4 v0 = texelFetch(uV, pix, 0);\n"
"  vec3 d0 = rayon(pix); float t0 = pl.w / dot(pl.xyz, d0);\n"
"  float tol = abs(t0) * 0.02 + 0.01;\n"
"  float sw = 0.0, sv = 0.0, so = 0.0;\n"
"  for (int dy = -2; dy <= 2; dy++) for (int dx = -2; dx <= 2; dx++){\n"
"    ivec2 q = pix + ivec2(dx, dy);\n"
"    if (q.x < 0 || q.y < 0 || q.x >= uW || q.y >= uH) continue;\n"
"    ivec2 gq = ivec2(q.x, uH - 1 - q.y);\n"
"    if (texelFetch(uG1, gq, 0).a < 0.25) continue;\n"
"    vec4 plq = texelFetch(uG0, gq, 0);\n"
"    float cn = dot(pl.xyz, plq.xyz);\n"
"    if (cn < 0.95) continue;\n"
"    vec3 dq = rayon(q); float tq = plq.w / dot(plq.xyz, dq);\n"
"    float ec = abs(dot(pl.xyz, dq * tq) - pl.w);\n"
"    if (ec > tol) continue;\n"
"    float w = exp(-0.25 * float(dx * dx + dy * dy));\n"
"    vec4 vq = texelFetch(uV, q, 0);\n"
"    sv += w * vq.r; so += w * vq.g; sw += w;\n"
"  }\n"
"  float vis = sw > 0.0 ? sv / sw : v0.r, occ = sw > 0.0 ? so / sw : v0.g;\n"
"  vec3 lit = g1.rgb, ombre = texelFetch(uG2, gp, 0).rgb;\n"
"  vec3 c = mix(lit, ombre, uReg.x * (1.0 - vis)) * (1.0 - 0.35 * occ);\n"
"  vec3 M = clamp(c / max(lit, vec3(1.0/255.0)), 0.0, 1.0) * (1.0 - v0.b);\n"
"  imageStore(uM, pix, vec4(M, 1.0));\n"
"}\n";

typedef struct { float p0[4], e1[4], e2[4], n[4], lum[4], col[4]; } GTri;
typedef struct { float bmin[4], bmax[4]; int32_t links[4]; } GNode;

static GLuint PROG, PROG2, SSBO_T, SSBO_N, TEXM, TEXA, TEXV, Q[3];
static GLint U2_W, U2_H, U2_XC, U2_YC, U2_ZX, U2_ZY, U2_VX, U2_VY, U2_REG, U2_V, U2_G0, U2_G1, U2_G2;
static int TW, TH, QSLOT, QATT[3], MINUT, FRAIS;
static double DERNIER_MS;
static GLint U_NN, U_SPP, U_QUAL, U_W, U_H, U_XC, U_YC, U_ZX, U_ZY, U_VX, U_VY, U_FEN, U_LIGHT, U_REG, U_RAMPE, U_G0, U_G1, U_G2;
static GTri *TR, *PERM; static GNode *ND; static int32_t *IDX; static int CAPT, NT, NN;
int vr_rt_spp = 1, vr_rt_qualite = 2, vr_rt_ntri, vr_rt_nnoeuds;
double vr_rt_bvh_ms;
float vr_rt_ombre = 0.80f, vr_rt_ao = 2.5f, vr_rt_reflet = 15.0f, vr_rt_portee = 25.0f;

int vr_rt_init(char *err, int n)
{
    while (glGetError() != GL_NO_ERROR) { }
    #define L(nom) if (!(p_##nom = (t_##nom)gl_get(#nom))){ snprintf(err, n, "fonction OpenGL absente : %s (pilote < 4.3 ?)", #nom); return 0; }
    L(glCreateShader) L(glShaderSource) L(glCompileShader) L(glGetShaderiv) L(glGetShaderInfoLog)
    L(glCreateProgram) L(glAttachShader) L(glLinkProgram) L(glGetProgramiv) L(glGetProgramInfoLog)
    L(glUseProgram) L(glDeleteShader) L(glGenBuffers) L(glBindBuffer) L(glBufferData) L(glBindBufferBase)
    L(glDispatchCompute) L(glMemoryBarrier) L(glBindImageTexture) L(glTexStorage2D) L(glGetUniformLocation)
    L(glUniform1i) L(glUniform1f) L(glUniform3f) L(glUniform4f) L(glActiveTexture)
    #undef L
    p_glGenQueries = (t_glGenQueries)gl_get("glGenQueries"); p_glBeginQuery = (t_glBeginQuery)gl_get("glBeginQuery");
    p_glEndQuery = (t_glEndQuery)gl_get("glEndQuery"); p_glGetQueryObjectiv = (t_glGetQueryObjectiv)gl_get("glGetQueryObjectiv");
    p_glGetQueryObjectui64v = (t_glGetQueryObjectui64v)gl_get("glGetQueryObjectui64v");
    MINUT = p_glGenQueries && p_glBeginQuery && p_glEndQuery && p_glGetQueryObjectiv && p_glGetQueryObjectui64v;
    GLuint s = p_glCreateShader(GL_COMPUTE_SHADER);
    p_glShaderSource(s, 1, &CS, 0); p_glCompileShader(s);
    GLint ok = 0; p_glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok){ char l[900]; l[0] = 0; p_glGetShaderInfoLog(s, sizeof l, 0, l); snprintf(err, n, "nuanceur de calcul refuse : %s", l); return 0; }
    PROG = p_glCreateProgram(); p_glAttachShader(PROG, s); p_glLinkProgram(PROG); p_glDeleteShader(s);
    p_glGetProgramiv(PROG, GL_LINK_STATUS, &ok);
    if (!ok){ char l[900]; l[0] = 0; p_glGetProgramInfoLog(PROG, sizeof l, 0, l); snprintf(err, n, "edition de liens refusee : %s", l); return 0; }
    #define U(v, nom) v = p_glGetUniformLocation(PROG, nom);
    U(U_NN, "uNNodes") U(U_SPP, "uSpp") U(U_QUAL, "uQual") U(U_W, "uW") U(U_H, "uH")
    U(U_XC, "uXc") U(U_YC, "uYc") U(U_ZX, "uZx") U(U_ZY, "uZy") U(U_VX, "uVx") U(U_VY, "uVy")
    U(U_FEN, "uFen") U(U_LIGHT, "uLight") U(U_REG, "uReg") U(U_RAMPE, "uRampe")
    U(U_G0, "uG0") U(U_G1, "uG1") U(U_G2, "uG2")
    #undef U
    s = p_glCreateShader(GL_COMPUTE_SHADER);
    p_glShaderSource(s, 1, &CS2, 0); p_glCompileShader(s);
    p_glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok){ char l[900]; l[0] = 0; p_glGetShaderInfoLog(s, sizeof l, 0, l); snprintf(err, n, "filtre refuse : %s", l); return 0; }
    PROG2 = p_glCreateProgram(); p_glAttachShader(PROG2, s); p_glLinkProgram(PROG2); p_glDeleteShader(s);
    p_glGetProgramiv(PROG2, GL_LINK_STATUS, &ok);
    if (!ok){ char l[900]; l[0] = 0; p_glGetProgramInfoLog(PROG2, sizeof l, 0, l); snprintf(err, n, "filtre : edition de liens refusee : %s", l); return 0; }
    #define U(v, nom) v = p_glGetUniformLocation(PROG2, nom);
    U(U2_W, "uW") U(U2_H, "uH") U(U2_XC, "uXc") U(U2_YC, "uYc") U(U2_ZX, "uZx") U(U2_ZY, "uZy")
    U(U2_VX, "uVx") U(U2_VY, "uVy") U(U2_REG, "uReg") U(U2_V, "uV") U(U2_G0, "uG0") U(U2_G1, "uG1") U(U2_G2, "uG2")
    #undef U
    p_glGenBuffers(1, &SSBO_T); p_glGenBuffers(1, &SSBO_N);
    if (MINUT){ p_glGenQueries(3, Q); if (!Q[0] || !Q[1] || !Q[2]) MINUT = 0; }
    if (glGetError() != GL_NO_ERROR){ snprintf(err, n, "erreur OpenGL a l initialisation du traceur"); return 0; }
    return 1;
}

/* ----------------------------------------------------------------- BVH */
/* Coupe par SAH a 12 casiers (et non a la mediane comme vfplay) : la scene de
   VR melange des triangles de terrain immenses et des pieces de voiture
   minuscules, et la mediane y produit des boites qui se chevauchent
   largement. Les noeuds internes rangent leur axe de coupe dans links[2] :
   le parcours descend d abord dans l enfant le plus proche. */
/* (compteur des feuilles jusqu a 12 triangles quand la SAH le juge rentable) */
static float surface(const float *mn, const float *mx){
    float x = mx[0]-mn[0], y = mx[1]-mn[1], z = mx[2]-mn[2];
    if (x < 0 || y < 0 || z < 0) return 0;
    return x*y + y*z + z*x;
}
static float *CT;   /* centroides */
static float *BB;   /* boites des triangles : min xyz, max xyz */
#define boite_tri(t, mn, mx) do { const float *b_ = &BB[(size_t)((t) - TR) * 6]; \
    (mn)[0] = b_[0]; (mn)[1] = b_[1]; (mn)[2] = b_[2]; (mx)[0] = b_[3]; (mx)[1] = b_[4]; (mx)[2] = b_[5]; } while (0)
/* decoupe le noeud ni (bornes, choix SAH, partition de IDX) ; 1 = noeud
   interne (*lc triangles a gauche), 0 = feuille */
static int decouper_noeud(int ni, int first, int count, int *lc_){
    GNode *n = &ND[ni];
    float cmn[3] = { 1e30f, 1e30f, 1e30f }, cmx[3] = { -1e30f, -1e30f, -1e30f };
    for (int a = 0; a < 3; a++){ n->bmin[a] = 1e30f; n->bmax[a] = -1e30f; }
    n->bmin[3] = n->bmax[3] = 0;
    for (int i = 0; i < count; i++){
        int k = IDX[first + i]; float mn[3], mx[3]; boite_tri(&TR[k], mn, mx);
        for (int a = 0; a < 3; a++){
            if (mn[a] < n->bmin[a]) n->bmin[a] = mn[a];
            if (mx[a] > n->bmax[a]) n->bmax[a] = mx[a];
            float c = CT[k*3+a];
            if (c < cmn[a]) cmn[a] = c; if (c > cmx[a]) cmx[a] = c;
        }
    }
    if (count <= 4){ n->links[0] = n->links[1] = -1; n->links[2] = first; n->links[3] = count; return 0; }
    enum { NB = 12 };
    float meilleur = 1e30f; int bax = -1, bcut = 0;
    /* un seul axe, le plus etendu en centroides : trois fois moins de
       travail pour une qualite a peine moindre (mesure sur la scene des
       stands : construction 5,5 -> 2 ms) */
    int adom = 0;
    for (int a = 1; a < 3; a++) if (cmx[a] - cmn[a] > cmx[adom] - cmn[adom]) adom = a;
    for (int a = adom; a == adom; a++){
        float ext = cmx[a] - cmn[a];
        if (!(ext > 1e-9f)) continue;
        int nb[NB] = { 0 }; float bmn[NB][3], bmx[NB][3];
        for (int b = 0; b < NB; b++) for (int c = 0; c < 3; c++){ bmn[b][c] = 1e30f; bmx[b][c] = -1e30f; }
        for (int i = 0; i < count; i++){
            int k = IDX[first + i];
            int b = (int)((CT[k*3+a] - cmn[a]) / ext * NB); if (b >= NB) b = NB - 1; if (b < 0) b = 0;
            float mn[3], mx[3]; boite_tri(&TR[k], mn, mx);
            nb[b]++;
            for (int c = 0; c < 3; c++){ if (mn[c] < bmn[b][c]) bmn[b][c] = mn[c]; if (mx[c] > bmx[b][c]) bmx[b][c] = mx[c]; }
        }
        /* balayage : surfaces cumulees a gauche et a droite */
        float sg[NB], sd[NB]; int ng[NB], nd[NB];
        float mn[3] = { 1e30f, 1e30f, 1e30f }, mx[3] = { -1e30f, -1e30f, -1e30f }; int c0 = 0;
        for (int b = 0; b < NB; b++){
            c0 += nb[b];
            for (int c = 0; c < 3; c++){ if (bmn[b][c] < mn[c]) mn[c] = bmn[b][c]; if (bmx[b][c] > mx[c]) mx[c] = bmx[b][c]; }
            sg[b] = surface(mn, mx); ng[b] = c0;
        }
        for (int c = 0; c < 3; c++){ mn[c] = 1e30f; mx[c] = -1e30f; } c0 = 0;
        for (int b = NB - 1; b >= 0; b--){
            c0 += nb[b];
            for (int c = 0; c < 3; c++){ if (bmn[b][c] < mn[c]) mn[c] = bmn[b][c]; if (bmx[b][c] > mx[c]) mx[c] = bmx[b][c]; }
            sd[b] = surface(mn, mx); nd[b] = c0;
        }
        for (int b = 0; b < NB - 1; b++){
            if (!ng[b] || !nd[b+1]) continue;
            float cout = sg[b] * ng[b] + sd[b+1] * nd[b+1];
            if (cout < meilleur){ meilleur = cout; bax = a; bcut = b; }
        }
    }
    float sp = surface(n->bmin, n->bmax);
    if (bax < 0 || (count <= 12 && meilleur >= sp * count)){
        if (count <= 12 || bax < 0){
            if (bax < 0 && count > 12){
                /* centroides confondus : coupe au milieu de la liste */
                *lc_ = count / 2;
                ND[ni].links[2] = 0; ND[ni].links[3] = 0;
                return 1;
            }
            n->links[0] = n->links[1] = -1; n->links[2] = first; n->links[3] = count; return 0;
        }
    }
    /* partition selon le casier */
    float ext = cmx[bax] - cmn[bax];
    int i = first, j = first + count - 1;
    while (i <= j){
        int k = IDX[i];
        int b = (int)((CT[k*3+bax] - cmn[bax]) / ext * NB); if (b >= NB) b = NB - 1; if (b < 0) b = 0;
        if (b <= bcut) i++;
        else { int x = IDX[i]; IDX[i] = IDX[j]; IDX[j] = x; j--; }
    }
    int lc = i - first;
    if (lc <= 0 || lc >= count) lc = count / 2;
    ND[ni].links[2] = bax; ND[ni].links[3] = 0;
    *lc_ = lc;
    return 1;
}
static int bvh_r(int first, int count, int *nn){
    int ni = (*nn)++, lc;
    if (decouper_noeud(ni, first, count, &lc)){
        int l = bvh_r(first, lc, nn), r = bvh_r(first + lc, count - lc, nn);
        ND[ni].links[0] = l; ND[ni].links[1] = r;
    }
    return ni;
}
/* Construction parallele : les trois premiers niveaux en serie, puis jusqu a
   8 sous-arbres sur autant de fils. Chaque sous-arbre recoit une plage de
   noeuds reservee (2 x triangles, borne sure : feuilles >= 1 triangle) ; les
   trous entre plages ne sont jamais references. */
typedef struct { int first, count, base; int32_t *lien; } tache_t;
static tache_t TACHES[8]; static int NTACHES;
enum { PROF_PAR = 3, MIN_PAR = 512 };
static int haut(int first, int count, int prof, int *nn){
    int ni = (*nn)++, lc;
    if (!decouper_noeud(ni, first, count, &lc)) return ni;
    int f[2] = { first, first + lc }, c[2] = { lc, count - lc };
    for (int k = 0; k < 2; k++){
        if (prof + 1 == PROF_PAR && c[k] >= MIN_PAR && NTACHES < 8){
            tache_t *t = &TACHES[NTACHES++]; t->first = f[k]; t->count = c[k]; t->lien = &ND[ni].links[k];
        } else if (prof + 1 >= PROF_PAR) ND[ni].links[k] = bvh_r(f[k], c[k], nn);
        else ND[ni].links[k] = haut(f[k], c[k], prof + 1, nn);
    }
    return ni;
}
FIL_FN(fil_bvh, p){ tache_t *t = p; int nn = t->base; bvh_r(t->first, t->count, &nn); return 0; }
static void bvh(int count){
    int nn = 0; NTACHES = 0;
    haut(0, count, 0, &nn);
    for (int i = 0; i < NTACHES; i++){ TACHES[i].base = nn; *TACHES[i].lien = nn; nn += 2 * TACHES[i].count; }
    fil_t h[8]; int nh = 0;
    for (int i = 1; i < NTACHES; i++){ if (fil_creer(&h[nh], fil_bvh, &TACHES[i])) nh++; else fil_bvh(&TACHES[i]); }
    if (NTACHES) fil_bvh(&TACHES[0]);
    for (int i = 0; i < nh; i++) fil_joindre(h[i]);
    NN = nn;
}

static void minuteur(void){
    if (!MINUT) return;
    for (int i = 0; i < 3; i++){
        if (!QATT[i]) continue;
        GLint pret = 0; p_glGetQueryObjectiv(Q[i], GL_QUERY_RESULT_AVAILABLE, &pret);
        if (!pret) continue;
        unsigned long long ns = 0; p_glGetQueryObjectui64v(Q[i], GL_QUERY_RESULT, &ns);
        DERNIER_MS = ns / 1e6; FRAIS = 1; QATT[i] = 0;
    }
}
double vr_rt_ms(int *frais){ if (frais){ *frais = FRAIS; FRAIS = 0; } return DERNIER_MS; }
void vr_rt_textures(unsigned *m, unsigned *a){ *m = TEXM; *a = TEXA; }

static GLuint image_rt(GLenum fmt){
    GLuint x; glGenTextures(1, &x); glBindTexture(GL_TEXTURE_2D, x);
    p_glTexStorage2D(GL_TEXTURE_2D, 1, fmt, TW, TH);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return x;
}
/* partie CPU : conversion et BVH (sans appel OpenGL : peut chevaucher le
   travail des autres fils) */
void vr_rt_preparer(const vr_rt_tri *t, int nt)
{
    if (!PROG) return;
    if (nt > CAPT){
        CAPT = nt + nt / 2;
        TR = realloc(TR, (size_t)CAPT * sizeof *TR); PERM = realloc(PERM, (size_t)CAPT * sizeof *PERM);
        IDX = realloc(IDX, (size_t)CAPT * sizeof *IDX); ND = realloc(ND, ((size_t)CAPT * 2 + 64) * sizeof *ND);
        CT = realloc(CT, (size_t)CAPT * 3 * sizeof *CT);
        BB = realloc(BB, (size_t)CAPT * 6 * sizeof *BB);
    }
    NT = 0;
    for (int i = 0; i < nt; i++){
        const vr_rt_tri *s = &t[i]; GTri *g = &TR[NT];
        /* faces de dos : ecartees (mesure : la moitie de la scene pour
           presque aucune ombre en plus -- un rayon qui traverse un objet
           ferme touche aussi une face tournee vers la camera) */
        if (s->drap & VR_RT_CACHE) continue;
        for (int a = 0; a < 3; a++){
            g->p0[a] = s->p[0][a]; g->e1[a] = s->p[1][a] - s->p[0][a]; g->e2[a] = s->p[2][a] - s->p[0][a];
        }
        float nx = g->e1[1]*g->e2[2] - g->e1[2]*g->e2[1], ny = g->e1[2]*g->e2[0] - g->e1[0]*g->e2[2];
        float nz = g->e1[0]*g->e2[1] - g->e1[1]*g->e2[0], nl = sqrtf(nx*nx + ny*ny + nz*nz);
        if (!(nl > 0)) continue;
        g->n[0] = nx/nl; g->n[1] = ny/nl; g->n[2] = nz/nl; g->n[3] = (float)s->rang;
        g->p0[3] = g->e1[3] = g->e2[3] = 0;
        g->lum[0] = s->lum[0]; g->lum[1] = s->lum[1]; g->lum[2] = s->lum[2]; g->lum[3] = s->amb;
        g->col[0] = s->r5; g->col[1] = s->g5; g->col[2] = s->b5; g->col[3] = s->drap;
        NT++;
    }
    double t0 = rt_ms_maintenant();
    NN = 0;
    if (NT){
        for (int i = 0; i < NT; i++){
            IDX[i] = i;
            for (int a = 0; a < 3; a++){
                const GTri *g = &TR[i];
                float v0 = g->p0[a], v1 = v0 + g->e1[a], v2 = v0 + g->e2[a];
                CT[i*3+a] = (v0 + v1 + v2) / 3.0f;
                BB[i*6+a] = fminf(v0, fminf(v1, v2)); BB[i*6+3+a] = fmaxf(v0, fmaxf(v1, v2));
            }
        }
        bvh(NT);
        for (int i = 0; i < NT; i++) PERM[i] = TR[IDX[i]];
        memcpy(TR, PERM, (size_t)NT * sizeof *TR);
    }
    vr_rt_bvh_ms = rt_ms_maintenant() - t0;
    vr_rt_ntri = NT; vr_rt_nnoeuds = NN;
}
/* la meme chose sur un fil : l appelant soumet la trame a OpenGL pendant ce
   temps, et attend avant vr_rt_tracer */
static const vr_rt_tri *P_T; static int P_N; static fil_t P_FIL; static int P_VIVANT;
FIL_FN(fil_preparer, p){ (void)p; vr_rt_preparer(P_T, P_N); return 0; }
void vr_rt_preparer_lancer(const vr_rt_tri *t, int nt)
{
    vr_rt_preparer_attendre();
    P_T = t; P_N = nt;
    P_VIVANT = fil_creer(&P_FIL, fil_preparer, 0);
    if (!P_VIVANT) vr_rt_preparer(t, nt);
}
void vr_rt_preparer_attendre(void)
{
    if (P_VIVANT){ fil_joindre(P_FIL); P_VIVANT = 0; }
}
int vr_rt_tracer(const vr_rt_lot *L, unsigned rampe, unsigned g0, unsigned g1, unsigned g2, int w, int h)
{
    vr_rt_preparer_attendre();
    if (!PROG || !L || w <= 0 || h <= 0) return 0;
    if (fabsf(L->zoomx) < 1e-6f || fabsf(L->zoomy) < 1e-6f) return 0;
    while (glGetError() != GL_NO_ERROR) { }
    if (w != TW || h != TH){
        if (TEXM){ glDeleteTextures(1, &TEXM); glDeleteTextures(1, &TEXA); glDeleteTextures(1, &TEXV); }
        TW = w; TH = h;
        TEXM = image_rt(GL_RGBA8); TEXA = image_rt(GL_RGBA8); TEXV = image_rt(GL_RGBA16F);
    }

    p_glBindBuffer(GL_SHADER_STORAGE_BUFFER, SSBO_T);
    p_glBufferData(GL_SHADER_STORAGE_BUFFER, (GLsip)(sizeof(GTri) * (size_t)(NT ? NT : 1)), TR, GL_DYNAMIC_DRAW);
    p_glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, SSBO_T);
    p_glBindBuffer(GL_SHADER_STORAGE_BUFFER, SSBO_N);
    p_glBufferData(GL_SHADER_STORAGE_BUFFER, (GLsip)(sizeof(GNode) * (size_t)(NN ? NN : 1)), ND, GL_DYNAMIC_DRAW);
    p_glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 2, SSBO_N);

    int slot = QSLOT; minuteur();
    if (MINUT && !QATT[slot]){ p_glBeginQuery(GL_TIME_ELAPSED, Q[slot]); QATT[slot] = 1; } else slot = -1;
    p_glUseProgram(PROG);
    p_glUniform1i(U_NN, NN); p_glUniform1i(U_SPP, vr_rt_spp); p_glUniform1i(U_QUAL, vr_rt_qualite);
    p_glUniform1i(U_W, w); p_glUniform1i(U_H, h);
    p_glUniform1f(U_XC, L->xc); p_glUniform1f(U_YC, L->yc); p_glUniform1f(U_ZX, L->zoomx); p_glUniform1f(U_ZY, L->zoomy);
    p_glUniform1f(U_VX, L->viewx); p_glUniform1f(U_VY, L->viewy);
    p_glUniform4f(U_FEN, L->x1, L->x2, L->y1, L->y2);
    /* la formule du materiel eclaire une face quand n . lumiere < 0 avec n
       tourne vers l exterieur (mesure sur la scene : correlation 0,79) ; la
       direction VERS la source est donc l oppose du vecteur du jeu */
    float lx = -L->lx, ly = -L->ly, lz = -L->lz, ll = sqrtf(lx*lx + ly*ly + lz*lz);
    if (ll < 1e-6f){ lx = 0.3f; ly = 0.9f; lz = 0.3f; ll = sqrtf(0.99f); }
    p_glUniform3f(U_LIGHT, lx/ll, ly/ll, lz/ll);
    p_glUniform4f(U_REG, vr_rt_ombre, vr_rt_ao, vr_rt_reflet, vr_rt_portee);
    p_glActiveTexture(GL_TEXTURE0 + 2); glBindTexture(GL_TEXTURE_2D, rampe); p_glUniform1i(U_RAMPE, 2);
    p_glActiveTexture(GL_TEXTURE0 + 3); glBindTexture(GL_TEXTURE_2D, g0); p_glUniform1i(U_G0, 3);
    p_glActiveTexture(GL_TEXTURE0 + 4); glBindTexture(GL_TEXTURE_2D, g1); p_glUniform1i(U_G1, 4);
    p_glActiveTexture(GL_TEXTURE0 + 5); glBindTexture(GL_TEXTURE_2D, g2); p_glUniform1i(U_G2, 5);
    p_glBindImageTexture(0, TEXV, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA16F);
    p_glBindImageTexture(1, TEXA, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA8);
    p_glDispatchCompute((GLuint)(w + 7) / 8, (GLuint)(h + 7) / 8, 1);
    p_glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_TEXTURE_FETCH_BARRIER_BIT);
    /* seconde passe : filtre et M */
    p_glUseProgram(PROG2);
    p_glUniform1i(U2_W, w); p_glUniform1i(U2_H, h);
    p_glUniform1f(U2_XC, L->xc); p_glUniform1f(U2_YC, L->yc); p_glUniform1f(U2_ZX, L->zoomx); p_glUniform1f(U2_ZY, L->zoomy);
    p_glUniform1f(U2_VX, L->viewx); p_glUniform1f(U2_VY, L->viewy);
    p_glUniform4f(U2_REG, vr_rt_ombre, vr_rt_ao, vr_rt_reflet, vr_rt_portee);
    p_glActiveTexture(GL_TEXTURE0 + 6); glBindTexture(GL_TEXTURE_2D, TEXV); p_glUniform1i(U2_V, 6);
    p_glUniform1i(U2_G0, 3); p_glUniform1i(U2_G1, 4); p_glUniform1i(U2_G2, 5);
    p_glBindImageTexture(0, TEXM, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA8);
    p_glDispatchCompute((GLuint)(w + 7) / 8, (GLuint)(h + 7) / 8, 1);
    p_glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_TEXTURE_FETCH_BARRIER_BIT);
    if (slot >= 0){ p_glEndQuery(GL_TIME_ELAPSED); QSLOT = (QSLOT + 1) % 3; }
    p_glActiveTexture(GL_TEXTURE0);
    return glGetError() == GL_NO_ERROR;
}
