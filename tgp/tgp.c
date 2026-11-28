/* Interprete du MB86233. Voir tgp.h. */
#include "tgp.h"
#include <string.h>
#include <math.h>
#include <stdio.h>
#ifdef VR_JEU_EXTERNE
/* the decoded microprogram is not in the executable: pc/vr_jeu.c compiles it with the game code */
extern const ins_t *vr_tgp_prog;
#define PROG vr_tgp_prog
#else
#include "tgp_prog.h"
#endif

void (*tgp_trace_lecture)(tgp_t*, int, uint32_t, uint32_t) = 0;
void (*tgp_trace_ecriture)(tgp_t*, int, uint32_t, uint32_t) = 0;

static inline float  b2f(uint32_t u){ float f; memcpy(&f,&u,4); return f; }
static inline uint32_t f2b(float f){ uint32_t u; memcpy(&u,&f,4); return u; }
static inline int32_t s32(uint32_t u){ return (int32_t)u; }

/* ------------------------------------------------------------ unites cablees */
/* Sinus (model1_m.cpp, copro_sincos_r) : angle = base + n * 0x4000 pour les
   ports 0x20..0x23 ; index = 14 bits bas, replie par le bit 0x4000, signe par
   le bit 0x8000. Transcription exacte (l angle droit lit TAB[0x3FFF]). */
static uint32_t u_sincos(const tgp_t *t, uint32_t base, unsigned n){
    uint32_t ang = base + n * 0x4000u;
    uint32_t index = ang & 0x3FFFu;
    if (ang & 0x4000u) { int v = 0x4000 - (int)index; index = (uint32_t)(v < 0x3FFF ? v : 0x3FFF); }
    uint32_t r = t->TAB[index];
    if (ang & 0x8000u) r ^= 0x80000000u;
    return r;
}

/* Graine de reciproque : paires (-1/m2, 2/m) en 0x8000, index = 13 bits de
   mantisse, exposant diminue de celui de x, signe de x applique. */
static void u_recip(const tgp_t *t, uint32_t x, uint32_t *r0, uint32_t *r1){
    int e = (int)((x >> 23) & 0xFF) - 127;
    unsigned i = (x & 0x7FFFFF) >> 10;
    uint32_t sg = (x & 0x80000000u);
    uint32_t a = t->TAB[0x8000 + 2*i], b = t->TAB[0x8000 + 2*i + 1];
    #define CAL(v) ((((v) & 0x807FFFFFu) | ((((int)(((v)>>23)&0xFF) - e) & 0xFF) << 23)) ^ sg)
    *r0 = CAL(a); *r1 = CAL(b);
    #undef CAL
}
/* Graine de racine inverse : deux tables selon la parite de l exposant,
   index = 12 bits de mantisse, exposant diminue de ceil(e/2).
   0x2B rend 1,5/racine(x) ; le signe de 0x2A est l inverse de la table. */
static void u_rsqrt(const tgp_t *t, uint32_t x, uint32_t *r0, uint32_t *r1){
    int e = (int)((x >> 23) & 0xFF) - 127;
    unsigned base = (e & 1) ? 0xE000 : 0xC000;
    unsigned i = (x & 0x7FFFFF) >> 11;
    int dec = (e + 1) >> 1;
    uint32_t a = t->TAB[base + 2*i], b = t->TAB[base + 2*i + 1];
    #define CAL(v) (((v) & 0x807FFFFFu) | ((((int)(((v)>>23)&0xFF) - dec) & 0xFF) << 23))
    *r0 = CAL(a) & 0x7FFFFFFFu; *r1 = CAL(b);   /* copro_isqrt_r : signe efface sur le mot pair */
    #undef CAL
}
/* Arc tangente (model1_m.cpp, copro_atan_r) : table en 0x4000 indexee par
   le port 0x27, correction du defaut de table, puis quadrant par les signes
   des ports 0x24, 0x25 et 0x26. Transcription exacte. */
