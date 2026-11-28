/* Virtua Racing, recompile pour PC : distance d affichage allongee.
 *
 * Le monde de chaque circuit est une grille de 16 x 16 cellules de 128
 * unites. A chaque image, FF7C1E choisit les cellules visibles : un carre de
 * 5 x 5 autour de la camera, filtre selon le cap (liste en 501CC0) ; FF8450
 * envoie les modeles de ces cellules a la liste d affichage (FF84A2, un
 * modele = une entree op 1). Au-dela de 2 cellules, rien : c est le
 * « pop-in » du jeu.
 *
 * On surcharge FF8450 : l original d abord, a l identique ; puis, si
 * vr_distance > 0, les cellules supplementaires devant la camera jusqu a
 * vr_distance cellules. Tout ce que cela touche hors de la liste d affichage
 * est remis en etat (registres, drapeaux, compteur de polygones 5011A0 et sa
 * limite 5011B0, compteur 501124) : la logique du jeu ne voit rien. */
#include "v60hal.h"
#include "vr.h"
#include <string.h>
#include <math.h>

void fn_FF8450_orig(void);
void fn_FF84A2(void);
extern void (*v60_crochet_FF8450)(void);
int vr_distance = 0;                   /* rayon en cellules ; 0 = jeu d origine */
unsigned vr_distance_ajouts;           /* cellules ajoutees a la derniere image */

static float f32(uint32_t u){ float f; memcpy(&f, &u, 4); return f; }
static int cellule(float v){ return ((int)v + 0x400) >> 7; }   /* cvt.sw, +0x400, >> 7 */

static void crochet(void){
    uint32_t r25 = R[25];
    int cx = cellule(f32(Rd32(r25 + 0x1E))), cz = cellule(f32(Rd32(r25 + 0x26)));
    fn_FF8450_orig();
    vr_distance_ajouts = 0;
    if (vr_distance <= 2 || cx < 0 || cx > 15 || cz < 0 || cz > 15) return;

    /* etat a restituer */
    uint32_t Rs[32]; memcpy(Rs, R, sizeof Rs);
    uint8_t z = FZ, s = FS, o = FOV, c = FCY;
    uint32_t a0 = Rd32(0x5011A0), b0 = Rd32(0x5011B0), c124 = Rd32(0x501124);

    /* cellules deja choisies par le jeu, et direction moyenne = vers l avant */
    uint8_t deja[256] = {0};
    int n = Rd8(0x501CC0); float fx = 0, fz = 0;
    for (int i = 0; i < n; i++){
        int cel = Rd8(0x501CC1 + i); deja[cel] = 1;
        fx += (float)((cel & 15) - cx); fz += (float)((cel >> 4) - cz);
    }
    float nf = sqrtf(fx*fx + fz*fz);
    if (nf < 0.5f) goto fin;                 /* pas de direction fiable */
    fx /= nf; fz /= nf;

    /* 5011B0 : limite du budget de polygones, recopiee aussi comme 4e mot de
       l entree (nombre maximal de polygones du modele, < 0x1000000) */
    W32(0x5011B0, 0x10000);
    uint32_t tbl = Rd32(0x501948);
    uint32_t base = Rd32(0x5017F4) & 0xFFFF0000u;
    int R2 = vr_distance * vr_distance;
    for (int dz = -vr_distance; dz <= vr_distance; dz++)
        for (int dx = -vr_distance; dx <= vr_distance; dx++){
            int x = cx + dx, y = cz + dz;
            if (x < 0 || x > 15 || y < 0 || y > 15) continue;
            int d2 = dx*dx + dz*dz;
            if (d2 > R2) continue;
            int cel = y*16 + x;
            if (deja[cel]) continue;
            /* devant la camera : cone d environ +-70 degres, une cellule de marge */
            float d = sqrtf((float)d2), av = dx*fx + dz*fz;
            if (av < 0.34f*d - 1.0f) continue;
            uint32_t liste = Rd32(tbl + 4u*(uint32_t)cel);
            if (!liste || !Rd32(liste)) continue;
            if (Rd32(0x5017F4) - base > 0xE000u) goto fin;   /* liste d affichage presque pleine */
            R[0] = liste;
            SPREG -= 4; W32(SPREG, 0xFF846Fu);
            fn_FF84A2();
            SPREG += 4;
            vr_distance_ajouts++;
        }
fin:
    W32(0x5011A0, a0); W32(0x5011B0, b0); W32(0x501124, c124);
    memcpy(R, Rs, sizeof Rs);
    FZ = z; FS = s; FOV = o; FCY = c;
}

void vr_distance_init(void){ v60_crochet_FF8450 = crochet; }
