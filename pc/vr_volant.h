/* Volant a retour de force (DirectInput 8) : lecture et effets.
   Seuls les peripheriques de type VOLANT (DI8DEVTYPE_DRIVING) sont pris :
   une manette, meme vibrante, reste a XInput. */
#ifndef VR_VOLANT_H
#define VR_VOLANT_H
#include <windows.h>
#include <stdint.h>
#define VV_AXES 8          /* X Y Z Rx Ry Rz Slider0 Slider1 */
typedef struct {
    int   present;
    char  nom[128];
    float volant;              /* -1 .. +1 (axe X) */
    float axe[VV_AXES];        /* 0 .. 1 : ecart a la position de repos (pedales) */
    uint32_t boutons;          /* 32 premiers boutons */
    int   ffb;                 /* retour de force disponible */
} vr_volant_etat;
extern vr_volant_etat vr_volant;
int  vr_volant_init(HWND fen);            /* 1 si un volant est trouve */
void vr_volant_lire(void);                /* met a jour vr_volant */
/* ordre de la carte de conduite du jeu (1X..6X), course en cours ?, gain 0..1 */
void vr_volant_ffb(uint8_t cmd, int course, float gain, int inverse);
void vr_volant_fin(void);
extern const char *const VV_NOMS_AXES[VV_AXES];
#endif