static uint32_t u_atan(const tgp_t *t){
    uint32_t idx = t->PORTS[0x27] & 0xFFFFu;
    if (idx & 0xC000u) idx = 0x3FFF;
    uint32_t result = t->TAB[idx | 0x4000u];
    uint16_t dt = (uint16_t)((result >> 16) + result);
    if (dt & 0x001) { if ((result & 0x00F) == 0x00E) result -= 0x00000001u; else result -= 0x00010000u; }
    if (dt & 0x010) { if ((result & 0x0F0) == 0x0E0) result -= 0x00000010u; else result -= 0x00100000u; }
    if (dt & 0x100) { if ((result & 0xF00) == 0xE00) result -= 0x00000100u; else result -= 0x01000000u; }
    int s0 = (t->PORTS[0x24] & 0x80000000u) != 0;
    int s1 = (t->PORTS[0x25] & 0x80000000u) != 0;
    int s2 = (t->PORTS[0x26] & 0x80000000u) != 0;
    if (s0 ^ s1 ^ s2) result >>= 16;
    if (s2) result += 0x4000;
    if ((s0 && !s2) || (s1 && s2)) result += 0x8000;
    return result & 0xFFFFu;
}

static uint32_t port_lire(tgp_t *t, uint32_t a){
    uint32_t r0, r1;
    if ((a & ~0x18u) == 0x00) return t->RADR[a >> 3];     /* copro_ramadr_r */
    if ((a & ~0x18u) == 0x01) {                            /* copro_ramdata_r */
        uint32_t *p = &t->RADR[a >> 3];
        uint32_t v = t->RAMD[*p & 0x1FFFu];
        *p += (*p & 0x40000u) ? 4u : 1u;
        return v;
    }
    switch (a) {
    case 0x20: case 0x21: case 0x22: case 0x23:
        return u_sincos(t, t->PORTS[0x20], a - 0x20);    /* la base est ecrite en 0x20 */
    case 0x24: case 0x25: case 0x26: case 0x27: return u_atan(t);
    case 0x28: u_recip(t, t->PORTS[0x28], &r0, &r1); return r0;
    case 0x29: u_recip(t, t->PORTS[0x28], &r0, &r1); return r1;
    case 0x2A: u_rsqrt(t, t->PORTS[0x2A], &r0, &r1); return r0;
    case 0x2B: u_rsqrt(t, t->PORTS[0x2A], &r0, &r1); return r1;
    default:
        t->arret = 1; t->raison = "port io non modelise"; return 0;
    }
}

/* ------------------------------------------------------------------ memoire */
static uint32_t lire(tgp_t *t, int esp, uint32_t a){
    uint32_t v;
    a &= 0xFFFF;
    if (esp == TGP_ESP_IO) {
        if (a < 0x100) v = port_lire(t, a);
        else {
            uint32_t idx = (t->PORTS[0x2E] & ~0x7FFFu) | (a & 0x7FFFu);
            v = t->EXT[idx & (t->next_EXT - 1)];          /* copro_data_r : index masque */
        }
    } else if (a == 0x100) {                        /* file venant du V60 */
        if (t->ifin >= t->nfin) { t->bloque = 1; v = 0; }
        else { v = t->fin[t->ifin++]; if (t->bloque_forcer) t->bloque = 1; }
    } else if (a < 0x400) v = t->RAM[a];
    else { t->arret = 1; t->raison = "lecture data hors plage"; v = 0; }
    if (tgp_trace_lecture) tgp_trace_lecture(t, esp, a, v);
    return v;
}
static void ecrire(tgp_t *t, int esp, uint32_t a, uint32_t v){
    a &= 0xFFFF;
    if (tgp_trace_ecriture) tgp_trace_ecriture(t, esp, a, v);
    if (esp == TGP_ESP_IO) {
        if (a < 0x100) {
            t->PORTS[a] = v;
            /* une seule base par unite, quel que soit le port ecrit (model1_m.cpp) */
            if (a >= 0x20 && a <= 0x23) t->PORTS[0x20] = v;
            else if (a == 0x29) t->PORTS[0x28] = v;
            else if (a == 0x2B) t->PORTS[0x2A] = v;
            /* fenetre d ecriture vers la RAM partagee : 0x08 charge l adresse,
               0x09 ecrit et l incremente. C est par la que le TGP rend ses
               resultats au V60 (que celui-ci relit en D20000). */
            /* model1_m.cpp : copro_ramadr_w / copro_ramdata_w */
            if ((a & ~0x18u) == 0x00) t->RADR[a >> 3] = v;
            else if ((a & ~0x18u) == 0x01) {
                uint32_t *p = &t->RADR[a >> 3];
                t->RAMD[*p & 0x1FFFu] = v;
                *p += (*p & 0x40000u) ? 4u : 1u;
            }
        }
    }
    else if (a == 0x400) { if (t->ifout < t->nfout) t->fout[t->ifout++] = v; }
    else if (a < 0x400) t->RAM[a] = v;
    else { t->arret = 1; t->raison = "ecriture data hors plage"; }
}

