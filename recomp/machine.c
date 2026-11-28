/* Modele minimal de la MACHINE plutot que rejeu de son temps.
   Les attentes du jeu (FIFO vide, TGP pret, synchronisation verticale) ne
   dependent pas du code mais du temps reel : les rejouer limite la duree
   d execution. On les MODELISE ici, et on ne rejoue plus que les DONNEES que
   le TGP renvoie -- dont l ordre, lui, est une propriete du code. */
#include "v60hal.h"
#include <stdlib.h>
void srv(const char*, uint32_t, uint32_t);

/* --- file du TGP ---------------------------------------------------- */
static uint32_t *fifo; static unsigned fifo_n, fifo_i;      /* file du TGP, port D80000 */
static uint32_t *tgpr; static unsigned tgpr_n, tgpr_i;      /* resultats du TGP, port D20000 */
/* --- etat machine ---------------------------------------------------- */
static unsigned frame = 0;
static unsigned nlu680 = 0;          /* numero de trame, choisit la banque */
static unsigned flag_reads = 0;     /* lectures consecutives du drapeau */
static unsigned irq_depth = 0, irq_total = 0, irq_i = 0;
static uint32_t irq_handler = 0xFE02BC;
static unsigned poll_seuil = 64;    /* au-dela, l attente est bloquee */
/* le harnais d amorcage rejoue les interruptions au PC exact : il coupe le
   modele par comptage des lectures du drapeau */
void machine_irq_modele(int actif){ poll_seuil = actif ? 64u : 0xFFFFFFFFu; }

void machine_init(uint32_t *vals, unsigned n, unsigned frame0){
    fifo = vals; fifo_n = n; fifo_i = 0; frame = frame0;
}
/* D20000 n est pas un simple drapeau : le jeu y lit aussi des RESULTATS
   (FED5C9/FED5D0). On rejoue donc sa suite de valeurs, en retirant les
   marqueurs d occupation 0xFFFFFFFF -- leur nombre n est qu une duree, et
   notre modele n attend pas. */
void machine_tgp_resultats(uint32_t *vals, unsigned n){ tgpr = vals; tgpr_n = n; tgpr_i = 0; }
unsigned machine_tgp_reste(void){ return tgpr_n - tgpr_i; }
unsigned machine_fifo_reste(void){ return fifo_n - fifo_i; }
unsigned machine_irq(void){ return irq_total; }
void machine_frame_suivante(void){ frame++; irq_i = 0; }

/* --- ports d E/S (instructions in/out) ------------------------------- */
#ifdef AVEC_TGP
/* Le TGP n est plus rejoue : il tourne. Le V60 le nourrit par des ecritures en
   D80010, relit la geometrie en D80000, et ses resultats en D20000 -- ces
   derniers passent par la RAM partagee, pas par une file. */
uint32_t pont_lire_fifo(void); uint32_t pont_lire_resultat(void);
void pont_pousser(uint32_t); void pont_armer(void);
void pont_adr_ecrire(uint32_t, int, int); void pont_ram_ecrire(uint32_t);
extern void (*machine_crochet_ecriture)(uint32_t, uint32_t, int);
void v60_ecriture(uint32_t a, uint32_t v, int taille){
    if (machine_crochet_ecriture) machine_crochet_ecriture(a, v, taille);
    if ((a & ~0x10u) == 0xD80000u && taille == 4) pont_pousser(v);  /* D80000 et son miroir D80010 */
    /* model1.cpp : D00000 (miroir 1FFFE) registre d adresse de la RAM du
       coprocesseur ; D20000 (miroir 1FFFC) sa donnee */
    else if ((a & ~0x1FFFFu) == 0xD00000u) pont_adr_ecrire(v, taille, (int)(a & 1u));
    else if ((a & ~0x1FFFFu) == 0xD20000u && taille == 4) pont_ram_ecrire(v);
}
#endif
uint32_t IOR32(uint32_t a){
    uint32_t r = 0;
#ifdef AVEC_TGP
    if ((a & 0xFFFF00u) == 0xD80000u) r = pont_lire_fifo();
    else if ((a & 0xFFFF00u) == 0xD20000u) r = pont_lire_resultat();
#else
    if ((a & 0xFFFF00u) == 0xD80000u) r = (fifo_i < fifo_n) ? fifo[fifo_i++] : 0;
    else if ((a & 0xFFFF00u) == 0xD20000u) r = (tgpr_i < tgpr_n) ? tgpr[tgpr_i++] : 0;
#endif
    srv("io", a, r);
    return r;
}
uint32_t IOR16(uint32_t a){ return IOR32(a) & 0xFFFFu; }
uint32_t IOR8 (uint32_t a){ return IOR32(a) & 0xFFu; }
void IOW8 (uint32_t a, uint32_t v){ (void)a;(void)v; }
void IOW16(uint32_t a, uint32_t v){ (void)a;(void)v; }
void IOW32(uint32_t a, uint32_t v){ (void)a;(void)v; }

