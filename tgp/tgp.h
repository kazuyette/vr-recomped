/* Interprete du Fujitsu MB86233 (le TGP du Sega Model 1), tel que mesure sur
   le materiel. Toute la semantique vient d un ajustement sur 106 134
   transitions d etat capturees ; rien n est repris d une documentation. */
#ifndef TGP_H
#define TGP_H
#ifndef VR_JEU_TCC
#include <stdint.h>
#endif

typedef struct {
    uint8_t  kind;   /* 0 rien, 1 registre, 2 direct, 3 indexe, 4 indirect */
    uint8_t  reg;    /* code registre si kind==1 */
    uint8_t  idx;    /* 0 = x0, 1 = x1 */
    uint8_t  base;   /* 0 aucune, 1 = b0, 2 = b1 */
    uint8_t  post;   /* post-modification de l index, en complement a deux 8 bits */
    uint8_t  ext;    /* 1 = espace externe */
    uint16_t off;    /* deplacement / adresse directe */
} op_t;

typedef struct {
    uint8_t  alu;    /* 0 = aucune, sinon 1+indice dans la table des operations */
    uint8_t  move;   /* 0 aucun, 1 mov, 2 lab, 3 cible indirecte de bsul */
    op_t     src, dst;
    uint8_t  load;   /* 0 aucun, sinon 1+registre destination d un chargement */
    uint32_t imm;
    uint8_t  br;     /* 0 aucun, 1 brif, 2 bsif, 3 rtif, 4 brul, 5 bsul */
    uint8_t  cond;
    uint16_t cible;
    uint8_t  rep;
    uint8_t  clrb;
} ins_t;

typedef struct {
    uint32_t A,B,D,P,R;
    uint32_t X0,X1,B0,B1,I0,I1,SFT,VSM,MASK,M,SP,C0,C1,RPC;
    uint32_t PCS[4];
    int      FZ, FN;                 /* drapeaux poses par l unite arithmetique */
    uint16_t PC;
    uint32_t RAM[0x400];             /* bancs internes 0x000-0x3FF */
    uint32_t PORTS[0x100];           /* dernieres valeurs ecrites dans les ports io */
    uint32_t *EXT;        uint32_t next_EXT;   /* copro_data : RAM PARTAGEE avec le V60 */
    uint32_t ptr09;                              /* (inutilise, garde pour compatibilite) */
    /* RAM de donnees du coprocesseur (m_copro_ram_data, 0x2000 mots), distincte
       de la ROM copro_data. Le TGP y accede par quatre fenetres : ports
       0x00/0x08/0x10/0x18 = adresse, 0x01/0x09/0x11/0x19 = donnee (+1, ou +4
       si le bit 0x40000 de l adresse est mis). Le V60 la lit en D20000. */
    uint32_t RAMD[0x2000];
    uint32_t RADR[4];
    const uint32_t *TAB;  uint32_t next_TAB;   /* copro_tables */
    /* file d entree (V60 -> TGP) et file de sortie (TGP -> V60) */
    const uint32_t *fin; uint32_t nfin, ifin;
    uint32_t *fout; uint32_t nfout, ifout;
    int      bloque;                 /* file d entree vide : instruction rejouee */
    int      bloque_forcer;          /* harnais de rejeu : force le blocage */
    int      arret;                  /* semantique non mesuree rencontree */
    const char *raison;
} tgp_t;

void tgp_init(tgp_t *t, uint32_t *ext, uint32_t next,
              const uint32_t *tab, uint32_t ntab);
void tgp_pas(tgp_t *t);              /* execute une instruction */

/* points d ancrage pour le harnais de verification (facultatifs) */
extern void (*tgp_trace_lecture)(tgp_t*, int esp, uint32_t adr, uint32_t val);
extern void (*tgp_trace_ecriture)(tgp_t*, int esp, uint32_t adr, uint32_t val);
#define TGP_ESP_DATA 0
#define TGP_ESP_IO   1
#endif