/* ---------------------------------------------------------------- registres */
static uint32_t *reg_ptr(tgp_t *t, unsigned r){
    switch (r) {
    case 0: return &t->A; case 1: return &t->B; case 2: return &t->D; case 3: return &t->P;
    case 10: return &t->X0; case 11: return &t->X1; case 12: return &t->B0; case 13: return &t->B1;
    case 14: return &t->SFT; case 15: return &t->MASK; case 16: return &t->C0; case 17: return &t->C1;
    case 18: return &t->VSM; case 19: return &t->M; case 20: return &t->SP;
    case 21: return &t->I0; case 22: return &t->I1;
    default: return 0;
    }
}
static uint32_t reg_lire(tgp_t *t, unsigned r){
    uint32_t *p = reg_ptr(t, r);
    if (p) return *p;
    /* moitie haute = exposant (bits 30..23), moitie basse = mantisse */
    if (r >= 4 && r <= 6) { uint32_t v = r==4?t->A:(r==5?t->B:t->D); return (v >> 23) & 0xFF; }
    /* get_mant : mantisse signee sur 24 bits (signe etendu si negatif) */
    if (r >= 7 && r <= 9) { uint32_t v = r==7?t->A:(r==8?t->B:t->D);
        return (v & 0x80000000u) ? (v | 0x7F800000u) : (v & 0x807FFFFFu); }
    if (r == 23) return 0;                      /* rf0 */
    t->arret = 1; t->raison = "registre source inconnu"; return 0;
}
static void reg_ecrire(tgp_t *t, unsigned r, uint32_t v){
    uint32_t *p = reg_ptr(t, r);
    if (p) { *p = (r>=10 && r<=13) ? (v & 0xFFFF) : v; return; }
    if (r >= 4 && r <= 6) {
        uint32_t *q = r==4?&t->A:(r==5?&t->B:&t->D);
        *q = (*q & 0x807FFFFFu) | ((v & 0xFF) << 23); return;
    }
    if (r >= 7 && r <= 9) {
        uint32_t *q = r==7?&t->A:(r==8?&t->B:&t->D);
        /* set_mant : le bit 23 de la valeur devient le signe */
        *q = (*q & 0x7F800000u) | ((v & 0x00800000u) << 8) | (v & 0x7FFFFFu); return;
    }
    if (r == 23) return;                        /* rf0 : sans effet observe */
    t->arret = 1; t->raison = "registre destination inconnu";
}