/* --- registres materiels lus dans l espace memoire ------------------- */
void v60_call_indirect(uint32_t);

/* Cadence MESUREE sur la trace materielle, par trame :
     FE02A4, (longue attente), FE02BC, FE02A4, FE02BC
   FE02A4 est le petit gestionnaire qui se contente d acquitter le registre
   video ; FE02BC est celui qui fait avancer le drapeau de synchronisation. */
static const uint32_t cadence[4] = { 0xFE02A4u, 0xFE02BCu, 0xFE02A4u, 0xFE02BCu };

static void irq_livrer(void){
    if (irq_depth) return;
    irq_depth++;
    SPREG -= 8;
    W32(SPREG + 0, 0x00FE13E5u);    /* PC interrompu : la boucle d attente */
    W32(SPREG + 4, 0x10040001u);    /* PSW sauve */
    irq_total++;
    v60_call_indirect(cadence[irq_i & 3u]);   /* son retis remet SP en place */
    irq_i++;
    irq_depth--;
}

static uint32_t vread(uint32_t a, int size, uint32_t fallback);
/* Crochets de peripherique, poses par un harnais (amorcage). Nuls par defaut :
   le harnais de course se comporte exactement comme avant. */
int  (*machine_crochet_lecture)(uint32_t a, int size, uint32_t *v) = 0;
void (*machine_crochet_ecriture)(uint32_t a, uint32_t v, int taille) = 0;
uint32_t v60_volatile_read(uint32_t a, int size, uint32_t fallback){
    uint32_t r = vread(a, size, fallback);
    if (a < 0x400000u || a > 0x62FFFFu) srv("reg", a, r);
    return r;
}
static uint32_t vread(uint32_t a, int size, uint32_t fallback){
    if (machine_crochet_lecture){
        uint32_t v;
        if (machine_crochet_lecture(a, size, &v)) return v;
    }
    /* Etat de la file du TGP : bit 0 = file VIDE. La boucle de purge FE69B2
       ne sert qu a jeter d eventuels restes ; sur le materiel elle trouve la
       file vide et sort aussitot. Repondre "non vide" parce que notre file de
       REJEU contient encore des mots lui ferait jeter de vraies matrices. */
    if (a <= 0xDC0000u && 0xDC0000u < a + (uint32_t)size)
        return 1u;
    /* Registre video : le bit 6 choisit la banque de display list. FF96F7 le
       lit UNE fois par trame, juste avant la bascule ; le bit alterne donc a
       chaque lecture. La premiere bascule doit designer 600000, soit bit 6 a
       un. */
    if (a <= 0x680000u && 0x680000u < a + (uint32_t)size)
        return (nlu680++ & 1u) ? 0x00u : 0x40u;
    /* drapeau de synchronisation : c est de la memoire, mais une attente qui
       s eternise signale que l interruption doit tomber. */
    if (a <= 0x500501u && 0x500501u < a + (uint32_t)size){
        if (++flag_reads > poll_seuil && !irq_depth){ flag_reads = 0; irq_livrer(); }
        uint32_t v = 0;
        for (int k = 0; k < size; k++) v |= (uint32_t)MEM[a + k] << (8 * k);
        return v;
    }
    flag_reads = 0;
    return fallback;
}
uint32_t v60_derniere_cible;
void (*v60_rappel_stub)(uint32_t) = 0;
void v60_stub(uint32_t a){
    static uint32_t vus[512]; static int n;
    for (int i = 0; i < n; i++) if (vus[i] == a) return;
    if (n < 512) vus[n++] = a;
    fprintf(stderr, "STUB %06X\n", (unsigned)a); fflush(stderr);
    if (v60_rappel_stub) v60_rappel_stub(a);
}
void v60_unknown_target(uint32_t x){ v60_derniere_cible = x; printf("\n*** cible indirecte inconnue : %06X ***\n",(unsigned)x); fflush(stdout); { extern void v60_avant_abandon(void); v60_avant_abandon(); } abort(); }
void v60_mixed_convention(uint32_t x){ printf("\n*** convention mixte : %06X ***\n",(unsigned)x); fflush(stdout); { extern void v60_avant_abandon(void); v60_avant_abandon(); } abort(); }
void v60_ldpr(uint32_t n, uint32_t v){ (void)n;(void)v; }
void v60_stpr(uint32_t n){ (void)n; }
