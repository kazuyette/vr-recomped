/* Game code loader (build option VR_JEU_EXTERNE; the game code itself is compiled with VR_JEU_TCC).
 *
 * The V60 program translated to C (recomp/gen_all_pc.c) is derived from SEGA's
 * code: an executable that contains it cannot be published. With VR_JEU_EXTERNE the
 * executable does not contain it. The translated C is produced on the player's
 * machine from the player's ROM set, and compiled here in memory with libtcc
 * (TinyCC) at every start (about 0.3 s for 7 MB of C).
 *
 * Interface between the two sides (see `nm` of gen.o):
 *  - the game code calls the runtime: memory (MEM, R, flags), I/O and helpers,
 *    all given to libtcc with tcc_add_symbol (table SYMBOLES);
 *  - the runtime calls the game code through five entry points (the fifth gives
 *    the TGP microprogram, tgp_prog.h, compiled in the same unit), wrappers below
 *    around pointers taken with tcc_get_symbol (table ENTREES).
 * The headers the translated C includes (v60hal.h, pclog.h) are put inline from
 * texts built into the executable (vr_jeu_entetes.h, made by construire.sh), so
 * no header folder is needed next to the program, and no system header either
 * (v60hal.h declares what it uses itself under VR_JEU_TCC).
 */
#ifdef VR_JEU_EXTERNE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "v60hal.h"
#include "tgp.h"
#include "libtcc.h"
#include "vr_jeu_entetes.h"     /* VR_ENTETE_V60HAL, VR_ENTETE_PCLOG, VR_ENTETE_TGP */

/* ---- runtime -> game code ---- */
extern uint32_t V60_PC;
void vr_pc_guet(uint32_t a);
void (*v60_crochet_FF8450)(void) = 0;   /* defined here: the game code refers to it (pcgen.py) */

static void *f_memcpy(void *d, const void *s, size_t n){ return memcpy(d, s, n); }
static void *f_memset(void *d, int c, size_t n){ return memset(d, c, n); }
static void *f_memmove(void *d, const void *s, size_t n){ return memmove(d, s, n); }
static float f_roundf(float x){ return roundf(x); }
static float f_floorf(float x){ return floorf(x); }
static float f_ceilf(float x){ return ceilf(x); }
static float f_truncf(float x){ return truncf(x); }

static const struct { const char *nom; const void *adr; } SYMBOLES[] = {
    { "MEM", MEM }, { "R", R }, { "FCY", &FCY }, { "FOV", &FOV }, { "FS", &FS }, { "FZ", &FZ },
    { "TKCW", &TKCW }, { "PSWCTL", &PSWCTL }, { "V60_PC", &V60_PC },
    { "IOR8", (const void *)IOR8 }, { "IOR32", (const void *)IOR32 }, { "IOW8", (const void *)IOW8 },
    { "v60_brkv", (const void *)v60_brkv }, { "v60_halt", (const void *)v60_halt },
    { "v60_ldpr", (const void *)v60_ldpr }, { "v60_stub", (const void *)v60_stub },
    { "v60_unknown_target", (const void *)v60_unknown_target },
    { "v60_ecriture", (const void *)v60_ecriture }, { "v60_volatile_read", (const void *)v60_volatile_read },
    { "vr_pc_guet", (const void *)vr_pc_guet }, { "v60_crochet_FF8450", &v60_crochet_FF8450 },
    { "memcpy", (const void *)f_memcpy }, { "memset", (const void *)f_memset }, { "memmove", (const void *)f_memmove },
    { "roundf", (const void *)f_roundf }, { "floorf", (const void *)f_floorf },
    { "ceilf", (const void *)f_ceilf }, { "truncf", (const void *)f_truncf },
};

/* ---- game code -> runtime ---- */
static void (*p_FE0000)(void), (*p_FF8450_orig)(void), (*p_FF84A2)(void);
static void (*p_appel)(uint32_t);
static const ins_t *(*p_tgp)(void);
const ins_t *vr_tgp_prog;               /* tgp.c runs this microprogram */
void fn_FE0000(void){ p_FE0000(); }
void fn_FF8450_orig(void){ p_FF8450_orig(); }
void fn_FF84A2(void){ p_FF84A2(); }
void v60_call_indirect(uint32_t a){ p_appel(a); }

