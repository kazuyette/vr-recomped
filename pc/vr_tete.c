/* Frontal sans fenetre : fait tourner le jeu depuis la mise sous tension avec
 * un script d entrees, ecrit des images choisies et mesure la cadence.
 *   vr_tete <donnees> <trames> [script] [trame:image.ppm ...] */
#include "vr.h"
#include "vr_gameshare.h"
#include "version.h"
#include "son/vr_son.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static unsigned FIN; static uint8_t RGB[VR_LARG*VR_HAUT*3];
static unsigned ST[4096]; static uint8_t SP_[4096], SV[4096]; static unsigned NS;
static unsigned IT[64]; static const char *IN_[64]; static unsigned NI;
static double t0, t_rendu;
/* "N:fichier" : N en chiffres puis deux-points (un chemin E:\\... n en est pas un) */
static const char *spec_image(const char *a, unsigned *n){
    char *q; unsigned long v = strtoul(a, &q, 10);
    if (q == a || *q != ':') return 0;
    *n = (unsigned)v; return q + 1;
}
#ifdef TIME_UTC
static double maintenant(void){ struct timespec t; timespec_get(&t, TIME_UTC); return t.tv_sec + t.tv_nsec*1e-9; }
#else   /* older mingw-w64 runtimes */
static double maintenant(void){ return (double)clock() / CLOCKS_PER_SEC; }
#endif

#include <math.h>
/* premiere matrice de vue (op 0xb) de la liste affichee : cap de la camera */
static void afficher_cap(unsigned tr){
    const uint16_t *d = (const uint16_t *)(vr_memoire() + (vr_liste_affichee() ? 0x610000 : 0x600000));
    #define RI(a) ((uint32_t)d[(a) & 0x7FFF] | ((uint32_t)d[((a)+1) & 0x7FFF] << 16))
    int o = 0;
    for (int n = 0; n < 4000 && o < 0x8000; n++){
        uint32_t t = RI(o);
        if (t == 0) o += 2;
        else if (t == 1 || t == 0x41) o += 8;
        else if (t == 2){ o += 18; for (;;){ uint32_t fl = RI(o+2); if (!(fl & 3)) break; o += ((fl & 3) == 2) ? 12 : 20; if (o > 0x8000) break; } o += 4; }
        else if (t == 3) o += 16;
        else if (t == 4) o += 6 + (RI(o+4)+1)*2;
        else if (t == 5 || t == 6) o += 6 + RI(o+4)*2;
        else if (t == 7 || t == 8) o += 4;
        else if (t == 9 || t == 0xc) o += 6;
        else if (t == 0xa) o += 8;
        else if (t == 0xb){
            float m[12]; for (int i = 0; i < 12; i++){ uint32_t u = RI(o+2+2*i); memcpy(&m[i], &u, 4); }
            float n = sqrtf(m[0]*m[0] + m[1]*m[1] + m[2]*m[2]);
            if (n > 0.5f) printf("CAP %u %.2f\n", tr, atan2f(m[2], m[0]) * 57.29578f);
            o += 26;
        }
        else return;
    }
}
/* son : VRSON=fichier.wav rend la sortie de la carte son, VRSONLOG=1 liste
   les octets envoyes par le V60 */
static FILE *WAV; static int wav_n;
static void wav_entete(FILE *f, int n){
    int oct = n * 4, v; short s;
    fwrite("RIFF", 1, 4, f); v = 36 + oct; fwrite(&v, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f);
    v = 16; fwrite(&v, 4, 1, f); s = 1; fwrite(&s, 2, 1, f); s = 2; fwrite(&s, 2, 1, f);
    v = VR_SON_TAUX; fwrite(&v, 4, 1, f); v = VR_SON_TAUX * 4; fwrite(&v, 4, 1, f);
    s = 4; fwrite(&s, 2, 1, f); s = 16; fwrite(&s, 2, 1, f); fwrite("data", 1, 4, f); fwrite(&oct, 4, 1, f);
}
static void son_octet(uint8_t v){
    if (getenv("VRSONLOG")) printf("SON %u %02X\n", vr_trame(), v);
    vr_son_octet(v);
}
static void son_fin(void){ if (WAV){ fseek(WAV, 0, SEEK_SET); wav_entete(WAV, wav_n); fclose(WAV); WAV = 0; } }
/* VRARR=1 : le script et VRPOKE sont en arrivees (FE11FF), pas en trames ;
   la triche temps infini (pseudo-port FE) s applique a chaque arrivee.
   Meme horloge que les captures MAME (v60/saisie_nom.lua). */
