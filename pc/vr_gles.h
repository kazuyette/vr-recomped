/* Virtua Racing, recompile : rendu OpenGL ES 3 (Android, et essais Linux).
 * Meme chaine que rendu_gl() du frontal Windows : fond + tete en textures,
 * triangles a la luminance interpolee lue dans la rampe de la carte,
 * anticrenelage multi-echantillons, lancer de rayons (ES 3.1) en option. */
#ifndef VR_GLES_H
#define VR_GLES_H
#include <stdint.h>
extern int  vrg_gpu, vrg_aa, vrg_aa_max, vrg_trame, vrg_format, vrg_rt, vrg_rt_ok;
extern char vrg_erreur[1024], vrg_rt_erreur[1024];
extern double vrg_rt_ms;
extern int vrg_interp;                     /* 1 : scene a l instant vrg_T (vr_interp_noter fait par l appelant) */
extern double vrg_T;
extern unsigned vrg_sortie;                /* framebuffer the picture goes to (0 = default) */
int  vrg_init(void);                       /* contexte courant ; 0 = refuse (vrg_erreur) */
int  vrg_format_large(void);
void vrg_zone(int W, int H, int *x, int *y, int *w, int *h);
void vrg_dessiner(int W, int H);           /* dans le tampon par defaut W x H (sans echange) */
#endif
