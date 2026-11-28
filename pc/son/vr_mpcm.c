/* Virtua Racing, recompile pour PC : les deux MultiPCM (Sega 315-5560, Yamaha
 * YMW-258-F) de la carte son.
 *
 * Transcription en C du code de MAME (src/devices/sound/gew.cpp et
 * multipcm.cpp, Miguel Angel Horna "ElSemi" et R. Belmont, licence BSD-3) :
 * memes tables, memes enveloppes, meme interpolation. 28 voix, horloge
 * 10 MHz / 224 = 44 642,857 Hz. */
#include "vr_mpcm.h"
#include <math.h>
#include <string.h>
#include <stdlib.h>

#define TL_SHIFT 12
#define EG_SHIFT 16
#define LFO_SHIFT 8
enum { ATTACK, DECAY1, DECAY2, RELEASE };

static const double BASE_TIMES[64] = {
    0, 0, 0, 0, 6222.95, 4978.37, 4148.66, 3556.01, 3111.47, 2489.21, 2074.33, 1778.00,
    1555.74, 1244.63, 1037.19, 889.02, 777.87, 622.31, 518.59, 444.54, 388.93, 311.16, 259.32, 222.27,
    194.47, 155.60, 129.66, 111.16, 97.23, 77.82, 64.85, 55.60, 48.62, 38.91, 32.43, 27.80,
    24.31, 19.46, 16.24, 13.92, 12.15, 9.75, 8.12, 6.98, 6.08, 4.90, 4.08, 3.49,
    3.04, 2.49, 2.13, 1.90, 1.72, 1.41, 1.18, 1.04, 0.91, 0.73, 0.59, 0.50, 0.45, 0.45, 0.45, 0.45 };
static const float LFO_FREQ[8] = { 0.168f, 2.019f, 3.196f, 4.206f, 5.215f, 5.888f, 6.224f, 7.066f };
static const float PHASE_SCALE_LIMIT[8] = { 0.0f, 3.378f, 5.065f, 6.750f, 10.114f, 20.170f, 40.180f, 79.307f };
static const float AMPLITUDE_SCALE_LIMIT[8] = { 0.0f, 0.4f, 0.8f, 1.5f, 3.0f, 6.0f, 12.0f, 24.0f };
static const int32_t VALUE_TO_CHANNEL[32] = {
    0, 1, 2, 3, 4, 5, 6, -1, 7, 8, 9, 10, 11, 12, 13, -1,
    14, 15, 16, 17, 18, 19, 20, -1, 21, 22, 23, 24, 25, 26, 27, -1 };

/* tables communes aux deux puces (meme horloge) */
static float RATE;
static uint32_t ATTACK_STEP[0x40], DECAY_RELEASE_STEP[0x40], FREQ_STEP[0x400];
static int32_t LEFT_PAN[0x800], RIGHT_PAN[0x800], LIN_TO_EXP[0x400], TL_STEPS[2];
static int32_t PITCH_TABLE[256], AMPLITUDE_TABLE[256], PITCH_SCALE[8][256], AMPLITUDE_SCALE[8][256];
static int tables_pretes;

static uint32_t value_to_fixed(uint32_t bits, float value){ return (uint32_t)((float)(1 << bits) * value); }