/* --------------------------------------------------------------- operandes */
static uint32_t adresse(tgp_t *t, const op_t *o){
    switch (o->kind) {
    case 2: return o->off;
    case 3: return (o->off + (o->idx ? t->X1 : t->X0)) & 0xFFFF;
    case 4: {
        uint32_t a = o->idx ? t->X1 : t->X0;
        if (o->base == 1) a += t->B0;
        else if (o->base == 2) a += t->B1;
        return (a + o->off) & 0xFFFF;
    }
    default: return 0;
    }
}
static void post_mod(tgp_t *t, const op_t *o){
    if (o->kind == 4 && o->post) {
        int8_t d = (int8_t)o->post;
        uint32_t *x = o->idx ? &t->X1 : &t->X0;
        *x = (*x + (uint32_t)(int32_t)d) & 0xFFFF;
    }
}
static uint32_t op_lire(tgp_t *t, const op_t *o){
    uint32_t v;
    if (o->kind == 1) return reg_lire(t, o->reg);
    v = lire(t, o->ext ? TGP_ESP_IO : TGP_ESP_DATA, adresse(t, o));
    if (!t->bloque) post_mod(t, o);   /* une lecture bloquee n a aucun effet */
    return v;
}
static void op_ecrire(tgp_t *t, const op_t *o, uint32_t v){
    if (o->kind == 1) { reg_ecrire(t, o->reg, v); return; }
    ecrire(t, o->ext ? TGP_ESP_IO : TGP_ESP_DATA, adresse(t, o), v);
    post_mod(t, o);
}

/* ------------------------------------------------ unite arithmetique */
static void alu(tgp_t *t, unsigned op){
    uint32_t A=t->A, B=t->B, D=t->D, P=t->P;
    int drapeaux = 1;
    switch (op) {
    case 1:  t->P = f2b(b2f(A)*b2f(B)); drapeaux = 0; break;            /* fml  */
    case 2:  t->D = f2b(b2f(D)+b2f(P)); t->P = f2b(b2f(A)*b2f(B)); break; /* fmsd */
    case 3:  t->D = f2b(b2f(D)-b2f(P)); t->P = f2b(b2f(A)*b2f(B)); break; /* fmrd */
    case 4:  t->D = P;                  t->P = f2b(b2f(A)*b2f(B)); break; /* fspd */
    case 5:  t->D = f2b(b2f(D)+b2f(P)); break;                          /* fsmd */
    case 6:  t->D = f2b(b2f(D)-b2f(A)); break;                          /* fsbd */
    case 7:  t->D = f2b(b2f(D)+b2f(A)); break;                          /* fadd */
    case 8:  t->D = D & 0x7FFFFFFFu; break;                             /* fabd */
    case 9:  t->D = f2b(b2f(B)-b2f(A)); break;                          /* d=b-a */
    case 10: t->D = D + A; break;                                       /* addd */
    case 11: t->D = D - A; break;                                       /* subd */
    case 12: t->D = D & A; drapeaux = 0; break;                         /* andd */
    case 13: t->D = D | A; break;                                       /* orad */
    case 14: t->D = D << (t->SFT & 31); break;                          /* lsld */
    case 15: t->D = (uint32_t)(s32(D) >> (t->SFT & 31)); break;         /* asrd */
    case 16: { float f = b2f(D);                                        /* cfxd */
               t->D = (fabsf(f) < 2147483648.0f) ? (uint32_t)(int32_t)f : 0; break; }
    case 17: t->D = f2b((float)s32(D)); break;                          /* cxfd */
    default: t->arret = 1; t->raison = "operation arithmetique non mesuree"; return;
    }
    if (drapeaux) { t->FZ = (t->D == 0); t->FN = (t->D & 0x80000000u) != 0; }
}

static int condition(tgp_t *t, unsigned c){
    switch (c) {
    case 0: return 1;                       /* alw   */
    case 1: return t->FZ;                   /* zrd   */
    case 2: return !t->FZ;                  /* !zrd  */
    case 3: return !t->FN && !t->FZ;        /* ged   */
    case 4: return t->FN;                   /* !ged  */
    case 5: return t->FN || t->FZ;          /* led   */
    case 6: return !(t->FN || t->FZ);       /* !led  */
    case 9: return 0;                       /* !alw  */
    default: t->arret = 1; t->raison = "condition inconnue"; return 0;
    }
}
static void empile(tgp_t *t, uint16_t retour){
    t->PCS[3]=t->PCS[2]; t->PCS[2]=t->PCS[1]; t->PCS[1]=t->PCS[0]; t->PCS[0]=retour & 0x7FF;
}

