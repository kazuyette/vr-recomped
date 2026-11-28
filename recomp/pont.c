/* Pont entre le V60 recompile et le TGP emule.
   Le V60 pousse des mots en D80010, relit la geometrie en D80000, et lit ses
   resultats en D20000 -- ceux-ci ne passent pas par une file mais par la RAM
   partagee (region copro_data), ou le TGP les depose par la fenetre 0x08/0x09.
   Tout ce qui suit est mesure : voir les documents du projet. */
#include "tgp.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static tgp_t T;
FILE *pont_journal;   /* journal du TGP (harnais) */
int pont_journal_pc;
static uint16_t v60_adr;          /* registre d adresse cote V60 (D00000) */
static uint32_t *ENTREE; static unsigned ENT_MAX, ent_n;
static uint32_t *SORTIE; static unsigned SOR_MAX, sor_lu;

static unsigned pas_total, blocages;
unsigned pont_instructions(void){ return pas_total; }
/* les files sont compactees quand elles se remplissent : les compteurs
   exposes sont des totaux depuis le debut */
static unsigned ent_base, sor_base;
unsigned pont_sortie_produite(void){ return sor_base + T.ifout; }
unsigned pont_entree_consommee(void){ return ent_base + T.ifin; }
static void compacter(void){
    if (ent_n >= ENT_MAX && T.ifin > 0){
        unsigned k = T.ifin;
        memmove(ENTREE, ENTREE + k, (size_t)(ent_n - k) * 4);
        ent_n -= k; ent_base += k; T.ifin = 0; T.nfin = ent_n;
    }
    if (T.ifout >= SOR_MAX / 2 && sor_lu > 0){
        unsigned k = sor_lu;
        memmove(SORTIE, SORTIE + k, (size_t)(T.ifout - k) * 4);
        T.ifout -= k; sor_base += k; sor_lu = 0;
    }
}
const char *pont_arret(void){ return T.arret ? T.raison : 0; }

void pont_init(uint32_t *copro_data, unsigned n, uint32_t *tables, unsigned nt,
               const char *etat, const uint32_t *ramA, const uint32_t *ramB,
               const uint32_t *ramC){
    static const char *NOMS[] = {"A","B","D","P","R","X0","X1","B0","B1","I0","I1",
        "SFT","VSM","MASK","M","SP","C0","C1","RPC","GENPC","PCS0","PCS1","PCS2","PCS3"};
    tgp_init(&T, copro_data, n, tables, nt);
    uint32_t *cible[] = {&T.A,&T.B,&T.D,&T.P,&T.R,&T.X0,&T.X1,&T.B0,&T.B1,&T.I0,&T.I1,
        &T.SFT,&T.VSM,&T.MASK,&T.M,&T.SP,&T.C0,&T.C1,&T.RPC,0,&T.PCS[0],&T.PCS[1],&T.PCS[2],&T.PCS[3]};
    for (unsigned i = 0; i < sizeof NOMS / sizeof *NOMS; i++) {
        char motif[16]; snprintf(motif, sizeof motif, "%s%s=", i ? " " : "", NOMS[i]);
        const char *q = strstr(etat, motif);
        if (!q) continue;
        uint32_t v = (uint32_t)strtoul(q + strlen(motif), 0, 16);
        if (i == 19) T.PC = (uint16_t)(v & 0x7FF); else if (cible[i]) *cible[i] = v;
    }
    memcpy(T.RAM + 0x000, ramA, 0x100 * 4);
    memcpy(T.RAM + 0x200, ramB, 0x100 * 4);
    memcpy(T.RAM + 0x300, ramC, 0x100 * 4);
    ENT_MAX = 1u << 20; ENTREE = calloc(ENT_MAX, 4); ent_n = 0;
    SOR_MAX = 1u << 20; SORTIE = calloc(SOR_MAX, 4); sor_lu = 0;
    T.fin = ENTREE; T.nfin = 0; T.ifin = 0;
    T.fout = SORTIE; T.nfout = SOR_MAX; T.ifout = 0;
    v60_adr = 0; memset(T.RAMD, 0, sizeof T.RAMD); memset(T.RADR, 0, sizeof T.RADR);
}

/* Fait tourner le TGP jusqu a ce qu il manque d entree (ou qu il s arrete). */
static void tourner(void){
    compacter();
    unsigned budget = 4000000;
    while (budget--) {
        if (pont_journal && pont_journal_pc) fprintf(pont_journal, "%04X %08X %08X %08X %08X\n", (unsigned)T.PC, T.A, T.B, T.D, T.P);
        tgp_pas(&T);
        pas_total++;
        if (T.bloque) { blocages++; return; }
        if (T.arret) return;
    }
    fprintf(stderr, "*** le TGP ne rend pas la main ***\n");
    T.arret = 1; T.raison = "budget epuise";
}

extern FILE *pont_journal;
void pont_pousser(uint32_t mot){
    if (pont_journal) fprintf(pont_journal, "IN %08X\n", mot);
    compacter();
    if (ent_n < ENT_MAX) ENTREE[ent_n++] = mot;
    else { fprintf(stderr, "*** file d entree du TGP pleine ***\n"); abort(); }
    T.nfin = ent_n;
    tourner();
}
uint32_t pont_lire_fifo(void){
    compacter();
    if (sor_lu >= T.ifout) tourner();
    if (sor_lu < T.ifout){ if (pont_journal) fprintf(pont_journal, "OUT %08X\n", SORTIE[sor_lu]); return SORTIE[sor_lu++]; }
    return 0;
}
/* Cote V60 (model1.cpp) : D00000 = registre d adresse (16 bits, COMBINE),
   D20000 = donnee. Une lecture de 32 bits rend RAMD[adr & 1FFF] ; si le bit
   0x8000 de l adresse est mis, l adresse avance d un mot apres la moitie
   haute. Une ecriture de 32 bits range le mot au meme endroit, meme regle. */
void pont_adr_ecrire(uint32_t v, int taille, int impair){
    if (taille >= 2) v60_adr = (uint16_t)v;
    else if (impair) v60_adr = (uint16_t)((v60_adr & 0x00FFu) | ((v & 0xFFu) << 8));
    else v60_adr = (uint16_t)((v60_adr & 0xFF00u) | (v & 0xFFu));
}
uint16_t pont_adr_lire(void){ return v60_adr; }
void pont_armer(void){ v60_adr = 0x8001u; }
uint32_t pont_lire_resultat(void){
    uint32_t v = T.RAMD[v60_adr & 0x1FFFu];
    if (pont_journal) fprintf(pont_journal, "RES %04X %08X\n", v60_adr, v);
    if (v60_adr & 0x8000u) v60_adr++;
    return v;
}
void pont_ram_ecrire(uint32_t v){
    T.RAMD[v60_adr & 0x1FFFu] = v;
    if (v60_adr & 0x8000u) v60_adr++;
}

void pont_vider_ram(const char *nom){
    FILE *f = fopen(nom, "wb");
    if (!f) return;
    fwrite(T.EXT, 4, T.next_EXT, f);
    fclose(f);
}