static int ARR, TRICHE_ARR;
extern unsigned vr_arrivees;
extern void (*vr_rappel_arrivee)(unsigned);
void vr_temps_infini_appliquer(void);
static void poke(unsigned quand){
    const char *e = getenv("VRPOKE");
    while (e && *e){ unsigned t, a, v; if (sscanf(e, "%u:%x:%x", &t, &a, &v) == 3 && t == quand) vr_memoire()[a] = (uint8_t)v;
                     e = strchr(e, ','); if (e) e++; }
}
static void arrivee(unsigned n){
    for (unsigned i = 0; i < NS; i++) if (ST[i] == n){
        if (SP_[i] == 0xFE) TRICHE_ARR = SV[i];
        else vr_entrees[SP_[i] >> 1] = SV[i];
    }
    poke(n);
    if (TRICHE_ARR) vr_temps_infini_appliquer();
}
/* VROBJ=1 : liste des objets (op 1/0x41) de la liste affichee, avec la
   translation de la derniere matrice (op 0xb) : "O trame poly taille tx ty tz" */
static void lister_objets(unsigned tr){
    const uint16_t *d = (const uint16_t *)(vr_memoire() + (vr_liste_affichee() ? 0x610000 : 0x600000));
    int o = 0; float m[12] = {0};
    for (int n = 0; n < 8000 && o < 0x8000; n++){
        uint32_t t = RI(o);
        if (t == 0) o += 2;
        else if (t == 1 || t == 0x41){ printf("O %u %X %X %.1f %.1f %.1f\n", tr, (unsigned)RI(o+4), (unsigned)RI(o+6), m[9], m[10], m[11]); o += 8; }
        else if (t == 2){ o += 18; for (;;){ uint32_t fl = RI(o+2); if (!(fl & 3)) break; o += ((fl & 3) == 2) ? 12 : 20; if (o > 0x8000) break; } o += 4; }
        else if (t == 3) o += 16;
        else if (t == 4) o += 6 + (RI(o+4)+1)*2;
        else if (t == 5 || t == 6) o += 6 + RI(o+4)*2;
        else if (t == 7 || t == 8) o += 4;
        else if (t == 9 || t == 0xc) o += 6;
        else if (t == 0xa) o += 8;
        else if (t == 0xb){ for (int i = 0; i < 12; i++){ uint32_t u = RI(o+2+2*i); memcpy(&m[i], &u, 4); } o += 26; }
        else return;
    }
}
void vr_frontal_trame(void){
    if (getenv("VROBJ")) lister_objets(vr_trame());
    if (getenv("VRCRC") && vr_trame() == (unsigned)atoi(getenv("VRCRC"))) printf("CRC reglages coherent : %d\n", vr_reglages_coherents());
    if (getenv("VRLIEN") && vr_trame() % 100 == 0) printf("LIEN %u %s (recues %u, manques %u, doubles %u)\n", vr_trame(), vr_reseau_etat, vr_reseau_recues, vr_reseau_manques, vr_reseau_doubles);
#ifdef _WIN32
    if (getenv("VRLIEN")){ extern __declspec(dllimport) void __stdcall Sleep(unsigned long); Sleep(2); }
#else
    if (getenv("VRLIEN")){ struct timespec ts = { 0, 2000000 }; nanosleep(&ts, 0); }
#endif   /* ~500 i/s : les deux bornes avancent ensemble */
    if (getenv("VRDISTLOG") && vr_trame() % 250 == 0) printf("DIST %u ajouts %u\n", vr_trame(), vr_distance_ajouts);
    if (WAV){ static int16_t b[2048]; int n = vr_son_trame(b); fwrite(b, 4, (size_t)n, WAV); wav_n += n; }
    if (getenv("VRCAP")) afficher_cap(vr_trame());
    unsigned tr = vr_trame();
    if (getenv("VRCARTE")) printf("C %u %u\n", tr, vr_arrivees);
    if (!ARR){
      for (unsigned i = 0; i < NS; i++) if (ST[i] == tr + 1){
        if (SP_[i] == 0xFE) vr_temps_infini = SV[i];        /* pseudo-port : triche temps infini */
        else vr_entrees[SP_[i] >> 1] = SV[i];
      }
      poke(tr);        /* VRPOKE=trame:adresse:octet[,...] : ecrit un octet en memoire (outil) */
      /* VRAPPEL=trame:adresse : appelle une fonction V60 (bsr) a cette trame,
         registres et drapeaux sauvegardes -- banc d essai d une fonction
         qu aucun scenario n atteint */
      { static int lu; static unsigned ta, aa;
        if (!lu){ lu = 1; const char *e = getenv("VRAPPEL"); if (e) sscanf(e, "%u:%x", &ta, &aa); }
        if (aa && tr == ta){
            extern uint32_t R[32]; extern uint8_t FCY, FOV, FS, FZ;
            void v60_call_indirect(uint32_t);
            uint32_t r[32]; memcpy(r, R, sizeof r); uint8_t f[4] = { FCY, FOV, FS, FZ };
            R[31] -= 4; memset(vr_memoire() + (R[31] & 0xFFFFFF), 0, 4);
            v60_call_indirect(aa);
            memcpy(R, r, sizeof r); FCY = f[0]; FOV = f[1]; FS = f[2]; FZ = f[3];
            printf("APPEL %X a la trame %u fait\n", aa, tr);
        } }
    }
    int dessine = 0;
    for (unsigned i = 0; i < NI; i++) if (IT[i] == tr){
        dessine = 1;
        double a = maintenant();
        vr_rendu(vr_memoire(), vr_liste_affichee(), vr_rendu3d_actif(), RGB);
        t_rendu += maintenant() - a;
        FILE *f = fopen(IN_[i], "wb");
        fprintf(f, "P6\n%d %d\n255\n", VR_LARG, VR_HAUT); fwrite(RGB, 1, sizeof RGB, f); fclose(f);
        printf("trame %u -> %s (liste %d, 3D %d)\n", tr, IN_[i], vr_liste_affichee(), vr_rendu3d_actif());
    }
    { static int lu; static unsigned fr; static char pre[512];
      if (!lu){ lu = 1; const char *e = getenv("VRGPU"); if (e){ const char *c = spec_image(e, &fr); if (c) snprintf(pre, sizeof pre, "%s", c); else fr = 0; } }
      if (fr && tr == fr && !dessine){
          static uint32_t fond[VR_LARG*VR_HAUT], tete[VR_LARG*VR_HAUT], rampe[64*32];
          vr_rendu_rt_actif(1);
          const vr_sommet *t; int n = vr_rendu_gpu(vr_memoire(), vr_liste_affichee(), vr_rendu3d_actif(), fond, tete, &t);
          vr_rendu_rampe(vr_memoire(), rampe);
          char nom[600]; FILE *f;
          snprintf(nom, sizeof nom, "%s_fond.rgba", pre); f = fopen(nom, "wb"); fwrite(fond, 4, VR_LARG*VR_HAUT, f); fclose(f);
          snprintf(nom, sizeof nom, "%s_tete.rgba", pre); f = fopen(nom, "wb"); fwrite(tete, 4, VR_LARG*VR_HAUT, f); fclose(f);
          snprintf(nom, sizeof nom, "%s_rampe.rgba", pre); f = fopen(nom, "wb"); fwrite(rampe, 4, 64*32, f); fclose(f);
          snprintf(nom, sizeof nom, "%s_tri.bin", pre); f = fopen(nom, "wb"); fwrite(t, sizeof *t, (size_t)n, f); fclose(f);
          printf("GPU trame %u : %d sommets\n", tr, n);
          { const vr_rt_tri *rt; const vr_rt_lot *L; int nl, tr_; int nt = vr_rendu_rt_scene(&rt, &L, &nl, &tr_);
            snprintf(nom, sizeof nom, "%s_rt.bin", pre); f = fopen(nom, "wb"); fwrite(rt, sizeof *rt, (size_t)nt, f); fclose(f);
            snprintf(nom, sizeof nom, "%s_lots.bin", pre); f = fopen(nom, "wb"); fwrite(L, sizeof *L, (size_t)nl, f); fclose(f);
            printf("RT : %d triangles, %d lots, trace %d\n", nt, nl, tr_);
            for (int l = 0; l < nl; l++)
                printf("  lot %d : tri %d+%d som %d+%d  xc %.1f yc %.1f zoom %.1f %.1f view %.1f %.1f  fen %.0f..%.0f x %.0f..%.0f  lum %.3f %.3f %.3f\n",
                       l, L[l].t0, L[l].tn, L[l].s0, L[l].sn, L[l].xc, L[l].yc, L[l].zoomx, L[l].zoomy, L[l].viewx, L[l].viewy,
                       L[l].x1, L[l].x2, L[l].y1, L[l].y2, L[l].lx, L[l].ly, L[l].lz); }
          dessine = 1;
      } }
    if (!dessine && vr_rendu3d_actif()) vr_rendu_envois(vr_memoire(), vr_liste_affichee());
    { static int lu; static unsigned fr; static char nom[512];
      if (!lu){ lu = 1; const char *e = getenv("VRRAM"); if (e){ const char *c = spec_image(e, &fr); if (c) snprintf(nom, sizeof nom, "%s", c); else fr = 0; } }
      if (fr && tr == fr){ FILE *f = fopen(nom, "wb"); fwrite(vr_memoire() + 0x400000, 1, 0x600000, f); fclose(f); } }
    if (tr >= FIN){
        double t = maintenant() - t0;
        printf("%u trames en %.2f s : %.2f ms par trame hors rendu (temps reel : 16,7 ms)\n",
               FIN, t, 1000.0*(t - t_rendu)/FIN);
        son_fin();
        exit(0);
    }
}

