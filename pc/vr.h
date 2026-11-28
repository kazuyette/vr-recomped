/* Virtua Racing, recompile pour PC : interface entre la machine et le frontal.
 *
 * La machine (vr_machine.c) fait tourner le code V60 recompile, le TGP et les
 * modeles de peripheriques valides contre MAME (claude/amorcage-exact.md). Le
 * frontal (fenetre, clavier, manette, cadence) prend la main a chaque balayage
 * vertical, par vr_frontal_trame(). */
#ifndef VR_H
#define VR_H
#include <stdint.h>
#include <stddef.h>

#define VR_LARG 496
#define VR_HAUT 384

/* ---- machine ---- */
int      vr_machine_init(const char *dossier);   /* 0 si tout est charge */
/* data files served from memory instead of dossier/ (ROM set read in place: vr_romset_fichier), or NULL */
extern void *(*vr_fichier_memoire)(const char *nom, size_t *taille);
extern int vr_distance;                      /* distance d affichage en cellules (0 ou <= 2 : jeu d origine) */
extern unsigned vr_distance_ajouts;
void vr_distance_init(void);
int  vr_reglage_lire(int k);                 /* octet k des reglages de la borne (40DC80+k) */
void vr_reglage_ecrire(int k, int v);        /* + EEPROM + somme de controle, sauve eeprom.bin */
int  vr_reglages_coherents(void);            /* notre CRC == celui du jeu (verification) */
/* reseau (carte de communication, vr_reseau.c) */
extern int  vr_reseau_actif, vr_reseau_port_local, vr_reseau_port_distant, vr_reseau_synchro, vr_reseau_mode, vr_reseau_avance;
void vr_reseau_adresse_locale(char *t, int n);
extern unsigned vr_reseau_manques, vr_reseau_doubles, vr_reseau_recues;
extern char vr_reseau_hote[128], vr_reseau_etat[128];
void vr_reseau_trame(void);
int  vr_reseau_lire(uint32_t a, uint8_t *v);
void vr_reseau_ecrire(uint32_t a, uint8_t v);
void vr_reseau_fermer(void);
extern int vr_temps_infini;                  /* triche : chrono de course bloque a 60 s minimum */
extern int vr_nvram_active;                  /* 0 : nvram.bin jamais ecrit */
void vr_reglages_depuis_eeprom(void);
int  vr_reglage_eeprom(int k);
void vr_eeprom_recharger(void);
extern uint8_t vr_volant_cmd;
extern uint8_t vr_lampes;                      /* lampes de la borne (C0001E) */                  /* dernier ordre a la carte de conduite (C00022) */           /* lanceur : 40DC80.. <- EEPROM */
extern const char *vr_nvram_fichier;         /* NVRAM de depart imposee, sinon nvram.bin puis nvram_ref.bin */
void     vr_machine_lancer(void);                /* reset ; ne revient pas */
uint8_t *vr_memoire(void);                       /* espace du V60 (16 Mo) */
int      vr_liste_affichee(void);                /* 0 : 600000, 1 : 610000 */
int      vr_rendu3d_actif(void);                 /* registre de liste : (LC1 & 1F) == 1F */
unsigned vr_trame(void);                         /* trames d ecran depuis le reset */
int      vr_nvram_sauver(void);                  /* ecrit la RAM sauvegardee par pile */

/* Entrees deposees par le Z80 de la carte d E/S, un octet par port pair de
   C00000 a C0001C (indice = decalage / 2). Actifs a 0 pour les boutons.
     [0] volant (80 = centre)  [1] accelerateur (01 relache)  [2] frein
     [8] boutons : bit0 piece 1, bit1 piece 2, bit2 service, bit3 test,
         bit4 depart, bit5-7 vues rouge/bleue/jaune
     [9] boutons : bit0 vue verte, bit4 retrograder, bit5 passer la vitesse */
extern uint8_t vr_entrees[15];

/* fourni par le frontal : appele a chaque balayage vertical, apres le choix
   de la liste affichee et avant la bascule de fin de trame */
void vr_frontal_trame(void);

/* ---- rendu ---- */
int  vr_rendu_init(const char *dossier);         /* charge la ROM de polygones */
/* image 496x384, 3 octets par pixel (RVB), dans l ordre du balayage */
void vr_rendu(const uint8_t *mem, int liste, int rendu3d, uint8_t *rgb);
/* trame non dessinee : applique seulement les envois de la liste (couleurs,
   eclairage), comme tgp_scan -- a appeler si rendu3d est actif */
