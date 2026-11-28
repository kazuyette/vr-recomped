/* Virtua Racing, recompile pour PC : carte son Model 1.
 *
 * Meme architecture que segam1audio (MAME) : 68000 a 10 MHz (Musashi), UART
 * i8251 recevant les octets de commande du V60 (C40000 cote V60), IRQ2 du
 * 68000 tant qu un octet attend ; deux MultiPCM a 10 MHz/224 = 44 642,857 Hz
 * (banques C50000/C70000), un YM3438 a 8 MHz (55 555 Hz). Melange MAME :
 * YM 0,30, MultiPCM 0,5 chacun. Le 68000 avance par tranches de 224 cycles,
 * une par echantillon MultiPCM ; la sortie est reechantillonnee a 48 kHz. */
#include "vr_son.h"
#include "vr_mpcm.h"
#include "musashi/m68k.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void vr_ym_init(void);
void vr_ym_ecrire(unsigned offset, uint8_t v);
uint8_t vr_ym_lire(unsigned offset);
void vr_ym_echantillon(int32_t *g, int32_t *d);

static uint8_t ROM[0x40000], RAM[0x10000];
static uint8_t *PCM1, *PCM2;
static vr_mpcm MP1, MP2;
static int pret;
static float VOLUME = 1.0f;

/* ---- UART : file des octets venus du V60 ----------------------------- */
#define FILE_N 4096
static uint8_t FIL[FILE_N]; static unsigned fil_t, fil_q;   /* tete, queue */
static int rx_pret; static uint8_t rx_donnee;
static int rx_attente;         /* echantillons avant l octet suivant */
void vr_son_octet(uint8_t v){
    if (fil_q - fil_t < FILE_N) FIL[(fil_q++) % FILE_N] = v;
}
static void uart_tic(void){
    if (rx_attente > 0){ rx_attente--; return; }
    if (!rx_pret && fil_t != fil_q){
        rx_donnee = FIL[(fil_t++) % FILE_N];
        rx_pret = 1;
        rx_attente = 14;        /* ~10 bits a 31 250 bauds = 320 us */
        m68k_set_irq(2);
    }
}

/* ---- bus du 68000 -------------------------------------------------- */
static unsigned lire8(unsigned a){
    a &= 0xFFFFFF;
    if (a < 0x40000) return ROM[a];
    if (a >= 0x80000 && a < 0xA0000) return ROM[a - 0x80000 + 0x20000];
    if (a >= 0xF00000 && a < 0xF10000) return RAM[a - 0xF00000];
    if (a == 0xC20001){ if (rx_pret){ rx_pret = 0; m68k_set_irq(0); } return rx_donnee; }
    if (a == 0xC20003) return 0x85 | (rx_pret ? 2 : 0);    /* DSR, TxE, TxRDY */
    if (a >= 0xD00000 && a < 0xD00008 && (a & 1)) return vr_ym_lire((a - 0xD00000) >> 1);
    return 0;                     /* MultiPCM : jamais occupe */
}
static void ecrire8(unsigned a, unsigned v){
    a &= 0xFFFFFF; v &= 0xFF;
    if (a >= 0xF00000 && a < 0xF10000){ RAM[a - 0xF00000] = (uint8_t)v; return; }
    if (!(a & 1)) return;         /* peripheriques sur l octet bas */
    if (a >= 0xC40000 && a < 0xC40008){ vr_mpcm_ecrire(&MP1, (a - 0xC40000) >> 1, (uint8_t)v); return; }
    if (a >= 0xC60000 && a < 0xC60008){ vr_mpcm_ecrire(&MP2, (a - 0xC60000) >> 1, (uint8_t)v); return; }
    if (a == 0xC50001){ vr_mpcm_banque(&MP1, v & 3); return; }
    if (a == 0xC70001){ vr_mpcm_banque(&MP2, v & 3); return; }
    if (a >= 0xD00000 && a < 0xD00008){ vr_ym_ecrire((a - 0xD00000) >> 1, (uint8_t)v); return; }
}
unsigned int m68k_read_memory_8(unsigned int a){ return lire8(a); }
unsigned int m68k_read_memory_16(unsigned int a){ return (lire8(a) << 8) | lire8(a + 1); }
unsigned int m68k_read_memory_32(unsigned int a){ return (m68k_read_memory_16(a) << 16) | m68k_read_memory_16(a + 2); }
void m68k_write_memory_8(unsigned int a, unsigned int v){ ecrire8(a, v); }
void m68k_write_memory_16(unsigned int a, unsigned int v){ ecrire8(a, v >> 8); ecrire8(a + 1, v); }
void m68k_write_memory_32(unsigned int a, unsigned int v){ m68k_write_memory_16(a, v >> 16); m68k_write_memory_16(a + 2, v); }
unsigned int m68k_read_disassembler_8(unsigned int a){ return lire8(a); }
unsigned int m68k_read_disassembler_16(unsigned int a){ return m68k_read_memory_16(a); }
unsigned int m68k_read_disassembler_32(unsigned int a){ return m68k_read_memory_32(a); }