static void tables(void){
    if (tables_pretes) return;
    tables_pretes = 1;
    RATE = 10000000.0f / 224.0f;
    for (int level = 0; level < 0x80; ++level){
        float vol_db = (float)level * (-24.0f) / 64.0f;
        float total_level = powf(10.0f, vol_db / 20.0f) / 4.0f;
        for (int pan = 0; pan < 0x10; ++pan){
            float pl, pr;
            if (pan == 0x8){ pl = 0.0f; pr = 0.0f; }
            else if (pan == 0x0){ pl = 1.0f; pr = 1.0f; }
            else if (pan & 0x8){
                pl = 1.0f; int inv = 0x10 - pan;
                float db = (float)inv * (-12.0f) / 4.0f;
                pr = (float)pow(10.0f, db / 20.0f);
                if ((inv & 0x7) == 7) pr = 0.0f;
            } else {
                pr = 1.0f;
                float db = (float)pan * (-12.0f) / 4.0f;
                pl = (float)pow(10.0f, db / 20.0f);
                if ((pan & 0x7) == 7) pl = 0.0f;
            }
            LEFT_PAN[(pan << 7) | level]  = (int32_t)value_to_fixed(TL_SHIFT, pl * total_level);
            RIGHT_PAN[(pan << 7) | level] = (int32_t)value_to_fixed(TL_SHIFT, pr * total_level);
        }
    }
    for (int i = 0; i < 0x400; ++i){
        float fcent = RATE * (1024.0f + (float)i) / 1024.0f;
        FREQ_STEP[i] = value_to_fixed(TL_SHIFT, fcent);
    }
    for (int i = 4; i < 0x40; ++i){
        ATTACK_STEP[i] = (uint32_t)((float)(0x400 << EG_SHIFT) / (float)(BASE_TIMES[i] * 44100.0 / 1000.0));
        DECAY_RELEASE_STEP[i] = (uint32_t)((float)(0x400 << EG_SHIFT) / (float)(BASE_TIMES[i] * 14.32833 * 44100.0 / 1000.0));
    }
    ATTACK_STEP[0] = ATTACK_STEP[1] = ATTACK_STEP[2] = ATTACK_STEP[3] = 0;
    ATTACK_STEP[0x3f] = 0x400 << EG_SHIFT;
    DECAY_RELEASE_STEP[0] = DECAY_RELEASE_STEP[1] = DECAY_RELEASE_STEP[2] = DECAY_RELEASE_STEP[3] = 0;
    TL_STEPS[0] = (int32_t)(-(float)(0x80 << TL_SHIFT) / (78.2f * 44100.0f / 1000.0f));
    TL_STEPS[1] = (int32_t)((float)(0x80 << TL_SHIFT) / (78.2f * 2 * 44100.0f / 1000.0f));
    for (int i = 0; i < 0x400; ++i){
        float db = -(96.0f - (96.0f * (float)i / (float)0x400));
        LIN_TO_EXP[i] = (int32_t)value_to_fixed(TL_SHIFT, powf(10.0f, db / 20.0f));
    }
    for (int i = 0; i < 256; ++i){
        if (i < 64) PITCH_TABLE[i] = i * 2 + 128;
        else if (i < 128) PITCH_TABLE[i] = 383 - i * 2;
        else if (i < 192) PITCH_TABLE[i] = 384 - i * 2;
        else PITCH_TABLE[i] = i * 2 - 383;
        AMPLITUDE_TABLE[i] = (i < 128) ? 255 - (i * 2) : (i * 2) - 256;
    }
    for (int t = 0; t < 8; ++t){
        float limit = PHASE_SCALE_LIMIT[t];
        for (int i = -128; i < 128; ++i){
            float value = (limit * (float)i) / 128.0f;
            PITCH_SCALE[t][i + 128] = (int32_t)value_to_fixed(LFO_SHIFT, powf(2.0f, value / 1200.0f));
        }
        limit = -AMPLITUDE_SCALE_LIMIT[t];
        for (int i = 0; i < 256; ++i){
            float value = (limit * (float)i) / 256.0f;
            AMPLITUDE_SCALE[t][i] = (int32_t)value_to_fixed(LFO_SHIFT, powf(10.0f, value / 20.0f));
        }
    }
}

static uint8_t lire_octet(const vr_mpcm *m, uint32_t a){
    a &= 0x3FFFFF;
    if (a < 0x100000) return a < m->taille ? m->rom[a] : 0;
    if (a < 0x200000){
        uint32_t b = (uint32_t)m->banque * 0x100000u + (a - 0x100000u);
        return b < m->taille ? m->rom[b] : 0;
    }
    return 0;        /* au-dela : non cable (mpcm_map s arrete a 1FFFFF) */
}