#if defined(VR_ESSAI) && defined(VR_JEU_EXTERNE)
static void essai_progres(void *u, int pct, const char *m){ (void)u; if (pct >= 0) printf("gen %3d %% %s\n", pct, m); }
#endif
int main(int argc, char **argv){
#ifdef VR_ESSAI
    /* essai sous Windows, lance sans arguments utiles : donnees a cote de
       l executable, 3200 trames avec le script de reference, une image */
    static char d[1024], sc[1100], im[1100], *av[6];
    snprintf(d, sizeof d, "%s", argv[0]);
    { char *q = strrchr(d, '\\'); if (!q) q = strrchr(d, '/'); if (q) *q = 0; else strcpy(d, "."); }
    strcat(d, "/donnees");
    snprintf(sc, sizeof sc, "%s/entrees_essai.txt", d);
    snprintf(im, sizeof im, "3100:%s/essai_3100.ppm", d);
    av[0] = argv[0]; av[1] = d; av[2] = "3200"; av[3] = sc; av[4] = im; av[5] = 0;
    argc = 5; argv = av;
    freopen(strcat(strcpy(im + 600, d), "/essai.txt"), "w", stdout);
#ifdef VR_JEU_EXTERNE
    /* essai_gen.txt (path of vr.zip): test of the first-start generation (vr_gen.c) */
    { char z[1200] = "", e[1100]; snprintf(e, sizeof e, "%s/essai_gen.txt", d);
      FILE *f = fopen(e, "r");
      if (f){ if (!fgets(z, sizeof z, f)) z[0] = 0; fclose(f); z[strcspn(z, "\r\n")] = 0; }
      if (z[0]){
          int vr_gen_lancer(const char *, const char *, const char *, const char *,
                            void (*)(void *, int, const char *), void *, char *, size_t);
          char x[1024], err[1600]; snprintf(x, sizeof x, "%s", d);
          char *q = strrchr(x, '/'); if (q) *q = 0;          /* d = <exe folder>/donnees */
          double t0 = maintenant();
          int r = vr_gen_lancer(x, z, d, VR_VERSION_FULL, essai_progres, 0, err, sizeof err);
          printf("generation : %s en %.1f s%s%s\n", r ? "ECHEC" : "ok", maintenant() - t0, r ? "\n" : "", r ? err : "");
          if (r) return 1;
      } }
#endif
#endif
    if (argc < 3){ fprintf(stderr, "usage : %s <donnees> <trames> [script] [trame:image.ppm ...]\n", argv[0]); return 1; }
    FIN = (unsigned)atoi(argv[2]);
    int k = 3;
    unsigned bidon;
    if (argc > 3 && !spec_image(argv[3], &bidon)){
        FILE *f = fopen(argv[3], "r"); char l[256]; unsigned t, p, v;
        while (f && fgets(l, sizeof l, f) && NS < 4096)
            if (l[0] != '#' && sscanf(l, "%u %X %X", &t, &p, &v) == 3){ ST[NS] = t; SP_[NS] = (uint8_t)p; SV[NS] = (uint8_t)v; NS++; }
        if (f) fclose(f);
        k = 4;
    }
    for (; k < argc && NI < 64; k++){
        const char *c = spec_image(argv[k], &IT[NI]); if (!c) continue;
        IN_[NI] = c; NI++;
    }
    /* outil : NVRAM de reference (ou VRNVRAM=fichier), jamais reecrite */
    static char nv[1200]; snprintf(nv, sizeof nv, "%s/nvram_ref.bin", argv[1]);
    vr_nvram_fichier = getenv("VRNVRAM") ? getenv("VRNVRAM") : nv;
    vr_nvram_active = 0;
    /* VRROMSET=vr.zip : ROM files read in place from the MAME set (vr_romset.c) instead of donnees/ */
    if (getenv("VRROMSET")){
        extern int vr_romset_ouvrir(const char *); extern const char *vr_romset_erreur(void); extern void *vr_romset_fichier(const char *, size_t *);
        if (!vr_romset_ouvrir(getenv("VRROMSET"))){ fprintf(stderr, "jeu de ROM : %s\n", vr_romset_erreur()); return 1; }
        vr_fichier_memoire = vr_romset_fichier;
        if (!getenv("VRNVRAM")) vr_nvram_fichier = 0;      /* nvram.bin absent : NVRAM vierge du jeu de ROM */
    }
    if (vr_machine_init(argv[1]) || vr_rendu_init(argv[1])){ fprintf(stderr, "donnees incompletes dans %s\n", argv[1]); return 1; }
    { const char *e = getenv("VRSON");
      if (e || getenv("VRSONLOG")){
          extern void (*vr_rappel_son)(uint8_t);
          if (vr_son_init(argv[1])) fprintf(stderr, "carte son : donnees absentes\n");
          vr_rappel_son = son_octet;
          if (e && (WAV = fopen(e, "wb"))) wav_entete(WAV, 0);
      } }
    if (getenv("VRDIST")) vr_distance = atoi(getenv("VRDIST"));
    if (getenv("VRAVANCE")) vr_reseau_avance = atoi(getenv("VRAVANCE"));   /* master frames in flight */
    /* VRLIEN=role:port_local:hote:port_distant[:mode] (role 1 maitre, 2
       esclave ; mode 0 simple -- hote "auto" = recherche par balise -- ou
       1 anneau MAME) */
    { const char *e = getenv("VRLIEN");
      if (e){ int role = 0; char h[128] = "auto";
        if (sscanf(e, "%d:%d:%127[^:]:%d:%d", &role, &vr_reseau_port_local, h, &vr_reseau_port_distant, &vr_reseau_mode) >= 1){
            snprintf(vr_reseau_hote, sizeof vr_reseau_hote, "%s", h);
            vr_reseau_actif = 1; vr_reglages_depuis_eeprom(); vr_reglage_ecrire(0x0C, role);   /* settings image first */
        } } }
    /* VRGS=1: join a RecompDroid Gameshare session like the PC launcher (vr_gameshare.c); VRGS_PORTS=local:remote
       for several runners on one machine (phones use 15112) */
    if (getenv("VRGS")){
        vrgs_session ss[8]; int n = vrgs_find("virtuaracing", ss, 8, 1500);
        if (n < 1){ fprintf(stderr, "gameshare: no session\n"); return 1; }
        vrgs_start st; char err[200];
        int r = vrgs_join(&ss[0], VR_VERSION, "vr_tete", &st, 0, 0, err, sizeof err);
        if (r){ fprintf(stderr, "gameshare: %s (%d)\n", err, r); return 1; }
        fprintf(stderr, "gameshare: cabinet %d of %d, next %s (host %s)\n", st.id, st.count, st.next, ss[0].host);
        vr_reseau_port_local = vr_reseau_port_distant = 15112;
        if (getenv("VRGS_PORTS")) sscanf(getenv("VRGS_PORTS"), "%d:%d", &vr_reseau_port_local, &vr_reseau_port_distant);
        snprintf(vr_reseau_hote, sizeof vr_reseau_hote, "%s", st.next); vr_reseau_mode = st.count == 2 ? 0 : 1;
        vr_reseau_actif = 1; vr_reglages_depuis_eeprom(); vr_reglage_ecrire(0x0C, st.id == 1 ? 1 : 2);
    }
    { const char *e = getenv("VRCRC"); if (e){ static unsigned t; t = (unsigned)atoi(e); (void)t; } }
    if (getenv("VRARR")){ ARR = 1; vr_rappel_arrivee = arrivee; }
    t0 = maintenant();
    vr_machine_lancer();
    return 0;
}