static const struct { const char *nom; void **p; } ENTREES[] = {
    { "fn_FE0000", (void **)&p_FE0000 }, { "fn_FF8450_orig", (void **)&p_FF8450_orig },
    { "fn_FF84A2", (void **)&p_FF84A2 }, { "v60_call_indirect", (void **)&p_appel },
    { "vr_tgp_programme", (void **)&p_tgp },
};

static TCCState *ETAT;
static char ERREUR[512];
const char *vr_jeu_erreur(void){ return ERREUR; }

static void erreur_tcc(void *o, const char *m){
    (void)o;
    if (!ERREUR[0]) snprintf(ERREUR, sizeof ERREUR, "%s", m);
    fprintf(stderr, "tcc : %s\n", m);
}

/* replaces the first `#include "nom"` of src by texte; returns a new buffer */
static char *mettre_entete(char *src, const char *nom, const char *texte){
    char cle[64]; snprintf(cle, sizeof cle, "#include \"%s\"", nom);
    char *p = strstr(src, cle);
    if (!p) return src;
    size_t a = (size_t)(p - src), lc = strlen(cle), lt = strlen(texte), ls = strlen(src);
    char *n = malloc(ls - lc + lt + 1);
    if (!n) return src;
    memcpy(n, src, a); memcpy(n + a, texte, lt); memcpy(n + a + lt, p + lc, ls - a - lc + 1);
    free(src);
    return n;
}

/* Compiles the translated program: texte = gen_all_pc.c (n bytes), tgp = tgp_prog.h
   (the decoded TGP microprogram, tn bytes), in one unit. 0 = ready. */
int vr_jeu_charger(const char *texte, size_t n, const char *tgp, size_t tn){
    static const char ACCES[] = "\nconst ins_t *vr_tgp_programme(void){ return PROG; }\n";
    ERREUR[0] = 0;
    size_t le = strlen(VR_ENTETE_TGP);
    char *src = malloc(n + 1 + le + tn + sizeof ACCES);
    if (!src){ snprintf(ERREUR, sizeof ERREUR, "out of memory"); return -1; }
    char *q = src;
    memcpy(q, texte, n); q += n; *q++ = '\n';
    memcpy(q, VR_ENTETE_TGP, le); q += le;
    memcpy(q, tgp, tn); q += tn;
    memcpy(q, ACCES, sizeof ACCES);
    /* pclog.h first: v60hal.h's text does not include it */
    src = mettre_entete(src, "pclog.h", VR_ENTETE_PCLOG);
    src = mettre_entete(src, "v60hal.h", VR_ENTETE_V60HAL);
    TCCState *s = tcc_new();
    if (!s){ free(src); snprintf(ERREUR, sizeof ERREUR, "tcc_new failed"); return -1; }
    tcc_set_error_func(s, 0, erreur_tcc);
    /* signed char as on the PC builds (arm64 defaults to unsigned) */
    tcc_set_options(s, "-nostdinc -nostdlib -w -fsigned-char");
    tcc_define_symbol(s, "VR_JEU_TCC", "1");
    tcc_define_symbol(s, "AVEC_TGP", "1");
    tcc_define_symbol(s, "V60_VOLATILE", "1");
    tcc_define_symbol(s, "V60_ECRITURE", "1");
    tcc_define_symbol(s, "V60_PCJEU", "1");
    tcc_define_symbol(s, "V60_SANS_JOURNAL", "1");
    tcc_define_symbol(s, "VR_BIBLIO", "1");
    tcc_set_output_type(s, TCC_OUTPUT_MEMORY);
    int r = tcc_compile_string(s, src);
    free(src);
    if (r < 0) goto echec;
    for (size_t i = 0; i < sizeof SYMBOLES / sizeof *SYMBOLES; i++)
        tcc_add_symbol(s, SYMBOLES[i].nom, SYMBOLES[i].adr);
    if (tcc_relocate(s) < 0) goto echec;
    for (size_t i = 0; i < sizeof ENTREES / sizeof *ENTREES; i++){
        *ENTREES[i].p = tcc_get_symbol(s, ENTREES[i].nom);
        if (!*ENTREES[i].p){ snprintf(ERREUR, sizeof ERREUR, "missing entry point %s", ENTREES[i].nom); goto echec; }
    }
    vr_tgp_prog = p_tgp();
    ETAT = s;               /* kept for the whole run: the code lives in it */
    return 0;
echec:
    if (!ERREUR[0]) snprintf(ERREUR, sizeof ERREUR, "the translated program does not compile");
    tcc_delete(s);
    return -1;
}
#endif