static void lfo_compute_step(vr_mpcm_lfo *lfo, uint32_t freq, uint32_t scale, int ampl){
    float step = (float)LFO_FREQ[freq] * 256.0f / RATE;
    lfo->phase_step = (uint32_t)((float)(1 << LFO_SHIFT) * step);
    lfo->table = ampl ? AMPLITUDE_TABLE : PITCH_TABLE;
    lfo->scale = ampl ? AMPLITUDE_SCALE[scale] : PITCH_SCALE[scale];
}
static int32_t lfo_step(vr_mpcm_lfo *lfo){
    lfo->phase = (uint16_t)(lfo->phase + lfo->phase_step);
    int32_t p = lfo->table[(lfo->phase >> LFO_SHIFT) & 0xff];
    p = lfo->scale[p];
    return p << (TL_SHIFT - LFO_SHIFT);
}
static uint32_t get_rate(const uint32_t *steps, int32_t rate, uint32_t val){
    if (val == 0) return steps[0];
    if (val == 0xf) return steps[0x3f];
    int r = 4 * (int)val + rate; if (r < 0) r = 0; if (r > 0x3f) r = 0x3f;
    return steps[r];
}
static void envelope_calc(vr_mpcm_voix *s){
    int32_t octave = s->octave;
    if (octave & 8) octave -= 16;
    int32_t rate = (s->ks != 0xf) ? (octave + s->ks) * 2 + ((s->pitch >> 9) & 1) : 0;
    s->eg_attack  = (int32_t)get_rate(ATTACK_STEP, rate, s->ar);
    s->eg_decay1  = (int32_t)get_rate(DECAY_RELEASE_STEP, rate, s->d1r);
    s->eg_decay2  = (int32_t)get_rate(DECAY_RELEASE_STEP, rate, s->d2r);
    s->eg_release = (int32_t)get_rate(DECAY_RELEASE_STEP, rate, s->rr);
    s->eg_level   = 0xf - s->dl;
}
static int32_t envelope_update(vr_mpcm_voix *s){
    switch (s->eg_state){
    case ATTACK:
        s->eg_volume += (int32_t)(((int64_t)((0x817 << (EG_SHIFT - 1)) - s->eg_volume) * s->eg_attack) >> 24);
        if (s->eg_volume >= (0x3ff << EG_SHIFT)){
            s->eg_state = DECAY1;
            if (s->eg_decay1 >= (0x400 << EG_SHIFT)) s->eg_state = DECAY2;
            s->eg_volume = 0x3ff << EG_SHIFT;
        }
        break;
    case DECAY1:
        s->eg_volume -= s->eg_decay1;
        if (s->eg_volume <= 0) s->eg_volume = 0;
        if (s->eg_volume >> (EG_SHIFT + 6) <= s->eg_level) s->eg_state = DECAY2;
        break;
    case DECAY2:
        s->eg_volume -= s->eg_decay2;
        if (s->eg_volume <= 0) s->eg_volume = 0;
        break;
    case RELEASE:
        s->eg_volume -= s->eg_release;
        if (s->eg_volume <= 0){ s->eg_volume = 0; s->playing = 0; }
        break;
    default: return 1 << TL_SHIFT;
    }
    return LIN_TO_EXP[s->eg_volume >> EG_SHIFT];
}
static void update_step(vr_mpcm_voix *s){
    uint8_t oct = (uint8_t)((s->octave - 1) & 0xf);
    uint32_t pitch = FREQ_STEP[s->pitch];
    if (oct & 0x8) pitch >>= (16 - oct); else pitch <<= oct;
    s->step = (uint32_t)((float)pitch / RATE);
}
static void retrigger(vr_mpcm_voix *s){
    s->offset = 0; s->prev = 0;
    s->total_level = s->dest_total_level << TL_SHIFT;
    envelope_calc(s);
    s->eg_state = ATTACK;
    s->eg_volume = (0x3ff - 0x2a0) << EG_SHIFT;
}
static void init_sample(vr_mpcm *m, vr_mpcm_voix *s, uint32_t index){
    uint32_t a = index * 12;
    s->start = ((uint32_t)lire_octet(m, a) << 16) | ((uint32_t)lire_octet(m, a + 1) << 8) | lire_octet(m, a + 2);
    s->format = (uint8_t)((s->start >> 20) & 0xfe);
    s->start &= 0x3fffff;
    s->loop = ((uint32_t)lire_octet(m, a + 3) << 8) | lire_octet(m, a + 4);
    s->end = 0x10000 - (((uint32_t)lire_octet(m, a + 5) << 8) | lire_octet(m, a + 6));
    s->ar  = (lire_octet(m, a + 8) >> 4) & 0xf;
    s->d1r = lire_octet(m, a + 8) & 0xf;
    s->d2r = lire_octet(m, a + 9) & 0xf;
    s->dl  = (lire_octet(m, a + 9) >> 4) & 0xf;
    s->rr  = lire_octet(m, a + 10) & 0xf;
    s->ks  = (lire_octet(m, a + 10) >> 4) & 0xf;
    s->lfo_vib_reg = lire_octet(m, a + 7);
    s->lfo_amp_reg = lire_octet(m, a + 11) & 0xf;
}
static void write_slot(vr_mpcm *m, vr_mpcm_voix *s, int reg, uint8_t data){
    s->regs[reg] = data;
    switch (reg){
    case 0: s->pan = (data >> 4) & 0xf; break;
    case 1:
        init_sample(m, s, s->regs[1] | ((s->regs[2] & 1) << 8));
        s->regs[7] = (uint8_t)((s->ar << 4) | s->d1r);
        s->regs[8] = (uint8_t)((s->dl << 4) | s->d2r);
        s->regs[9] = (uint8_t)((s->ks << 4) | s->rr);
        write_slot(m, s, 6, s->lfo_vib_reg);
        write_slot(m, s, 10, s->lfo_amp_reg);
        if (s->playing) retrigger(s);
        break;
    case 2: case 3:
        s->octave = s->regs[3] >> 4;
        s->pitch = (uint16_t)(((s->regs[3] & 0xf) << 6) | (s->regs[2] >> 2));
        update_step(s);
        break;
    case 4:
        if (data & 0x80){ s->playing = 1; retrigger(s); }
        else if (s->playing){
            if (s->rr != 0xf) s->eg_state = RELEASE; else s->playing = 0;
        }
        break;
    case 5:
        s->dest_total_level = (data >> 1) & 0x7f;
        if (!(data & 1)){
            if ((s->total_level >> TL_SHIFT) > s->dest_total_level) s->total_level_step = TL_STEPS[0];
            else s->total_level_step = TL_STEPS[1];
        } else s->total_level = s->dest_total_level << TL_SHIFT;
        break;
    case 6: case 10:
        s->lfo_freq = (s->regs[6] >> 3) & 7;
        s->vibrato = s->regs[6] & 7;
        s->tremolo = s->regs[10] & 7;
        if (data){
            lfo_compute_step(&s->pitch_lfo, s->lfo_freq, s->vibrato, 0);
            lfo_compute_step(&s->amp_lfo, s->lfo_freq, s->tremolo, 1);
        }
        break;
    case 7: case 8: case 9:
        s->ar = s->regs[7] >> 4; s->d1r = s->regs[7] & 0xf;
        s->dl = s->regs[8] >> 4; s->d2r = s->regs[8] & 0xf;
        s->ks = s->regs[9] >> 4; s->rr = s->regs[9] & 0xf;
        envelope_calc(s);
        break;
    }
}