/* ---- chargement -------------------------------------------------------- */
extern void *(*vr_fichier_memoire)(const char *nom, size_t *taille);   /* vr_machine.c */
static uint8_t *charger(const char *dos, const char *nom, uint32_t taille, uint8_t *dest){
    if (vr_fichier_memoire){
        size_t n = 0; uint8_t *p = (uint8_t *)vr_fichier_memoire(nom, &n);
        if (p){ if (n < taille){ free(p); return 0; } if (!dest) return p; memcpy(dest, p, taille); free(p); return dest; }
    }
    char c[1200]; snprintf(c, sizeof c, "%s/%s", dos, nom);
    FILE *f = fopen(c, "rb"); if (!f) return 0;
    if (!dest) dest = (uint8_t *)malloc(taille);
    size_t n = fread(dest, 1, taille, f); fclose(f);
    return n == taille ? dest : 0;
}
int vr_son_init(const char *dos){
    if (!charger(dos, "son_68k.bin", sizeof ROM, ROM)) return -1;
    PCM1 = charger(dos, "son_pcm1.bin", 0x400000, 0);
    PCM2 = charger(dos, "son_pcm2.bin", 0x400000, 0);
    if (!PCM1 || !PCM2) return -2;
    vr_mpcm_init(&MP1, PCM1, 0x400000);
    vr_mpcm_init(&MP2, PCM2, 0x400000);
    vr_ym_init();
    m68k_init();
    m68k_set_cpu_type(M68K_CPU_TYPE_68000);
    m68k_pulse_reset();
    pret = 1;
    return 0;
}
void vr_son_volume(float v){ VOLUME = v; }

/* ---- une trame ------------------------------------------------------------ */
#define PCM_HZ (10000000.0 / 224.0)
#define YM_HZ  (8000000.0 / 144.0)
static double ym_phase;                 /* position YM relative a l echantillon PCM */
static int32_t ym_prec[2], ym_cour[2];
static double sortie_phase;             /* reechantillonnage vers 48 kHz */
static float  prec_g, prec_d;
static double reste_pcm;
int vr_son_trame(int16_t *sortie){
    if (!pret) return 0;
    double a_faire = PCM_HZ / VR_TRAME_HZ + reste_pcm;
    int n = (int)a_faire; reste_pcm = a_faire - n;
    int produits = 0;
    const double pas_sortie = PCM_HZ / VR_SON_TAUX;       /* < 1 */
    for (int i = 0; i < n; i++){
        uart_tic();
        m68k_execute(224);
        /* YM : on genere les echantillons a 55,5 kHz jusqu a l instant courant */
        ym_phase += YM_HZ / PCM_HZ;
        while (ym_phase >= 1.0){
            ym_prec[0] = ym_cour[0]; ym_prec[1] = ym_cour[1];
            vr_ym_echantillon(&ym_cour[0], &ym_cour[1]);
            ym_phase -= 1.0;
        }
        float fy = (float)ym_phase;
        float yg = ym_prec[0] + (ym_cour[0] - ym_prec[0]) * fy;
        float yd = ym_prec[1] + (ym_cour[1] - ym_prec[1]) * fy;
        int32_t g1, d1, g2, d2;
        vr_mpcm_echantillon(&MP1, &g1, &d1);
        vr_mpcm_echantillon(&MP2, &g2, &d2);
        #define BORNE(x) if (x > 32767) x = 32767; else if (x < -32768) x = -32768
        BORNE(g1); BORNE(d1); BORNE(g2); BORNE(d2);      /* put_int_clamp de MAME */
        float g = (0.30f * yg + 0.5f * g1 + 0.5f * g2) * VOLUME;
        float d = (0.30f * yd + 0.5f * d1 + 0.5f * d2) * VOLUME;
        /* sortie 48 kHz : interpolation lineaire entre prec et courant */
        while (sortie_phase < 1.0 && produits < 1024){
            float t = (float)sortie_phase;
            float sg = prec_g + (g - prec_g) * t, sd = prec_d + (d - prec_d) * t;
            if (sg > 32767) sg = 32767; if (sg < -32768) sg = -32768;
            if (sd > 32767) sd = 32767; if (sd < -32768) sd = -32768;
            sortie[2 * produits] = (int16_t)sg; sortie[2 * produits + 1] = (int16_t)sd;
            produits++;
            sortie_phase += pas_sortie;
        }
        sortie_phase -= 1.0;
        prec_g = g; prec_d = d;
    }
    return produits;
}
