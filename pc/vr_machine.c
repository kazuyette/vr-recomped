/* Virtua Racing, recompile pour PC : la machine.
 *
 * Tout ce qui entoure le code V60 recompile, tel que valide contre MAME de la
 * mise sous tension a 54 s de jeu, RAM identique (claude/amorcage-exact.md) :
 * ROM commutee, registre de liste, carte d E/S, cadence des interruptions.
 * Seule difference avec le harnais de validation : les entrees viennent du
 * frontal (vr_entrees) au lieu d un script, et la NVRAM est conservee. */
#include "v60hal.h"
#include "pclog.h"
#include "vr.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void fn_FE0000(void);
void v60_call_indirect(uint32_t);
extern void machine_init(uint32_t*, unsigned, unsigned);
extern void machine_irq_modele(int);
extern int  (*machine_crochet_lecture)(uint32_t, int, uint32_t *);
extern void (*machine_crochet_ecriture)(uint32_t, uint32_t, int);
extern void pont_init(uint32_t*, unsigned, uint32_t*, unsigned,
                      const char*, const uint32_t*, const uint32_t*, const uint32_t*);

uint32_t V60_PC;
uint8_t vr_entrees[15] = { 0x80, 0x01, 0x01, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                           0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
static char DOSSIER[1024];

/* ------------------------------------------------------------ fichiers */
/* data files served from memory (ROM set read in place, vr_romset.c): asked first */
void *(*vr_fichier_memoire)(const char *nom, size_t *taille) = 0;
static void *charger(const char *nom, size_t *t, int facultatif){
    if (vr_fichier_memoire){ size_t n = 0; void *p = vr_fichier_memoire(nom, &n); if (p){ if (t) *t = n; return p; } }
    char chemin[1200]; snprintf(chemin, sizeof chemin, "%s/%s", DOSSIER, nom);
    FILE *f = fopen(chemin, "rb");
    if (!f){ if (!facultatif) fprintf(stderr, "fichier absent : %s\n", chemin); return 0; }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    void *p = malloc((size_t)n);
    if (!p || fread(p, 1, (size_t)n, f) != (size_t)n){ fclose(f); free(p); return 0; }
    fclose(f); if (t) *t = (size_t)n; return p;
}

/* ------------------------------------------------ ROM commutee (bank1) */
static uint8_t *BANQUES; static int banque = -1;
static void choisir_banque(int b){
    if (b == banque) return;
    banque = b;
    memcpy(MEM + 0x100000, BANQUES + (size_t)b * 0x100000, 0x100000);
}

/* ------------------------------ registre de liste (680000, m_listctl)
   model1_v.cpp : lecture = LC0 | 0x30 ; au rendu, si le bit 2 est nul, le
   bit 6 recopie le bit 3 ; en fin de trame, si le bit 2 est mis et la trame
   impaire, le bit 6 s inverse. Bit 6 = 1 : la liste affichee est 610000. */
static uint16_t LC0, LC1; static unsigned n_trame_ecran;
static void lc_ecrire(uint32_t a, uint32_t v, int t){
    for (int k = 0; k < t; k++){
        uint32_t ad = a + k; uint8_t b = (uint8_t)(v >> (8 * k));
        if      (ad == 0x680000u) LC0 = (LC0 & 0xFF00) | b;
        else if (ad == 0x680001u) LC0 = (LC0 & 0x00FF) | (b << 8);
        else if (ad == 0x680002u) LC1 = (LC1 & 0xFF00) | b;
        else if (ad == 0x680003u) LC1 = (LC1 & 0x00FF) | (b << 8);
    }
}
/* 680004 / 680006: status of the four video board processors (IC 57, 58,
   60, 66), one bit each (bits 0-3), read only by the TGP TEST of the test
   mode (FC6F90). The test writes 0 to 680002 (list processing off) and waits
   up to 150 frames for 0xF in both ("stopped"), else it prints "UNABLE TO
   STOP !!"; then it writes 1F (on) and prints GOOD for each bit at 0. MAME
   leaves both at 0, hence the same message there. Model taken from what the
   test code expects: all four stopped while 680002 = 0, all running otherwise. */
static uint8_t lc_etat(uint32_t ad){
    if (ad != 0x680004u && ad != 0x680006u) return 0;
    return (LC1 & 0x1F) ? 0x00 : 0x0F;
}
static uint8_t lc_octet(uint32_t ad){
    if (ad >= 0x680004u) return lc_etat(ad);
    uint16_t v0 = LC0 | 0x30;
    if (ad == 0x680000u) return v0 & 0xFF;
    if (ad == 0x680001u) return v0 >> 8;
    if (ad == 0x680002u) return LC1 & 0xFF;
    return LC1 >> 8;
}
int vr_liste_affichee(void){ return (LC0 >> 6) & 1; }
int vr_rendu3d_actif(void){ return (LC1 & 0x1F) == 0x1F; }
unsigned vr_trame(void){ return n_trame_ecran; }
/* triche « temps infini » : le chrono de course (mot en 50116C,
   32 unites par seconde affichee) ne descend plus sous 60 s */
int vr_temps_infini;
static void temps_infini(void){
    uint32_t v = MEM[0x50116C] | (uint32_t)MEM[0x50116D] << 8;
    if (v < 60u * 32u){ MEM[0x50116C] = (60u * 32u) & 0xFF; MEM[0x50116D] = (60u * 32u) >> 8; }
}
static void trame_ecran(void){
    if ((LC1 & 0x1F) == 0x1F && !(LC0 & 4))
        LC0 = (LC0 & ~0x40) | ((LC0 & 8) ? 0x40 : 0);
    vr_frontal_trame();                    /* l ecran est balaye maintenant */
    vr_reseau_trame();                     /* carte de communication (m1comm) */
    if (vr_temps_infini) temps_infini();
    if ((LC0 & 4) && (n_trame_ecran & 1)) LC0 ^= 0x40;
    n_trame_ecran++;
}

/* ------------------------------------------------ ecritures materielles */
void (*vr_rappel_son)(uint8_t octet) = 0;
static uint8_t EEP[128];
/* EEPROM de la carte d E/S : le jeu en garde une copie en 40DC80-40DCFF
   (reglages du mode test), la relit au demarrage (FE08DD) et la reecrit par
   C00200-2FF puis la poignee de main C00040 = 2 (FE0903). On capte ces
   ecritures et on sauve donnees/eeprom.bin : les reglages survivent. */
static void eeprom_sauver(void){
    if (!vr_nvram_active) return;
    char chemin[1200]; snprintf(chemin, sizeof chemin, "%s/eeprom.bin", DOSSIER);
    FILE *f = fopen(chemin, "wb"); if (f){ fwrite(EEP, 1, 128, f); fclose(f); }
}
static uint32_t guet_a = 0xFFFFFFFFu;
static uint32_t plage_a = 1, plage_b = 0, plage_des = 0;   /* VRPLAGE=debut:fin:arrivee */
extern unsigned vr_arrivees;
/* Carte de conduite (moteur du volant) : le jeu lui ecrit un octet en
   C00022 (mesure, mode test DRIVE BD et course) : 1X ressort, 2X embrayage,
   3X centrage, 4X decentrage (vibrations), 5X coup a gauche, 6X coup a
   droite, X = force 0..F ; 8X = interrogations d etat, ignorees. */
uint8_t vr_volant_cmd;
/* lampes de la borne (C0001E) : 10 = bouton START (clignote en attraction et
   au choix du circuit), 08/20/40.. = bouton de la vue courante, allume
   seulement quand le joueur pilote. Sert a ne pas faire vibrer la manette
   pendant l attraction, ou le jeu secoue aussi le volant. */
uint8_t vr_lampes;
static void ecriture(uint32_t a, uint32_t v, int t){
    if (a <= 0xC0001Eu && 0xC0001Eu < a + (uint32_t)t) vr_lampes = (uint8_t)(v >> (8 * (0xC0001Eu - a)));
    if (a <= 0xC00022u && 0xC00022u < a + (uint32_t)t){
        uint8_t c = (uint8_t)(v >> (8 * (0xC00022u - a)));
        if (!(c & 0x80)) vr_volant_cmd = c;
    }
    if (a >= plage_a && a < plage_b && vr_arrivees >= plage_des)
        printf("T %u %06X %06X %X %d\n", vr_arrivees, (unsigned)V60_PC, (unsigned)a, (unsigned)v, t);
    if (a <= guet_a && guet_a < a + (uint32_t)t)      /* VRGUET=adresse : journal des ecritures */
        printf("W %u pc %06X a %06X v %X t %d\n", n_trame_ecran, (unsigned)V60_PC, (unsigned)a, (unsigned)v, t);
    /* UART du V60 (i8251, octet bas) : commandes vers la carte son */
    if (a == 0xC40000u && vr_rappel_son) vr_rappel_son((uint8_t)v);
    if (a >= 0xB00000u && a < 0xB01004u)
        for (int k = 0; k < t; k++) vr_reseau_ecrire(a + (uint32_t)k, (uint8_t)(v >> (8*k)));
    if (a >= 0xC00200u && a < 0xC00300u && !(a & 1)) EEP[((a - 0xC00200u) >> 1) ^ 1] = (uint8_t)v;
    if (a == 0xC00040u && (v & 0xFF) == 2) eeprom_sauver();
    if (a >= 0x680000u && a < 0x680004u) lc_ecrire(a, v, t);
    /* bank_w (E00004) : bits 3-0 = 1, bits 6-4 = fenetre de 1 Mo */
    if (a == 0xE00004u && (t == 1 || t == 2 || t == 4) && (v & 0xF) == 1)
        choisir_banque((int)((v >> 4) & 7));
}

/* ------------------------------------------------ carte d E/S (modele)
   RAM a double port C00000-C00FFF, octet bas seul cable. C00000-1C : entrees
   deposees par le Z80 ; C0001E : sorties relues ; C00040 : poignee de main
   (0) ; C00200-2FF : EEPROM, octet i = eeprom[i ^ 1]. E000xx et B00000 : 0. */
static uint8_t es_octet(uint32_t ad){
    if (ad >= 0xE00000u && ad < 0xE00020u) return 0;
    { uint8_t v; if (vr_reseau_lire(ad, &v)) return v; }   /* carte de communication */
    if (ad < 0xC00000u || ad >= 0xC01000u) return MEM[ad];
    uint32_t o = ad - 0xC00000u;
    if (o & 1) return 0;
    if (o == 0x40) return 0;
    if (o >= 0x200 && o < 0x300) return EEP[((o - 0x200) >> 1) ^ 1];
    if (o < 0x1E) return vr_entrees[o >> 1];
    return MEM[ad];
}

/* ------------------------------------------------ interruptions (modele)
   FE02BC (balayage) et FE02A4 alternent. Demasquees en FE10CD : BC puis A4
   tombent en FE10D9 ; ensuite une par tour de boucle d attente, a la premiere
   lecture de 500501 du tour (FE13DB, FE13E7, FE1435). */
static int irq_demarre, irq_prof; static unsigned irq_rang;
static void livrer(uint32_t pc, uint32_t h){
    uint8_t z = FZ, s = FS, o = FOV, c = FCY;
    irq_prof++;
    SPREG -= 8;
    W32(SPREG + 0, pc);
    W32(SPREG + 4, 0x10040001u);
    if (h == 0xFE02BCu) trame_ecran();
    v60_call_indirect(h);
    FZ = z; FS = s; FOV = o; FCY = c;
    irq_prof--;
}
static void livrer_suivante(uint32_t pc){
    livrer(pc, (irq_rang++ & 1u) ? 0xFE02A4u : 0xFE02BCu);
}
/* arrivees en FE11FF (tete de la boucle de jeu) : l horloge commune avec MAME */
unsigned vr_arrivees;
void (*vr_rappel_arrivee)(unsigned n) = 0;
void vr_temps_infini_appliquer(void){ temps_infini(); }
void vr_pc_guet(uint32_t a){
    if (a == 0xFE11FFu){ vr_arrivees++; if (vr_rappel_arrivee) vr_rappel_arrivee(vr_arrivees); return; }
    if (a == 0xFE10D9u && !irq_demarre){ irq_demarre = 1; livrer_suivante(a); livrer_suivante(a); }
}

static int lecture(uint32_t a, int size, uint32_t *v){
    if ((a >= 0xC00000u && a < 0xC01000u) || (a >= 0xE00000u && a < 0xE00020u) || (a >= 0xB00000u && a < 0xB01004u)){
        uint32_t out = 0;
        for (int k = 0; k < size; k++) out |= (uint32_t)es_octet(a + k) << (8 * k);
        *v = out; return 1;
    }
    if (irq_demarre && !irq_prof && a <= 0x500501u && 0x500501u < a + (uint32_t)size){
        uint32_t pc = V60_PC;
        if (pc == 0xFE13DBu || pc == 0xFE13E7u || pc == 0xFE1435u || pc == 0xFE6E28u) livrer_suivante(pc);   /* FE6E28 : attente de la liaison */
    }
    if (a >= 0x680000u && a < 0x680008u){
        uint32_t out = 0;
        for (int k = 0; k < size; k++) out |= (uint32_t)lc_octet(a + k) << (8 * k);
        *v = out; return 1;
    }
    return 0;
}

/* ------------------------------------------------ attendus par machine.c */
extern uint32_t v60_derniere_cible;
void (*vr_rappel_erreur)(const char *message) = 0;
/* le code recompile rencontre une adresse qu il ne connait pas : on laisse
   une trace exploitable (donnees/erreur.txt) et on previent le frontal */
void v60_avant_abandon(void){
    char m[256];
    snprintf(m, sizeof m, "Adresse de code inconnue : %06X (dernier PC %06X, trame %u).\n"
             "Merci de transmettre donnees\\erreur.txt.", (unsigned)v60_derniere_cible, (unsigned)V60_PC, n_trame_ecran);
    fprintf(stderr, "%s\n", m);
    char chemin[1200]; snprintf(chemin, sizeof chemin, "%s/erreur.txt", DOSSIER);
    FILE *f = fopen(chemin, "w"); if (f){ fprintf(f, "%s\n", m); fclose(f); }
    vr_nvram_sauver();
    if (vr_rappel_erreur) vr_rappel_erreur(m);
}
/* une fonction non traduite a ete atteinte : le jeu continue, mais on le note
   (donnees/fonctions_manquantes.txt) pour la corriger */
extern void (*v60_rappel_stub)(uint32_t);
static void stub_atteint(uint32_t a){
    if (!vr_nvram_active) return;                 /* outils : stderr suffit */
    char chemin[1200]; snprintf(chemin, sizeof chemin, "%s/fonctions_manquantes.txt", DOSSIER);
    FILE *f = fopen(chemin, "a"); if (f){ fprintf(f, "%06X trame %u\n", (unsigned)a, n_trame_ecran); fclose(f); }
}
void srv(const char *q, uint32_t a, uint32_t v){ (void)q; (void)a; (void)v; }

/* ------------------------------------------------------------ NVRAM */
int vr_nvram_active = 1;                 /* 0 : ne jamais ecrire nvram.bin (outils) */
const char *vr_nvram_fichier = 0;       /* NVRAM de depart imposee (chemin complet) */
int vr_nvram_sauver(void){
    if (!vr_nvram_active) return 0;
    char chemin[1200]; snprintf(chemin, sizeof chemin, "%s/nvram.bin", DOSSIER);
    FILE *f = fopen(chemin, "wb"); if (!f) return -1;
    size_t n = fwrite(MEM + 0x400000, 1, 0x10000, f);
    fclose(f); return n == 0x10000 ? 0 : -1;
}

uint8_t *vr_memoire(void){ return MEM; }

/* ------------------------------------------------------------ reglages
   Octet k de la zone 40DC80 (= EEPROM). On ecrit la copie de travail du jeu
   et l EEPROM, puis on recalcule la somme de controle comme FE0903 : CRC 16
   bits (FE0E62, table en FD24C0) sur 0x76 octets depuis 40DC8A, rangee en
   40DC88. Sans elle, le jeu remettrait les reglages d usine au demarrage. */
int vr_reglage_lire(int k){ return MEM[0x40DC80 + (k & 0x7F)]; }
/* lanceur : la copie de travail prise dans l EEPROM (celle que le jeu relit
   au demarrage), pas dans la NVRAM de la derniere partie */
void vr_reglages_depuis_eeprom(void){ for (int i = 0; i < 128; i++) MEM[0x40DC80 + i] = EEP[i ^ 1]; }
/* reglage tel que l EEPROM le donne (ce que le jeu relira au demarrage) :
   la copie de travail vient de la NVRAM de la derniere partie et peut etre
   en retard sur ce que le Lanceur a enregistre */
int vr_reglage_eeprom(int k){ return EEP[(k & 0x7F) ^ 1]; }
/* relit eeprom.bin (Lanceur Android : le jeu tourne dans un autre processus) */
void vr_eeprom_recharger(void){
    char chemin[1200]; snprintf(chemin, sizeof chemin, "%s/eeprom.bin", DOSSIER);
    FILE *f = fopen(chemin, "rb"); if (!f) return;
    uint8_t t[128]; if (fread(t, 1, 128, f) == 128) memcpy(EEP, t, 128);
    fclose(f);
}
void vr_reglage_ecrire(int k, int v){
    k &= 0x7F;
    MEM[0x40DC80 + k] = (uint8_t)v;
    uint32_t r0 = 0;
    for (int i = 0; i < 0x76; i++){
        r0 = ((r0 << 8) | (r0 >> 8)) & 0xFFFF;             /* rot.h #8 */
        uint32_t r1 = MEM[0x40DC8A + i] ^ (r0 & 0xFF);
        r0 &= 0xFF00;
        r0 ^= (uint32_t)MEM[0xFD24C0 + 2*r1] | ((uint32_t)MEM[0xFD24C0 + 2*r1 + 1] << 8);
    }
    MEM[0x40DC88] = (uint8_t)r0; MEM[0x40DC89] = (uint8_t)(r0 >> 8);
    for (int i = 0; i < 128; i++) EEP[i ^ 1] = MEM[0x40DC80 + i];
    eeprom_sauver();
}
/* verification : la somme de la copie actuelle est-elle celle qu on calcule ? */
int vr_reglages_coherents(void){
    uint16_t avant = (uint16_t)(MEM[0x40DC88] | (MEM[0x40DC89] << 8));
    uint8_t sauve[128]; memcpy(sauve, EEP, 128);
    int ok_actif = vr_nvram_active; vr_nvram_active = 0;
    vr_reglage_ecrire(0x10, MEM[0x40DC90]);
    vr_nvram_active = ok_actif;
    uint16_t apres = (uint16_t)(MEM[0x40DC88] | (MEM[0x40DC89] << 8));
    memcpy(EEP, sauve, 128);
    MEM[0x40DC88] = (uint8_t)avant; MEM[0x40DC89] = (uint8_t)(avant >> 8);
    return avant == apres;
}

int vr_machine_init(const char *dossier){
    snprintf(DOSSIER, sizeof DOSSIER, "%s", dossier);
    memset(MEM, 0, MEMSZ);
    uint8_t *r; size_t n;
    if (!(r = charger("v60_code.bin", &n, 0)) || n < 0x40000) return -1;
    memcpy(MEM + 0xFC0000, r, 0x40000); free(r);
    if (!(r = charger("rom_200000.bin", &n, 0)) || n < 0x100000) return -1;
    memcpy(MEM + 0x200000, r, 0x100000); free(r);
    if (!(BANQUES = charger("rom_banques.bin", &n, 0)) || n < 0x800000) return -1;
    /* 400000-40FFFF est sauvegarde par pile : la derniere partie, sinon la
       NVRAM de reference */
    if (vr_nvram_fichier){
        FILE *f = fopen(vr_nvram_fichier, "rb"); r = 0; n = 0;
        if (f){ r = malloc(0x10000); n = fread(r, 1, 0x10000, f); fclose(f); }
    }
    else if (!(r = charger("nvram.bin", &n, 1))) r = charger("nvram_ref.bin", &n, 0);
    if (!r || n < 0x10000) return -1;
    memcpy(MEM + 0x400000, r, 0x10000); free(r);
    /* outils (vr_nvram_active = 0) : toujours l EEPROM de reference */
    r = vr_nvram_active ? charger("eeprom.bin", &n, 1) : 0;
    if (!vr_nvram_active && getenv("VREEPROM")){       /* outil : EEPROM imposee */
        FILE *f = fopen(getenv("VREEPROM"), "rb");
        if (f){ r = malloc(128); n = fread(r, 1, 128, f); fclose(f); }
    }
    if (!r || n < 128){ free(r); r = charger("eeprom_ref.bin", &n, 0); }
    if (!r || n < 128) return -1;
    memcpy(EEP, r, 128); free(r);
    choisir_banque(0);
#ifdef VR_JEU_EXTERNE
    /* the translated program is not in the executable: compile it (pc/vr_jeu.c) */
    { int vr_jeu_charger(const char *texte, size_t n, const char *tgp, size_t tn); size_t tn = 0;
      char *g = charger("gen_all_pc.c", &n, 0), *t = g ? charger("tgp_prog.h", &tn, 0) : 0;
      int e = !t || vr_jeu_charger(g, n, t, tn); free(g); free(t); if (e) return -1; }
#endif
    { static uint32_t z[0x100];
      uint32_t *copro  = charger("copro_data.bin", &n, 0); if (!copro || n < 0x200000) return -1;
      uint32_t *tables = charger("tgp_tables.bin", &n, 0); if (!tables || n < 0x40000) return -1;
      pont_init(copro, 0x80000, tables, 0x10000, "", z, z, z); }
    machine_init(0, 0, 0);
    machine_irq_modele(0);
    machine_crochet_lecture  = lecture;
    machine_crochet_ecriture = ecriture;
    v60_rappel_stub = stub_atteint;
    vr_distance_init();
    { const char *g = getenv("VRGUET"); if (g) guet_a = (uint32_t)strtoul(g, 0, 16); }
    { const char *g = getenv("VRPLAGE"); if (g) sscanf(g, "%x:%x:%u", &plage_a, &plage_b, &plage_des); }
    return 0;
}

void vr_machine_lancer(void){ fn_FE0000(); }
