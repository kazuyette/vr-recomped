/* remaster par lancer de rayons (nuanceur de calcul OpenGL 4.3) */
#ifndef VR_RT_H
#define VR_RT_H
#include "vr.h"
extern int vr_rt_spp, vr_rt_qualite;             /* 1..4 rayons/pixel ; 0 ombres, 1 +reflets, 2 +occlusion */
extern int vr_rt_ntri, vr_rt_nnoeuds; extern double vr_rt_bvh_ms;   /* derniere image */
extern float vr_rt_ombre, vr_rt_ao, vr_rt_reflet, vr_rt_portee;
int      vr_rt_init(char *err, int n);            /* contexte GL courant ; 0 = refuse, err dit pourquoi */
/* tampon G : g0 RGBA32F (plan : normale vers la camera, n.p), g1 RGBA8
   (couleur eclairee ; alpha 1 = a nuancer, 0,5 = pleine luminance, 0 = rien),
   g2 RGBA8 (couleur a la luminance ambiante) ; w x h = taille du tampon */
void     vr_rt_preparer(const vr_rt_tri *t, int nt);   /* CPU : BVH (sans OpenGL) */
void     vr_rt_preparer_lancer(const vr_rt_tri *t, int nt);   /* idem sur un fil */
void     vr_rt_preparer_attendre(void);               /* (vr_rt_tracer attend aussi) */
int      vr_rt_tracer(const vr_rt_lot *lot, unsigned tex_rampe,
                      unsigned g0, unsigned g1, unsigned g2, int w, int h);
void     vr_rt_textures(unsigned *m, unsigned *a);   /* image finale = trame * M + A */
double   vr_rt_ms(int *frais);                    /* temps GPU mesure (2 images de retard) */
#endif
