/* Essai du rendu OpenGL ES sans ecran (Linux, EGL pbuffer, Mesa) :
 *   vr_gles_essai <donnees> <script> <trame> <largeur> <hauteur> <sortie.ppm> [aa] [rayons]
 * Fait tourner le jeu jusqu a <trame> avec le script d entrees, dessine la
 * trame avec vr_gles.c et l ecrit. Sert a comparer au rendu du PC. */
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "vr.h"
#include "vr_rt.h"
#include "vr_gles.h"

static unsigned FIN, NS; static unsigned ST[4096]; static uint8_t SP_[4096], SV[4096];
static int W, H; static const char *SORTIE;
static double t_rendu; static int n_rendu;
static double maintenant(void){ struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }

void vr_frontal_trame(void){
    unsigned tr = vr_trame();
    for (unsigned i = 0; i < NS; i++) if (ST[i] == tr + 1){
        if (SP_[i] == 0xFE) vr_temps_infini = SV[i]; else vr_entrees[SP_[i] >> 1] = SV[i];
    }
    if (tr + 60 >= FIN && tr < FIN){               /* les 60 dernieres : mesure */
        double a = maintenant(); vrg_dessiner(W, H); glFinish(); t_rendu += maintenant() - a; n_rendu++;
    } else if (vr_rendu3d_actif()) vr_rendu_envois(vr_memoire(), vr_liste_affichee());
    if (tr == FIN){
        vrg_dessiner(W, H); glFinish();
        uint8_t *px = malloc((size_t)W * H * 4);
        glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, px);
        printf("glGetError %x, rendu3d %d, liste %d\n", glGetError(), vr_rendu3d_actif(), vr_liste_affichee());
        FILE *f = fopen(SORTIE, "wb");
        fprintf(f, "P6\n%d %d\n255\n", W, H);
        for (int y = H - 1; y >= 0; y--) for (int x = 0; x < W; x++) fwrite(px + ((size_t)y * W + x) * 4, 1, 3, f);
        fclose(f);
        printf("image %s ; %s / %s ; AA %d ; rayons %s (%s) ; rendu %.2f ms en moyenne\n", SORTIE,
               glGetString(GL_VERSION), glGetString(GL_RENDERER), vrg_aa, vrg_rt_ok ? (vrg_rt ? "actifs" : "disponibles") : "indisponibles",
               vrg_rt_ok ? "" : vrg_rt_erreur, n_rendu ? 1000.0 * t_rendu / n_rendu : 0.0);
        exit(0);
    }
}

int main(int argc, char **argv){
    if (argc < 7){ fprintf(stderr, "usage\n"); return 1; }
    const char *dossier = argv[1]; FIN = (unsigned)atoi(argv[3]); W = atoi(argv[4]); H = atoi(argv[5]); SORTIE = argv[6];
    FILE *f = fopen(argv[2], "r"); char l[256]; unsigned t, p, v;
    while (f && fgets(l, sizeof l, f) && NS < 4096) if (l[0] != '#' && sscanf(l, "%u %X %X", &t, &p, &v) == 3){ ST[NS] = t; SP_[NS] = (uint8_t)p; SV[NS] = (uint8_t)v; NS++; }
    if (f) fclose(f);
    EGLDisplay d = eglGetDisplay(EGL_DEFAULT_DISPLAY); eglInitialize(d, 0, 0);
    static const EGLint ca[] = { EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
                                 EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_NONE };
    EGLConfig c; EGLint nc; eglChooseConfig(d, ca, &c, 1, &nc);
    if (nc < 1){ fprintf(stderr, "pas de config EGL\n"); return 2; }
    EGLint sa[] = { EGL_WIDTH, W, EGL_HEIGHT, H, EGL_NONE };
    EGLSurface s = eglCreatePbufferSurface(d, c, sa);
    eglBindAPI(EGL_OPENGL_ES_API);
    EGLint xa[] = { EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 2, EGL_NONE };
    EGLContext x = eglCreateContext(d, c, EGL_NO_CONTEXT, xa);
    if (!x){ xa[3] = 1; x = eglCreateContext(d, c, EGL_NO_CONTEXT, xa); }
    if (!x || !eglMakeCurrent(d, s, s, x)){ fprintf(stderr, "contexte ES refuse\n"); return 3; }
    if (vr_machine_init(dossier) || vr_rendu_init(dossier)){ fprintf(stderr, "donnees\n"); return 4; }
    vr_nvram_active = 0;
    { static char nv[1024]; snprintf(nv, sizeof nv, "%s/nvram_ref.bin", dossier); vr_nvram_fichier = nv; }
    vr_distance = 5;
    if (argc > 7) vrg_aa = atoi(argv[7]);
    if (!vrg_init()){ fprintf(stderr, "vrg_init : %s\n", vrg_erreur); return 5; }
    if (argc > 8) vrg_rt = atoi(argv[8]);
    if (getenv("VRG_LOGICIEL")) vrg_gpu = 0;
    vr_machine_lancer();
    return 0;
}
