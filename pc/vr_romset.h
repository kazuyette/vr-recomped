/* vr_romset.h - Virtua Racing's MAME ROM set (vr.zip) read in place (see vr_romset.c). */
#ifndef VR_ROMSET_H
#define VR_ROMSET_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
int         vr_romset_ouvrir(const char *chemin);          /* 1 = ok; path may be "/proc/self/fd/N" (Android) */
const char *vr_romset_erreur(void);
/* data file `nom` of the donnees/ layout (v60_code.bin, ...) built from the ROM set: malloc'd buffer (the caller
   owns it), size in *taille; NULL if `nom` is not a ROM file or on error (vr_romset_erreur) */
void       *vr_romset_fichier(const char *nom, size_t *taille);
void        vr_romset_fermer(void);
#ifdef __cplusplus
}
#endif
#endif