void vr_rendu_envois(const uint8_t *mem, int liste);

/* ---- rendu pour GPU ---- */
typedef struct {
    float   x, y;          /* ecran, pixels de 496 x 384 (flottants) */
    float   lum;           /* luminance 0..255, interpolee puis lue dans la rampe */
    uint8_t r5, g5, b5;    /* teinte 5 bits par composante */
    uint8_t drap;          /* bit 0 : moire (tramage), bit 1 : pleine luminance */
    /* pour le lancer de rayons (tampon G) : plan du triangle en espace
       camera, normale tournee vers la camera, pl[3] = n . p ; luminance
       ambiante seule (l ombre) */
    float   pl[4];
    float   amb;
} vr_sommet;
/* fond (couches de categorie 0, opaque) et tete (categorie 1, alpha = couvert)
   en RGBA 496 x 384 ; renvoie le nombre de sommets (triangles, par 3), dans
   l ordre du peintre */
int  vr_rendu_gpu(const uint8_t *mem, int liste, int rendu3d,
                  uint32_t *fond, uint32_t *tete, const vr_sommet **tri);
/* en deux temps : les tuiles peuvent tourner sur un fil pendant que
   l appelant travaille ; fond et tete ne sont prets qu apres _fin */
int  vr_rendu_gpu_debut(const uint8_t *mem, int liste, int rendu3d,
                        uint32_t *fond, uint32_t *tete, const vr_sommet **tri);
void vr_rendu_gpu_fin(void);
void vr_rendu_rampe(const uint8_t *mem, uint32_t *rgba64x32);
/* ---- images intermediaires (le jeu dessine a 30 Hz) ----
   vr_interp_noter a chaque trame d ecran (garde la liste et les tuiles),
   puis vr_rendu_gpu_interp(T) au lieu de vr_rendu_gpu_debut : la scene a
   l instant T, en trames d ecran (T = trame - 1 : une trame de retard,
   60 images par seconde ; T fractionnaire possible jusqu a trame - 2).
   Terminer par vr_rendu_gpu_fin, qui depose les tuiles dans fond et tete. */
void vr_interp_noter(const uint8_t *mem, int liste, int rendu3d, unsigned trame);
int  vr_rendu_gpu_interp(const uint8_t *mem, double T, uint32_t *fond, uint32_t *tete, const vr_sommet **tri);
extern unsigned vr_interp_melanges, vr_interp_refus;
/* ---- scene pour le lancer de rayons (remaster) ----
   Meme liste que vr_rendu_gpu, mais en ESPACE CAMERA et sans decoupage :
   x a droite, y en haut, z devant ; ecran = xc + x/z*zoomx + viewx,
   yc - (y/z*zoomy + viewy). Les faces que le materiel ecarte (dos) sont
   exportees aussi, marquees VR_RT_CACHE : invisibles aux rayons primaires,
   elles portent quand meme leur ombre. */
#define VR_RT_PLEIN 1
#define VR_RT_CACHE 2
#define VR_RT_ZS(d) (((d) >> 2) & 3)   /* mode de clef z du materiel */
typedef struct {
    float   p[3][3];       /* sommets, espace camera */
    float   lum[3];        /* luminance du materiel au sommet (0..255) */
    float   amb;           /* luminance ambiante seule (0..255) : l ombre */
    uint8_t r5, g5, b5, drap;
    int     rang;          /* ordre du peintre, departage les coplanaires */
} vr_rt_tri;
typedef struct {
    float xc, yc, zoomx, zoomy, viewx, viewy, x1, x2, y1, y2;
    float lx, ly, lz;      /* lumiere, espace camera, vers la source */
    int   t0, tn;          /* triangles vr_rt_tri */
    int   s0, sn;          /* sommets vr_sommet (triangles tramables) */
} vr_rt_lot;
/* sommets vr_sommet : drap bit 2 = remplace par le traceur (a ne pas
   tramer quand il est actif), bit 3 = superposition (clef z nulle) */
void vr_rendu_rt_actif(int oui);
int  vr_rendu_rt_scene(const vr_rt_tri **tri, const vr_rt_lot **lots, int *nlots, int *trace);
void vr_rendu_lissage(float degres);   /* 0 = eclairage plat (materiel) */
#endif
