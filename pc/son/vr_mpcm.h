/* MultiPCM (Sega 315-5560) : voir vr_mpcm.c */
#ifndef VR_MPCM_H
#define VR_MPCM_H
#include <stdint.h>
typedef struct { uint16_t phase; uint32_t phase_step; const int32_t *table, *scale; } vr_mpcm_lfo;
typedef struct {
    uint8_t  regs[11];
    int      playing;
    uint32_t start, loop, end; uint8_t format;
    uint8_t  ar, d1r, d2r, dl, rr, ks, lfo_vib_reg, lfo_amp_reg;
    uint32_t offset; uint8_t octave; uint16_t pitch; uint32_t step;
    uint32_t pan;
    uint32_t total_level, dest_total_level; int32_t total_level_step;
    int32_t  prev;
    int32_t  eg_volume, eg_state, eg_attack, eg_decay1, eg_decay2, eg_release, eg_level;
    uint8_t  lfo_freq, vibrato, tremolo;
    vr_mpcm_lfo pitch_lfo, amp_lfo;
} vr_mpcm_voix;
typedef struct {
    const uint8_t *rom; uint32_t taille; int banque;
    vr_mpcm_voix voix[28];
    int voix_cour, adresse;
} vr_mpcm;
void vr_mpcm_init(vr_mpcm *m, const uint8_t *rom, uint32_t taille);
void vr_mpcm_ecrire(vr_mpcm *m, unsigned offset, uint8_t data);
void vr_mpcm_banque(vr_mpcm *m, int b);
/* un echantillon a 10 MHz / 224 ; plage ~ +-32768 */
void vr_mpcm_echantillon(vr_mpcm *m, int32_t *gauche, int32_t *droite);
#endif