void tgp_init(tgp_t *t, uint32_t *ext, uint32_t next,
              const uint32_t *tab, uint32_t ntab){
    memset(t, 0, sizeof *t);
    t->EXT = ext; t->next_EXT = next; t->TAB = tab; t->next_TAB = ntab;
    t->R = 1;
}

void tgp_pas(tgp_t *t){
    const ins_t *I = &PROG[t->PC & 0x7FF];
    uint16_t pc = t->PC, suivant = (uint16_t)((pc + 1) & 0x7FF);
    uint32_t v1 = 0, v2 = 0;
    int a_ecrire = 0;
    t->bloque = 0;

    /* 1) lectures : les deux moities d un mot lisent le meme etat d avant */
    if (I->move == 1) { v1 = op_lire(t, &I->src); if (t->bloque) return; a_ecrire = 1; }
    else if (I->move == 2) {
        v1 = op_lire(t, &I->src); if (t->bloque) return;
        v2 = op_lire(t, &I->dst); if (t->bloque) return;
        a_ecrire = 2;
    }
    /* 2) branchements */
    if (I->br) {
        /* boucle materielle : C0 decroit jusqu a 1, le branchement est pris
           tant qu il n y est pas retombe. A traiter AVANT la condition
           generique : zc0 a un effet de bord. */
        if (I->br == 1 && I->cond == 7) {
            if (t->C0 > 1) { t->C0--; suivant = I->cible; }
            t->PC = suivant;
            goto apres_branchement;
        }
        switch (I->br) {
        case 1: if (condition(t, I->cond)) suivant = I->cible; break;
        case 2: if (condition(t, I->cond)) { empile(t, suivant); suivant = I->cible; } break;
        case 3: if (condition(t, I->cond)) {
                    suivant = (uint16_t)(t->PCS[0] & 0x7FF);
                    t->PCS[0]=t->PCS[1]; t->PCS[1]=t->PCS[2]; t->PCS[2]=t->PCS[3];
                } break;
        case 4: suivant = (uint16_t)(t->D & 0x7FF); break;
        case 5: { uint32_t cible = op_lire(t, &I->src);
                  empile(t, suivant); suivant = (uint16_t)(cible & 0x7FF); } break;
        }
    }
apres_branchement:;
    /* 3) operation arithmetique, sur l etat d avant */
    if (I->alu) alu(t, I->alu);
    /* 4) ecritures */
    if (a_ecrire == 1) op_ecrire(t, &I->dst, v1);
    else if (a_ecrire == 2) { t->A = v1; t->B = v2; }
    /* mb86233.cpp : lia/lib/lid et ldi etendent le signe de l immediat de
       24 bits ; lipl ne remplace que les 24 bits bas de P (aucun ldi vers P
       dans le programme). */
    if (I->load) {
        uint32_t im = I->imm & 0xFFFFFFu;
        if (I->load - 1 == 3) t->P = (t->P & 0xFF000000u) | im;
        else reg_ecrire(t, I->load - 1, (im & 0x800000u) ? (im | 0xFF000000u) : im);
    }
    if (I->clrb & 1) t->B = 0;   /* clr0 (mb86233.cpp) */
    if (I->clrb & 2) t->A = 0;
    if (I->clrb & 4) t->D = 0;
    if (I->rep) { t->R = I->rep; t->PC = suivant; return; }
    /* 5) repetition : l instruction se rejoue tant que R > 1 */
    if (t->R > 1) { t->R--; t->PC = pc; return; }
    t->PC = suivant;
}
