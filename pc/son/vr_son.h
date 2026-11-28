/* Carte son Model 1 (Sega 837-8679) : 68000 + 2 MultiPCM + YM3438. */
#ifndef VR_SON_H
#define VR_SON_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#define VR_SON_TAUX 48000                 /* frequence de sortie */
/* balayage Model 1 : 16 MHz / (656 x 424) = 57,524 Hz */
#define VR_TRAME_HZ (16000000.0 / (656.0 * 424.0))
int  vr_son_init(const char *dossier_donnees); /* 0 = ok */
void vr_son_octet(uint8_t v);             /* octet ecrit par le V60 en C40000 */
/* avance la carte d une trame video (1/60 s) et rend le nombre d echantillons
   stereo 16 bits produits dans sortie (VR_SON_TAUX/VR_TRAME_HZ, environ 834, <= 1024) */
int  vr_son_trame(int16_t *sortie);
void vr_son_volume(float v);
#ifdef __cplusplus
}
#endif
#endif