void vr_mpcm_init(vr_mpcm *m, const uint8_t *rom, uint32_t taille){
    tables();
    memset(m, 0, sizeof *m);
    m->rom = rom; m->taille = taille;
}
void vr_mpcm_ecrire(vr_mpcm *m, unsigned offset, uint8_t data){
    switch (offset){
    case 0: if (m->adresse < 11 && m->voix_cour >= 0) write_slot(m, &m->voix[m->voix_cour], m->adresse, data); break;
    case 1: m->voix_cour = VALUE_TO_CHANNEL[data & 0x1f]; break;
    case 2: m->adresse = data; break;
    }
}
void vr_mpcm_banque(vr_mpcm *m, int b){ m->banque = b & 3; }

void vr_mpcm_echantillon(vr_mpcm *m, int32_t *gauche, int32_t *droite){
    int32_t smpl = 0, smpr = 0;
    for (int sl = 0; sl < 28; ++sl){
        vr_mpcm_voix *s = &m->voix[sl];
        if (!s->playing) continue;
        uint32_t vol = (s->total_level >> TL_SHIFT) | (s->pan << 7);
        uint32_t spos = s->offset >> TL_SHIFT;
        uint32_t step = s->step;
        int32_t csample;
        int32_t fpart = (int32_t)(s->offset & ((1 << TL_SHIFT) - 1));
        if (s->format & 4){
            uint32_t adr = s->start + (spos >> 1) * 3;
            if (!(spos & 1)) csample = (int16_t)((lire_octet(m, adr) << 8) | ((lire_octet(m, adr + 1) & 0xf) << 4));
            else csample = (int16_t)((lire_octet(m, adr + 2) << 8) | (lire_octet(m, adr + 1) & 0xf0));
        } else csample = (int16_t)(lire_octet(m, s->start + spos) << 8);
        int32_t sample = (csample * fpart + s->prev * ((1 << TL_SHIFT) - fpart)) >> TL_SHIFT;
        if (s->vibrato){ step = step * (uint32_t)lfo_step(&s->pitch_lfo); step >>= TL_SHIFT; }
        s->offset += step;
        if (spos ^ (s->offset >> TL_SHIFT)) s->prev = csample;
        if (s->offset >= (s->end << TL_SHIFT)) s->offset -= (s->end - s->loop) << TL_SHIFT;
        if ((s->total_level >> TL_SHIFT) != s->dest_total_level) s->total_level += (uint32_t)s->total_level_step;
        if (s->tremolo){ sample = sample * lfo_step(&s->amp_lfo); sample >>= TL_SHIFT; }
        sample = (sample * envelope_update(s)) >> 10;
        smpl += (LEFT_PAN[vol] * sample) >> TL_SHIFT;
        smpr += (RIGHT_PAN[vol] * sample) >> TL_SHIFT;
    }
    *gauche = smpl; *droite = smpr;
}
