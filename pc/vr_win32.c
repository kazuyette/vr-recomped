/* Virtua Racing, recompile pour PC : frontal Windows.
 *
 * Rendu OpenGL (3D en triangles a la resolution de la fenetre, anticrenelage
 * multi-echantillons, eclairage lisse en option), repli logiciel, clavier,
 * manette XInput, son (carte son Model 1 emulee, waveOut 48 kHz), cadence
 * d origine 57,52 Hz calee sur l horloge audio. La machine appelle
 * vr_frontal_trame() a chaque balayage vertical : on y traite les messages,
 * on lit les commandes, on dessine et on attend la trame suivante.
 *
 * Clavier : fleches gauche/droite = volant, haut = accelerer, bas = freiner,
 *           A / Z = passer / retrograder, F1-F4 = vues, 5 = piece, 1 = depart,
 *           F9 = service, F10 = test, Echap = quitter.
 * Manette : stick gauche = volant, gachette droite = accelerer, gauche =
 *           freiner, A / B = passer / retrograder, X Y LB RB = vues,
 *           Start = depart, Back = piece.
 * Affichage : F5 = GPU / logiciel, F6 = eclairage lisse, F7 = anticrenelage
 *           (0, 4, 8 echantillons), F8 = transparence / tramage d origine,
 *           F11 = plein ecran. Son : M = couper / remettre.
 * Distance d affichage : D = 5 cellules (defaut) / 8 / jeu d origine.
 * Format : W = auto (reglage MONITOR du jeu) / 4:3 / 16:9.
 * Options : O = fenetre de reglages (borne + portage PC).
 * Triche : T = temps infini (chrono de course bloque a 60 s minimum). */
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#include <windows.h>
#include <shlobj.h>
#include <shellapi.h>
#include <commdlg.h>
#include <wctype.h>
#include <commctrl.h>
#include <objbase.h>
#include <mmsystem.h>
#include "vr_volant.h"
#include <GL/gl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vr.h"
#include "vr_rt.h"
#include "version.h"            /* generated from VERSION (gen_version.py) */
#include "kit_rdpack.h"
#include "kit_rdsend.h"
#include "vr_gameshare.h"
#include "son/vr_son.h"

static HWND FEN;
static int GS_ROLE_AVANT = -1;          /* Gameshare game: the link role to put back at exit */
static uint8_t RGB[VR_LARG * VR_HAUT * 3];
static uint32_t FOND[VR_LARG * VR_HAUT], TETE[VR_LARG * VR_HAUT], RAMPE[64 * 32];
static HDC DC;
static LARGE_INTEGER FREQ, PROCHAINE;
static int QUITTER;
static unsigned n_images, n_rendus; static LARGE_INTEGER t_fps;
static char DOSSIER[MAX_PATH];

/* ------------------------------------------------ language
   The interface is written in English. launcher.ini (next to the exe, UTF-8)
   translates it: one [lang.<code>] section per language, lines
   "English text=translation" (\n for a new line). The code is the Windows UI
   language (GetUserDefaultUILanguage), or [launcher] lang= when it is not
   "auto". Anything missing stays in English. */
#define NTR 512
static struct { char *en, *loc; } TRT[NTR]; static int NTRN;
static char LANGUE[16] = "en";
static void tr_deseq(char *t){                 /* \n -> new line, \\ -> \ */
    char *o = t;
    for (char *i = t; *i; i++){
        if (i[0] == '\\' && i[1] == 'n'){ *o++ = '\n'; i++; }
        else if (i[0] == '\\' && i[1] == '\\'){ *o++ = '\\'; i++; }
        else *o++ = *i;
    }
    *o = 0;
}
static char *utf8_vers_ansi(const char *u){
    int n = MultiByteToWideChar(CP_UTF8, 0, u, -1, 0, 0); if (n <= 0) return _strdup(u);
    WCHAR *w = malloc((size_t)n * sizeof *w); MultiByteToWideChar(CP_UTF8, 0, u, -1, w, n);
    int m = WideCharToMultiByte(CP_ACP, 0, w, -1, 0, 0, 0, 0);
    char *a = malloc((size_t)(m > 0 ? m : 1)); if (m > 0) WideCharToMultiByte(CP_ACP, 0, w, -1, a, m, 0, 0); else a[0] = 0;
    free(w); return a;
}
static void langue_charger(void){
    char nom[MAX_PATH + 32]; GetModuleFileNameA(0, nom, MAX_PATH);
    char *b = strrchr(nom, '\\'); if (b) b[1] = 0; else nom[0] = 0;
    strncat(nom, "launcher.ini", sizeof nom - strlen(nom) - 1);
    FILE *f = fopen(nom, "rb"); if (!f) return;
    /* first pass: [launcher] lang= */
    char l[2048], sec[64] = "", choix[16] = "auto";
    while (fgets(l, sizeof l, f)){
        char *e = l + strlen(l); while (e > l && (e[-1] == '\n' || e[-1] == '\r' || e[-1] == ' ')) *--e = 0;
        if (l[0] == '[' && strchr(l, ']')){ *strchr(l, ']') = 0; snprintf(sec, sizeof sec, "%s", l + 1); continue; }
        if (!strcmp(sec, "launcher") && !strncmp(l, "lang=", 5)) snprintf(choix, sizeof choix, "%s", l + 5);
    }
    if (_stricmp(choix, "auto")) snprintf(LANGUE, sizeof LANGUE, "%s", choix);
    else {
        WCHAR ln[LOCALE_NAME_MAX_LENGTH] = L"";
        if (LCIDToLocaleName(MAKELCID(GetUserDefaultUILanguage(), SORT_DEFAULT), ln, LOCALE_NAME_MAX_LENGTH, 0)){
            int i = 0; for (; ln[i] && ln[i] != L'-' && i < 15; i++) LANGUE[i] = (char)towlower(ln[i]); LANGUE[i] = 0;
        }
    }
    char voulue[64]; snprintf(voulue, sizeof voulue, "lang.%s", LANGUE);
    rewind(f); sec[0] = 0;
    while (fgets(l, sizeof l, f)){
        char *e = l + strlen(l); while (e > l && (e[-1] == '\n' || e[-1] == '\r')) *--e = 0;
        char *d = l; if ((unsigned char)d[0] == 0xEF && (unsigned char)d[1] == 0xBB && (unsigned char)d[2] == 0xBF) d += 3;
        if (d[0] == '[' && strchr(d, ']')){ *strchr(d, ']') = 0; snprintf(sec, sizeof sec, "%s", d + 1); continue; }
        if (_stricmp(sec, voulue) || d[0] == ';' || d[0] == '#') continue;
        char *eg = strchr(d, '='); if (!eg || NTRN >= NTR) continue;
        *eg = 0;
        TRT[NTRN].en = _strdup(d); tr_deseq(TRT[NTRN].en);
        char *v = utf8_vers_ansi(eg + 1); tr_deseq(v); TRT[NTRN].loc = v; NTRN++;
    }
    fclose(f);
}
static const char *tr(const char *en){
    for (int i = 0; i < NTRN; i++) if (!strcmp(TRT[i].en, en)) return TRT[i].loc;
    return en;
}

/* ------------------------------------------------ the game image (ROM set)
   MAME's vr.zip is read in place (vr_romset.c): the path chosen in the
   launcher (reglages_pc.txt, "romset <path>"), else vr.zip next to vr.exe.
   Without it, the old layout: the ROM files extracted in donnees\. */
#include "vr_romset.h"
static char ROMSET[MAX_PATH * 2];       /* chosen in the launcher (may be empty) */
static int DONNEES_OK;
static void dossier_exe(char *d, size_t n){
    GetModuleFileNameA(0, d, (DWORD)n);
    char *b = strrchr(d, '\\'); if (b) *b = 0;
}
static int fichier_existe(const char *f){ DWORD a = GetFileAttributesA(f); return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY); }
/* the ROM set to use: the one chosen, else vr.zip next to the exe ("" = none) */
static void romset_effectif(char *out, size_t n){
    out[0] = 0;
    if (ROMSET[0] && fichier_existe(ROMSET)){ snprintf(out, n, "%s", ROMSET); return; }
    char d[MAX_PATH]; dossier_exe(d, sizeof d);
    char z[MAX_PATH + 16]; snprintf(z, sizeof z, "%s\\vr.zip", d);
    if (fichier_existe(z)) snprintf(out, n, "%s", z);
}
static void romset_lire_reglage(void){
    char nom[MAX_PATH + 64]; snprintf(nom, sizeof nom, "%s\\reglages_pc.txt", DOSSIER);
    FILE *f = fopen(nom, "r"); if (!f) return;
    char l[MAX_PATH * 2 + 16];
    while (fgets(l, sizeof l, f)){
        if (strncmp(l, "romset ", 7)) continue;
        char *e = l + strlen(l); while (e > l + 7 && (e[-1] == '\n' || e[-1] == '\r' || e[-1] == ' ')) *--e = 0;
        snprintf(ROMSET, sizeof ROMSET, "%s", l + 7);
    }
    fclose(f);
}
static void romset_ouvrir(void){
    char z[MAX_PATH * 2]; romset_effectif(z, sizeof z);
    if (z[0] && vr_romset_ouvrir(z)) vr_fichier_memoire = vr_romset_fichier;
}

#ifdef VR_JEU_EXTERNE
/* ------------------------------------------- the game's program (first start)
   This executable holds no code of the game (vr_jeu.c): at first start and
   after an update, the generator next to it translates the player's ROM set
   (vr_gen.c), with a small progress window. 1 = ready (or nothing to do). */
int vr_gen_a_jour(const char *donnees, const char *version);
int vr_gen_lancer(const char *exe_dossier, const char *zip, const char *donnees, const char *version,
                  void (*cb)(void *, int, const char *), void *u, char *err, size_t nerr);
static HWND GEN_TEXTE, GEN_BARRE;
static void gen_progres(void *u, int pct, const char *msg){
    (void)u;
    if (pct >= 0){ SendMessageA(GEN_BARRE, PBM_SETPOS, (WPARAM)pct, 0); SetWindowTextA(GEN_TEXTE, tr(msg)); }
    MSG m; while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE)){ TranslateMessage(&m); DispatchMessageA(&m); }
}
static int jeu_genere(void){
    if (vr_gen_a_jour(DOSSIER, VR_VERSION_FULL)) return 1;
    char z[MAX_PATH * 2]; romset_effectif(z, sizeof z);
    if (!z[0]) return 1;                  /* no ROM set yet: the launcher asks for one */
    { INITCOMMONCONTROLSEX ic = { sizeof ic, ICC_PROGRESS_CLASS }; InitCommonControlsEx(&ic); }
    int lx = 460, ly = 150;
    HWND w = CreateWindowExA(WS_EX_DLGMODALFRAME, "STATIC", tr("Virtua Racing - first start"),
        WS_POPUP | WS_CAPTION | WS_VISIBLE, (GetSystemMetrics(SM_CXSCREEN) - lx) / 2,
        (GetSystemMetrics(SM_CYSCREEN) - ly) / 2, lx, ly, 0, 0, GetModuleHandleA(0), 0);
    HFONT po = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    HWND e = CreateWindowExA(0, "STATIC", tr("Translating your ROM set into native code (once, after each update)."),
        WS_CHILD | WS_VISIBLE, 16, 12, lx - 40, 20, w, 0, 0, 0);
    GEN_TEXTE = CreateWindowExA(0, "STATIC", "", WS_CHILD | WS_VISIBLE, 16, 38, lx - 40, 20, w, 0, 0, 0);
    GEN_BARRE = CreateWindowExA(0, PROGRESS_CLASSA, "", WS_CHILD | WS_VISIBLE, 16, 64, lx - 40, 18, w, 0, 0, 0);
    SendMessageA(e, WM_SETFONT, (WPARAM)po, 0); SendMessageA(GEN_TEXTE, WM_SETFONT, (WPARAM)po, 0);
    SendMessageA(GEN_BARRE, PBM_SETRANGE, 0, MAKELPARAM(0, 100));
    gen_progres(0, 0, "Starting");
    char d[MAX_PATH], err[1600];
    dossier_exe(d, sizeof d);
    int r = vr_gen_lancer(d, z, DOSSIER, VR_VERSION_FULL, gen_progres, 0, err, sizeof err);
    DestroyWindow(w);
    if (r){
        char t[2200];
        snprintf(t, sizeof t, "%s\n\n%s", tr("Virtua Racing could not translate the ROM set:"), err);
        MessageBoxA(0, t, "Virtua Racing", MB_ICONERROR);
        return 0;
    }
    return 1;
}
#endif

/* ------------------------------------------------------------- son
   Chaque trame produit ~834 echantillons (48 kHz / 57,52 Hz) poses dans un
   tampon waveOut. Quand le son marche, c est lui qui cadence le jeu : on
   attend qu il reste au plus SON_AVANCE tampons en file (latence ~50 ms). */
#define SON_N 12
#define SON_AVANCE 4
static HWAVEOUT SON; static WAVEHDR SON_H[SON_N]; static int16_t SON_B[SON_N][2048];
static int SON_OK, SON_MUET, son_prochain;
extern void (*vr_rappel_son)(uint8_t);
static LARGE_INTEGER ESSAI_T0; static int ESSAI_T0_TRAME;
static void son_init(void){
    if (vr_son_init(DOSSIER)) return;
    WAVEFORMATEX f; memset(&f, 0, sizeof f);
    f.wFormatTag = WAVE_FORMAT_PCM; f.nChannels = 2; f.nSamplesPerSec = VR_SON_TAUX;
    f.wBitsPerSample = 16; f.nBlockAlign = 4; f.nAvgBytesPerSec = VR_SON_TAUX * 4;
    if (waveOutOpen(&SON, WAVE_MAPPER, &f, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) return;
    for (int i = 0; i < SON_N; i++){ memset(&SON_H[i], 0, sizeof SON_H[i]); SON_H[i].dwFlags = WHDR_DONE; }
    vr_rappel_son = vr_son_octet;
    SON_OK = 1;
}
static int son_en_file(void){
    int n = 0; for (int i = 0; i < SON_N; i++) if (!(SON_H[i].dwFlags & WHDR_DONE)) n++;
    return n;
}
static int son_vides, son_pleins;          /* diagnostics : famines, debordements */
static void son_trame(void){
    WAVEHDR *h = &SON_H[son_prochain];
    if (vr_trame() > 120 && son_en_file() == 0) son_vides++;
    if (!(h->dwFlags & WHDR_DONE)){ static int16_t b[2048]; vr_son_trame(b); son_pleins++; return; }  /* file pleine */
    if (h->dwFlags & WHDR_PREPARED) waveOutUnprepareHeader(SON, h, sizeof *h);
    int n = vr_son_trame(SON_B[son_prochain]);
    if (SON_MUET) memset(SON_B[son_prochain], 0, (size_t)n * 4);
    memset(h, 0, sizeof *h);
    h->lpData = (LPSTR)SON_B[son_prochain]; h->dwBufferLength = (DWORD)n * 4;
    waveOutPrepareHeader(SON, h, sizeof *h);
    waveOutWrite(SON, h, sizeof *h);
    son_prochain = (son_prochain + 1) % SON_N;
}

/* ------------------------------------------------------------- enregistrement
   Chaque partie laisse donnees/partie_nvram.bin (NVRAM de depart) et
   donnees/partie_entrees.txt (changements d entrees, format des scripts de
   vr_tete) : le jeu etant deterministe, la partie se rejoue a l identique. */
static FILE *ENR; static uint8_t ENR_PREC[15]; static int ENR_TEMPS;
static void enr_init(void){
    char nom[MAX_PATH + 64];
    snprintf(nom, sizeof nom, "%s\\partie_nvram.bin", DOSSIER);
    FILE *f = fopen(nom, "wb"); if (f){ fwrite(vr_memoire() + 0x400000, 1, 0x10000, f); fclose(f); }
    snprintf(nom, sizeof nom, "%s\\partie_entrees.txt", DOSSIER);
    ENR = fopen(nom, "w");
    if (ENR) fprintf(ENR, "# trame_ecran port valeur (rejouer : VRNVRAM=partie_nvram.bin vr_tete donnees N partie_entrees.txt)\n");
    memcpy(ENR_PREC, vr_entrees, sizeof ENR_PREC);
}
static void enr_trame(void){
    if (!ENR) return;
    for (int i = 0; i < 15; i++) if (vr_entrees[i] != ENR_PREC[i]){
        fprintf(ENR, "%u %02X %02X\n", vr_trame() + 1, i * 2, vr_entrees[i]);
        ENR_PREC[i] = vr_entrees[i];
    }
    if (vr_temps_infini != ENR_TEMPS){ ENR_TEMPS = vr_temps_infini; fprintf(ENR, "%u FE %02X\n", vr_trame() + 1, ENR_TEMPS); }
    if ((vr_trame() & 63) == 0) fflush(ENR);
}

/* ------------------------------------------------------------- XInput */
typedef struct { WORD wButtons; BYTE bLeftTrigger, bRightTrigger;
                 SHORT sThumbLX, sThumbLY, sThumbRX, sThumbRY; } pad_t;
typedef struct { DWORD dwPacketNumber; pad_t Gamepad; } etat_pad_t;
typedef DWORD (WINAPI *xinput_fn)(DWORD, etat_pad_t *);
static xinput_fn XIGetState;
typedef struct { WORD gauche, droite; } vib_t;
typedef DWORD (WINAPI *xinput_vib_fn)(DWORD, vib_t *);
static xinput_vib_fn XISetState;
static void xinput_charger(void){
    const char *noms[] = { "xinput1_4.dll", "xinput1_3.dll", "xinput9_1_0.dll" };
    for (int i = 0; i < 3 && !XIGetState; i++){
        HMODULE m = LoadLibraryA(noms[i]);
        if (m){ XIGetState = (xinput_fn)(void *)GetProcAddress(m, "XInputGetState");
                XISetState = (xinput_vib_fn)(void *)GetProcAddress(m, "XInputSetState"); }
    }
}
/* Retour de force -> vibrations de la manette. Le jeu pilote le moteur du
   volant de la borne (vr_volant_cmd, voir vr_machine.c) ; on traduit :
   4X decentrage (piste accidentee, herbe) -> les deux moteurs ; 5X / 6X
   coups a gauche / a droite (chocs) -> moteur gauche (lourd) / droit (leger)
   renforce ; le reste (ressort, centrage, embrayage) ne vibre pas. */
static int VIB = 1;                 /* 0 coupees, 1 normales, 2 fortes */
static WORD VIB_G, VIB_D;
static int VOLANT_INV;               /* inverse le sens des forces du volant */
static void vibrations(void){
    /* volant a retour de force : memes ordres, rendus en ressort / force / secousses */
    vr_volant_ffb(vr_volant_cmd, vr_memoire()[0x501138] == 0x14, VIB == 0 ? 0.0f : VIB == 2 ? 1.0f : 0.7f, VOLANT_INV);
    if (!XISetState) return;
    float g = 0, d = 0;
    uint8_t c = vr_volant_cmd; int f = c & 15;
    static uint8_t prec; static int duree;
    if (c != prec){ prec = c; duree = 0; } else if (duree < 1000) duree++;
    /* mesure (volant braque a fond a 180 km/h) : pendant un derapage ou un
       tete-a-queue, le jeu MAINTIENT 5F/6F (82 trames) -- le volant de la
       borne tire alors d un cote. On garde donc 60 % tant que dure l ordre,
       apres une secousse pleine de ~0,4 s (l ancien plancher de 35 %
       rendait les derapages imperceptibles, retour de kazuyette) */
    float choc = 1.0f - duree / 25.0f; if (choc < 0.6f) choc = 0.6f;
    /* seulement en COURSE : 501138 est le mode principal du jeu (mesure :
       attraction 3/7/10, choix du circuit 12, course 14). Les lampes de la
       borne ne suffisaient pas : avec les reglages de kazuyette (borne standard,
       jeu gratuit) la lampe de vue clignote en course et le jeu secoue le
       volant en attraction. */
    if (VIB && vr_memoire()[0x501138] == 0x14){
        switch (c >> 4){
        case 4: g = f / 15.0f * 0.8f; d = f / 15.0f * 0.5f; break;
        case 5: g = f / 15.0f * choc;        d = f / 15.0f * 0.3f * choc; break;
        case 6: g = f / 15.0f * 0.3f * choc; d = f / 15.0f * choc;        break;
        }
        float k = VIB == 2 ? 1.0f : 0.6f;
        g *= k; d *= k;
    }
    vib_t v = { (WORD)(g * 65535.0f), (WORD)(d * 65535.0f) };
    if (v.gauche != VIB_G || v.droite != VIB_D){ XISetState(0, &v); VIB_G = v.gauche; VIB_D = v.droite; }
}

/* ------------------------------------------------------------ commandes */
static int touche(int vk){ return (GetAsyncKeyState(vk) & 0x8000) != 0 && GetForegroundWindow() == FEN; }
/* Volant : le jeu lit C00000, retire 0x80, applique une zone morte de 5 et
   plafonne a 80 (code en FE6776) : toute la course utile tient dans
   0x80 +- 80. On envoie donc un decalage dans [-80, +80], symetrique.
   Clavier : comme la palette de MAME, la valeur avance de quelques unites par
   trame tant que la touche est tenue et revient au centre au relachement. */
#define VOLANT_MAX 80
static int volant_clavier;            /* -80 .. +80 */
static int volant_envoye;             /* pour le titre de la fenetre */
/* Commandes reconfigurables (Lanceur / Options > Commandes). Clavier : un
   code de touche virtuelle par action. Manette XInput : un bouton (masque
   wButtons) ou une gachette / direction de stick (codes MA_*). Le volant de
   la manette reste le stick gauche (proportionnel). */
enum { C_GAUCHE, C_DROITE, C_GAZ, C_FREIN, C_PASSER, C_RETRO, C_VUE1, C_VUE2, C_VUE3, C_VUE4,
       C_DEPART, C_PIECE, C_SERVICE, C_TEST, NCMD };
#define MA_RT 0x10000
#define MA_LT 0x20000
#define MA_HAUT 0x40000      /* stick gauche vers le haut */
#define MA_BAS  0x80000
static const char *const CMD_NOMS[NCMD] = { "Steer left", "Steer right", "Accelerate", "Brake",
    "Shift up", "Shift down", "Red view", "Blue view", "Yellow view", "Green view",
    "Start button", "Coin", "Service", "Test" };
static const char *const CMD_CLES[NCMD] = { "gauche", "droite", "gaz", "frein", "passer", "retro", "vue1", "vue2",
    "vue3", "vue4", "depart", "piece", "service", "test" };
static const int CMD_TOUCHE_DEF[NCMD] = { VK_LEFT, VK_RIGHT, VK_UP, VK_DOWN, 'A', 'Z', VK_F1, VK_F2, VK_F3, VK_F4,
    '1', '5', VK_F9, VK_F10 };
static const int CMD_PAD_DEF[NCMD] = { 0, 0, MA_RT, MA_LT, 0x1000, 0x2000, 0x4000, 0x8000, 0x0100, 0x0200,
    0x0010, 0x0020, 0, 0 };
/* volant DirectInput : bouton n (0x100 + n) ou axe k (0x200 + k, pedales :
   ecart a la position de repos). Par defaut : accelerateur = axe Y, frein =
   axe Rz, palettes = boutons 5 / 6 (disposition Logitech / Thrustmaster). */
#define VV_B(n) (0x100 + (n))
#define VV_A(k) (0x200 + (k))
static const int CMD_VOL_DEF[NCMD] = { 0, 0, VV_A(1), VV_A(5), VV_B(4), VV_B(5), 0, 0, 0, 0, 0, 0, 0, 0 };
static int CMD_TOUCHE[NCMD], CMD_PAD[NCMD], CMD_VOL[NCMD];
static void commandes_defaut(void){
    memcpy(CMD_TOUCHE, CMD_TOUCHE_DEF, sizeof CMD_TOUCHE); memcpy(CMD_PAD, CMD_PAD_DEF, sizeof CMD_PAD);
    memcpy(CMD_VOL, CMD_VOL_DEF, sizeof CMD_VOL);
}
static float vol_valeur(int code){
    if (!vr_volant.present || !code) return 0.0f;
    if (code >= 0x200 && code < 0x200 + VV_AXES){ float v = vr_volant.axe[code - 0x200]; return v > 0.05f ? (v - 0.05f) / 0.95f : 0.0f; }
    if (code >= 0x100 && code < 0x120) return (vr_volant.boutons >> (code - 0x100)) & 1 ? 1.0f : 0.0f;
    return 0.0f;
}
static int vol_actif(int code){ return vol_valeur(code) > 0.5f; }
/* touches reservees au portage (Echap, F5-F8, F11, M, W, D, T, O, R) */
static int touche_reservee(int vk){
    return vk == VK_ESCAPE || (vk >= VK_F5 && vk <= VK_F8) || vk == VK_F11 || vk == 'M' || vk == 'W' ||
           vk == 'D' || vk == 'T' || vk == 'O' || vk == 'R';
}
static int pad_actif(const pad_t *p, int code){
    if (!code) return 0;
    if (code == MA_RT) return p->bRightTrigger > 40;
    if (code == MA_LT) return p->bLeftTrigger > 40;
    if (code == MA_HAUT) return p->sThumbLY > 16000;
    if (code == MA_BAS) return p->sThumbLY < -16000;
    return (p->wButtons & code) != 0;
}
static float pad_valeur(const pad_t *p, int code){        /* 0..1 : proportionnel pour les gachettes */
    if (code == MA_RT) return p->bRightTrigger > 20 ? p->bRightTrigger / 255.0f : 0.0f;
    if (code == MA_LT) return p->bLeftTrigger > 20 ? p->bLeftTrigger / 255.0f : 0.0f;
    return pad_actif(p, code) ? 1.0f : 0.0f;
}
static void lire_commandes(void){
    float gaz = 0.0f, frein = 0.0f;
    int volant;
    uint8_t b0 = 0xFF, b1 = 0xFF;      /* actifs a 0 */
    /* clavier : 4 unites par trame vers la butee, retour au centre a 6 */
    int g = touche(CMD_TOUCHE[C_GAUCHE]), d = touche(CMD_TOUCHE[C_DROITE]);
    if (g && !d)      { volant_clavier -= 4; if (volant_clavier < -VOLANT_MAX) volant_clavier = -VOLANT_MAX; }
    else if (d && !g) { volant_clavier += 4; if (volant_clavier >  VOLANT_MAX) volant_clavier =  VOLANT_MAX; }
    else if (volant_clavier > 0){ volant_clavier -= 6; if (volant_clavier < 0) volant_clavier = 0; }
    else if (volant_clavier < 0){ volant_clavier += 6; if (volant_clavier > 0) volant_clavier = 0; }
    volant = volant_clavier;
    if (touche(CMD_TOUCHE[C_GAZ]))   gaz = 1.0f;
    if (touche(CMD_TOUCHE[C_FREIN])) frein = 1.0f;
    /* bits des ports : b0 = 01 piece, 04 test, 08 service, 10 depart, 20/40/80 vues 1-3 ; b1 = 01 vue 4, 10 retro, 20 passer */
    static const struct { int c, octet; uint8_t bit; } B[] = {
        { C_PIECE, 0, 0x01 }, { C_TEST, 0, 0x04 }, { C_SERVICE, 0, 0x08 }, { C_DEPART, 0, 0x10 },
        { C_VUE1, 0, 0x20 }, { C_VUE2, 0, 0x40 }, { C_VUE3, 0, 0x80 }, { C_VUE4, 1, 0x01 },
        { C_RETRO, 1, 0x10 }, { C_PASSER, 1, 0x20 } };
    for (unsigned k = 0; k < sizeof B / sizeof B[0]; k++)
        if (touche(CMD_TOUCHE[B[k].c])){ if (B[k].octet) b1 &= ~B[k].bit; else b0 &= ~B[k].bit; }
    /* manette */
    etat_pad_t e;
    if (XIGetState && XIGetState(0, &e) == 0){
        pad_t *p = &e.Gamepad;
        /* stick : zone morte de 12 %, puis proportionnel jusqu a la butee */
        float x = p->sThumbLX / 32767.0f, a = x < 0 ? -x : x;
        if (a > 1.0f) a = 1.0f;
        if (a > 0.12f){
            int v = (int)((a - 0.12f) / 0.88f * VOLANT_MAX + 0.5f);
            volant = x < 0 ? -v : v;
        }
        float vg = pad_valeur(p, CMD_PAD[C_GAZ]), vf = pad_valeur(p, CMD_PAD[C_FREIN]);
        if (vg > gaz) gaz = vg;
        if (vf > frein) frein = vf;
        for (unsigned k = 0; k < sizeof B / sizeof B[0]; k++)
            if (pad_actif(p, CMD_PAD[B[k].c])){ if (B[k].octet) b1 &= ~B[k].bit; else b0 &= ~B[k].bit; }
    }
    /* volant DirectInput : l axe X couvre toute la course (regler l angle
       du volant, ~270 degres, dans le logiciel du fabricant) ; il ne prend
       pas la main sur le clavier / la manette quand ceux-ci braquent */
    if (vr_volant.present){
        vr_volant_lire();
        if (!volant) volant = (int)(vr_volant.volant * VOLANT_MAX + (vr_volant.volant < 0 ? -0.5f : 0.5f));
        float vg = vol_valeur(CMD_VOL[C_GAZ]), vf = vol_valeur(CMD_VOL[C_FREIN]);
        if (vg > gaz) gaz = vg;
        if (vf > frein) frein = vf;
        for (unsigned k = 0; k < sizeof B / sizeof B[0]; k++)
            if (vol_actif(CMD_VOL[B[k].c])){ if (B[k].octet) b1 &= ~B[k].bit; else b0 &= ~B[k].bit; }
    }
    if (volant < -VOLANT_MAX) volant = -VOLANT_MAX;
    if (volant >  VOLANT_MAX) volant =  VOLANT_MAX;
    volant_envoye = volant;
    vr_entrees[0] = (uint8_t)(0x80 + volant);
    vr_entrees[1] = (uint8_t)(1 + (int)(gaz * 254.0f));
    vr_entrees[2] = (uint8_t)(1 + (int)(frein * 254.0f));
    vr_entrees[8] = b0;
    vr_entrees[9] = b1;
}


/* ------------------------------------------------------------- OpenGL */
typedef char GLchar; typedef ptrdiff_t GLsizeiptr;
#define GL_FRAGMENT_SHADER 0x8B30
#define GL_VERTEX_SHADER 0x8B31
#define GL_COMPILE_STATUS 0x8B81
#define GL_LINK_STATUS 0x8B82
#define GL_ARRAY_BUFFER 0x8892
#define GL_STREAM_DRAW 0x88E0
#define GL_STATIC_DRAW 0x88E4
#define GL_TEXTURE0 0x84C0
#define GL_TEXTURE1 0x84C1
#define GL_FRAMEBUFFER 0x8D40
#define GL_READ_FRAMEBUFFER 0x8CA8
#define GL_DRAW_FRAMEBUFFER 0x8CA9
#define GL_RENDERBUFFER 0x8D41
#define GL_COLOR_ATTACHMENT0 0x8CE0
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#define GL_MAX_SAMPLES 0x8D57
#define GL_CLAMP_TO_EDGE 0x812F
#define GL_RGBA8 0x8058
#define GL_RGBA32F 0x8814
#define GL_COLOR 0x1800
#define F(ret, nom, args) typedef ret (APIENTRY *t_##nom) args; static t_##nom nom;
F(GLuint, glCreateShader, (GLenum))
F(void, glShaderSource, (GLuint, GLsizei, const GLchar *const*, const GLint *))
F(void, glCompileShader, (GLuint))
F(void, glGetShaderiv, (GLuint, GLenum, GLint *))
F(void, glGetShaderInfoLog, (GLuint, GLsizei, GLsizei *, GLchar *))
F(GLuint, glCreateProgram, (void))
F(void, glAttachShader, (GLuint, GLuint))
F(void, glBindAttribLocation, (GLuint, GLuint, const GLchar *))
F(void, glLinkProgram, (GLuint))
F(void, glGetProgramiv, (GLuint, GLenum, GLint *))
F(void, glGetProgramInfoLog, (GLuint, GLsizei, GLsizei *, GLchar *))
F(void, glUseProgram, (GLuint))
F(GLint, glGetUniformLocation, (GLuint, const GLchar *))
F(void, glUniform1i, (GLint, GLint))
F(void, glUniform1f, (GLint, GLfloat))
F(void, glUniform2f, (GLint, GLfloat, GLfloat))
F(void, glGenBuffers, (GLsizei, GLuint *))
F(void, glBindBuffer, (GLenum, GLuint))
F(void, glBufferData, (GLenum, GLsizeiptr, const void *, GLenum))
F(void, glVertexAttribPointer, (GLuint, GLint, GLenum, GLboolean, GLsizei, const void *))
F(void, glEnableVertexAttribArray, (GLuint))
F(void, glGenVertexArrays, (GLsizei, GLuint *))
F(void, glBindVertexArray, (GLuint))
F(void, glActiveTexture, (GLenum))
F(void, glGenFramebuffers, (GLsizei, GLuint *))
F(void, glDeleteFramebuffers, (GLsizei, const GLuint *))
F(void, glBindFramebuffer, (GLenum, GLuint))
F(void, glGenRenderbuffers, (GLsizei, GLuint *))
F(void, glDeleteRenderbuffers, (GLsizei, const GLuint *))
F(void, glBindRenderbuffer, (GLenum, GLuint))
F(void, glRenderbufferStorageMultisample, (GLenum, GLsizei, GLenum, GLsizei, GLsizei))
F(void, glFramebufferRenderbuffer, (GLenum, GLenum, GLenum, GLuint))
F(GLenum, glCheckFramebufferStatus, (GLenum))
F(void, glBlitFramebuffer, (GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum))
F(void, glDrawBuffers, (GLsizei, const GLenum *))
F(void, glFramebufferTexture2D, (GLenum, GLenum, GLenum, GLuint, GLint))
F(void, glClearBufferfv, (GLenum, GLint, const GLfloat *))
F(BOOL, wglSwapIntervalEXT, (int))
#undef F
static int gl_charger(void){
    int ok = 1;
    #define L(nom) if (!(nom = (t_##nom)(void *)wglGetProcAddress(#nom))) ok = 0;
    L(glCreateShader) L(glShaderSource) L(glCompileShader) L(glGetShaderiv) L(glGetShaderInfoLog)
    L(glCreateProgram) L(glAttachShader) L(glBindAttribLocation) L(glLinkProgram) L(glGetProgramiv)
    L(glGetProgramInfoLog) L(glUseProgram) L(glGetUniformLocation) L(glUniform1i) L(glUniform1f)
    L(glUniform2f) L(glGenBuffers) L(glBindBuffer) L(glBufferData) L(glVertexAttribPointer)
    L(glEnableVertexAttribArray) L(glGenVertexArrays) L(glBindVertexArray) L(glActiveTexture)
    L(glGenFramebuffers) L(glDeleteFramebuffers) L(glBindFramebuffer) L(glGenRenderbuffers)
    L(glDeleteRenderbuffers) L(glBindRenderbuffer) L(glRenderbufferStorageMultisample)
    L(glFramebufferRenderbuffer) L(glCheckFramebufferStatus) L(glBlitFramebuffer)
    #undef L
    wglSwapIntervalEXT = (t_wglSwapIntervalEXT)(void *)wglGetProcAddress("wglSwapIntervalEXT");
    /* facultatives : seulement pour le lancer de rayons */
    glDrawBuffers = (t_glDrawBuffers)(void *)wglGetProcAddress("glDrawBuffers");
    glFramebufferTexture2D = (t_glFramebufferTexture2D)(void *)wglGetProcAddress("glFramebufferTexture2D");
    glClearBufferfv = (t_glClearBufferfv)(void *)wglGetProcAddress("glClearBufferfv");
    return ok;
}

/* La couleur n est pas interpolee : c est la LUMINANCE qui l est, puis lue
   dans la table de conversion de la carte (une rampe par composante). Le
   degrade suit donc exactement les paliers du materiel. */
static const char *VS_TRI =
    "#version 330\n"
    "layout(location=0) in vec2 aPos; layout(location=1) in float aLum; layout(location=2) in vec4 aTeint;\n"
    "flat out vec4 vTeint; out float vLum;\n"
    "void main(){ vTeint = aTeint; vLum = aLum;\n"
    "  gl_Position = vec4(aPos.x / 248.0 - 1.0, 1.0 - aPos.y / 192.0, 0.0, 1.0); }\n";
static const char *FS_TRI =
    "#version 330\n"
    "flat in vec4 vTeint; in float vLum; out vec4 o;\n"
    "uniform sampler2D uRampe; uniform int uTrame; uniform float uEch; uniform int uRT;\n"
    "void main(){\n"
    "  int drap = int(vTeint.w + 0.5); bool moire = (drap & 1) != 0; bool plein = (drap & 2) != 0;\n"
    "  if (uRT == 1 && (drap & 4) != 0) discard;\n"
    "  if (uRT == 2 && ((drap & 4) == 0 || moire)) discard;\n"
    "  float a = 1.0;\n"
    "  if (moire){\n"
    "    if (uTrame == 1){ ivec2 p = ivec2(floor(gl_FragCoord.xy / uEch)); if (((p.x + p.y) & 1) == 0) discard; }\n"
    "    else a = 0.5;\n"
    "  }\n"
    "  float li = plein ? 63.0 : floor(clamp(vLum, 0.0, 255.0) * 0.25);\n"
    "  float u = (clamp(li, 0.0, 63.0) + 0.5) / 64.0;\n"
    "  o = vec4(texture(uRampe, vec2(u, (vTeint.x + 0.5) / 32.0)).r,\n"
    "           texture(uRampe, vec2(u, (vTeint.y + 0.5) / 32.0)).g,\n"
    "           texture(uRampe, vec2(u, (vTeint.z + 0.5) / 32.0)).b, a);\n"
    "}\n";
/* tampon G du lancer de rayons : meme trame, trois sorties */
static const char *VS_G =
    "#version 330\n"
    "layout(location=0) in vec2 aPos; layout(location=1) in float aLum; layout(location=2) in vec4 aTeint;\n"
    "layout(location=3) in vec4 aPl; layout(location=4) in float aAmb;\n"
    "flat out vec4 vTeint; flat out vec4 vPl; flat out float vAmb; out float vLum;\n"
    "void main(){ vTeint = aTeint; vLum = aLum; vPl = aPl; vAmb = aAmb;\n"
    "  gl_Position = vec4(aPos.x / 248.0 - 1.0, 1.0 - aPos.y / 192.0, 0.0, 1.0); }\n";
static const char *FS_G =
    "#version 330\n"
    "flat in vec4 vTeint; flat in vec4 vPl; flat in float vAmb; in float vLum;\n"
    "layout(location=0) out vec4 o0; layout(location=1) out vec4 o1; layout(location=2) out vec4 o2;\n"
    "uniform sampler2D uRampe;\n"
    "vec3 rampe(float li){ float u = (clamp(li, 0.0, 63.0) + 0.5) / 64.0;\n"
    "  return vec3(texture(uRampe, vec2(u, (vTeint.x + 0.5) / 32.0)).r, texture(uRampe, vec2(u, (vTeint.y + 0.5) / 32.0)).g,\n"
    "              texture(uRampe, vec2(u, (vTeint.z + 0.5) / 32.0)).b); }\n"
    "void main(){\n"
    "  int drap = int(vTeint.w + 0.5);\n"
    "  if ((drap & 4) == 0 || (drap & 1) != 0) discard;\n"
    "  bool plein = (drap & 2) != 0;\n"
    "  vec3 lit = rampe(plein ? 63.0 : floor(clamp(vLum, 0.0, 255.0) * 0.25));\n"
    "  o0 = vPl;\n"
    "  o1 = vec4(lit, plein ? 0.5 : 1.0);\n"
    "  o2 = vec4(plein ? lit : rampe(floor(clamp(vAmb, 0.0, 255.0) * 0.25)), 1.0);\n"
    "}\n";
/* image du traceur (M ou A), composee par melange */
static const char *FS_RT =
    "#version 330\n"
    "in vec2 vUv; out vec4 o; uniform sampler2D uT;\n"
    "void main(){ o = texture(uT, vUv); }\n";
static const char *VS_IMG =
    "#version 330\n"
    "layout(location=0) in vec2 aPos; out vec2 vUv;\n"
    "void main(){ vUv = vec2(aPos.x * 0.5 + 0.5, 0.5 - aPos.y * 0.5); gl_Position = vec4(aPos, 0.0, 1.0); }\n";
static const char *FS_IMG =
    "#version 330\n"
    "in vec2 vUv; out vec4 o; uniform sampler2D uT;\n"
    "void main(){ o = texture(uT, vUv); if (o.a < 0.5) discard; }\n";

static int ESSAI_TRAME, ESSAI_MESURE = 1;   /* essai automatique : trame a capturer, 0 = jeu normal */
static const char *ESSAI_SCRIPT;
static int GL_OK, MODE_GPU = 1, LISSE = 0, AA = 4, TRAME = 0, AA_MAX, PLEIN_ECRAN;
static GLuint PROG_TRI, PROG_IMG, VAO_TRI, VAO_IMG, BUF_TRI, BUF_IMG;
static GLuint TEX_FOND, TEX_TETE, TEX_RAMPE, TEX_LOGICIEL;
static GLuint FBO, RBO; static int FBO_L, FBO_H, FBO_AA;
static GLint U_RAMPE, U_TRAME, U_ECH, U_T, U_RT, U_TRT;
static GLuint PROG_RT, PROG_G, GFBO, GT[3]; static int GW, GH, RT_DIV = 1; static GLint U_GRAMPE;
/* fluidite : 0 = 30 images/s d origine, 1 = images intermediaires a chaque
   trame (60/s, une trame de retard), 2 = a la frequence de l ecran (synchro
   verticale, deux trames de retard) */
static int IMAGES = 1, RENDU_INTERP, INTERVALLE = -1; static double RENDU_T; static LARGE_INTEGER T_TICK;
static int RT_OK, RT_ON = 0, RT_AUTO = 1;   /* RT_AUTO : gouverneur actif */             /* lancer de rayons : disponible, demande */
static char RT_ERREUR[1024];
static double RT_MS, RT_SOMME, RT_MAX; static int RT_N;
static double ESSAI_RENDU; static int ESSAI_NRENDU;
static double CH_PREP, CH_RT, CH_SWAP;   /* chronos CPU de rendu_gl (essai) */
static double chrono(void){ LARGE_INTEGER t, f; QueryPerformanceCounter(&t); QueryPerformanceFrequency(&f); return (double)t.QuadPart / (double)f.QuadPart; }
static char GL_ERREUR[1024];

static GLuint nuanceur(GLenum type, const char *src){
    GLuint s = glCreateShader(type); glShaderSource(s, 1, &src, 0); glCompileShader(s);
    GLint ok; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok){ glGetShaderInfoLog(s, sizeof GL_ERREUR, 0, GL_ERREUR); return 0; }
    return s;
}
static GLuint programme(const char *vs, const char *fs){
    GLuint v = nuanceur(GL_VERTEX_SHADER, vs), f = nuanceur(GL_FRAGMENT_SHADER, fs);
    if (!v || !f) return 0;
    GLuint p = glCreateProgram(); glAttachShader(p, v); glAttachShader(p, f); glLinkProgram(p);
    GLint ok; glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok){ glGetProgramInfoLog(p, sizeof GL_ERREUR, 0, GL_ERREUR); return 0; }
    return p;
}
static GLuint texture_vide(int l, int h){
    GLuint t; glGenTextures(1, &t); glBindTexture(GL_TEXTURE_2D, t);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, l, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, 0);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return t;
}
static int gl_init(void){
    PIXELFORMATDESCRIPTOR pfd; memset(&pfd, 0, sizeof pfd);
    pfd.nSize = sizeof pfd; pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA; pfd.cColorBits = 32; pfd.iLayerType = PFD_MAIN_PLANE;
    int fmt = ChoosePixelFormat(DC, &pfd);
    if (!fmt || !SetPixelFormat(DC, fmt, &pfd)){ strcpy(GL_ERREUR, "format de pixel refuse"); return 0; }
    HGLRC rc = wglCreateContext(DC);
    if (!rc || !wglMakeCurrent(DC, rc)){ strcpy(GL_ERREUR, "contexte OpenGL refuse"); return 0; }
    if (!gl_charger()){ snprintf(GL_ERREUR, sizeof GL_ERREUR, "OpenGL 3 indisponible (%s)", (const char *)glGetString(GL_VERSION)); return 0; }
    if (wglSwapIntervalEXT) wglSwapIntervalEXT(0);       /* la cadence est la notre */
    PROG_TRI = programme(VS_TRI, FS_TRI); if (!PROG_TRI) return 0;
    PROG_IMG = programme(VS_IMG, FS_IMG); if (!PROG_IMG) return 0;
    U_RAMPE = glGetUniformLocation(PROG_TRI, "uRampe"); U_TRAME = glGetUniformLocation(PROG_TRI, "uTrame");
    U_ECH = glGetUniformLocation(PROG_TRI, "uEch"); U_T = glGetUniformLocation(PROG_IMG, "uT");
    U_RT = glGetUniformLocation(PROG_TRI, "uRT");
    PROG_RT = programme(VS_IMG, FS_RT);
    if (PROG_RT) U_TRT = glGetUniformLocation(PROG_RT, "uT");
    PROG_G = programme(VS_G, FS_G);
    if (PROG_G) U_GRAMPE = glGetUniformLocation(PROG_G, "uRampe");
    RT_OK = PROG_RT && PROG_G && glDrawBuffers && glFramebufferTexture2D && glClearBufferfv && vr_rt_init(RT_ERREUR, sizeof RT_ERREUR);
    if (!PROG_G && !RT_ERREUR[0]) snprintf(RT_ERREUR, sizeof RT_ERREUR, "tampon G : %s", GL_ERREUR);
    GL_ERREUR[0] = 0;
    glGenVertexArrays(1, &VAO_TRI); glBindVertexArray(VAO_TRI);
    glGenBuffers(1, &BUF_TRI); glBindBuffer(GL_ARRAY_BUFFER, BUF_TRI);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(vr_sommet), (void *)0);
    glVertexAttribPointer(1, 1, GL_FLOAT, GL_FALSE, sizeof(vr_sommet), (void *)8);
    glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_FALSE, sizeof(vr_sommet), (void *)12);
    glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, sizeof(vr_sommet), (void *)16);
    glVertexAttribPointer(4, 1, GL_FLOAT, GL_FALSE, sizeof(vr_sommet), (void *)32);
    glEnableVertexAttribArray(0); glEnableVertexAttribArray(1); glEnableVertexAttribArray(2);
    glEnableVertexAttribArray(3); glEnableVertexAttribArray(4);
    glGenVertexArrays(1, &VAO_IMG); glBindVertexArray(VAO_IMG);
    static const float plein[8] = { -1,-1, 1,-1, -1,1, 1,1 };
    glGenBuffers(1, &BUF_IMG); glBindBuffer(GL_ARRAY_BUFFER, BUF_IMG);
    glBufferData(GL_ARRAY_BUFFER, sizeof plein, plein, GL_STATIC_DRAW);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 8, (void *)0);
    glEnableVertexAttribArray(0);
    glBindVertexArray(0);
    TEX_FOND = texture_vide(VR_LARG, VR_HAUT); TEX_TETE = texture_vide(VR_LARG, VR_HAUT);
    TEX_LOGICIEL = texture_vide(VR_LARG, VR_HAUT); TEX_RAMPE = texture_vide(64, 32);
    glGetIntegerv(GL_MAX_SAMPLES, &AA_MAX);
    if (AA > AA_MAX) AA = AA_MAX;
    return 1;
}
/* tampon multi-echantillons a la taille de la zone d affichage */
static void fbo_preparer(int l, int h){
    if (FBO && l == FBO_L && h == FBO_H && AA == FBO_AA) return;
    if (FBO){ glDeleteFramebuffers(1, &FBO); glDeleteRenderbuffers(1, &RBO); FBO = RBO = 0; }
    FBO_L = l; FBO_H = h; FBO_AA = AA;
    if (AA <= 0) return;
    glGenRenderbuffers(1, &RBO); glBindRenderbuffer(GL_RENDERBUFFER, RBO);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, AA, GL_RGBA8, l, h);
    glGenFramebuffers(1, &FBO); glBindFramebuffer(GL_FRAMEBUFFER, FBO);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, RBO);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE){
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glDeleteFramebuffers(1, &FBO); glDeleteRenderbuffers(1, &RBO); FBO = RBO = 0; AA = 0;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}
static void envoyer(GLuint tex, int l, int h, const void *px){
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, l, h, GL_RGBA, GL_UNSIGNED_BYTE, px);
}
static void image(GLuint tex){
    glUseProgram(PROG_IMG); glBindVertexArray(VAO_IMG);
    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, tex); glUniform1i(U_T, 0);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}
/* Format d affichage. Le jeu a un reglage MONITOR (NVRAM 40DC8B : 0 NORMAL,
   1 16:9 WIDE) : en 16:9, il comprime sa projection en largeur pour un
   moniteur large qui etire le meme signal 496 x 384. On suit donc ce reglage
   (FORMAT 0) ; W force 4:3 puis 16:9. */
static int FORMAT;                     /* 0 auto (reglage du jeu), 1 4:3, 2 16:9 */
static int OUVRIR_OPTIONS;
static int format_large(void){
    return FORMAT == 2 || (FORMAT == 0 && vr_memoire()[0x40DC8B] == 1);
}
static void zone(int *x, int *y, int *w, int *h){
    RECT r; GetClientRect(FEN, &r);
    int W = r.right - r.left, H = r.bottom - r.top;
    int ax = format_large() ? 16 : 4, ay = format_large() ? 9 : 3;
    *w = W; *h = W * ay / ax;
    if (*h > H){ *h = H; *w = H * ax / ay; }
    *x = (W - *w) / 2; *y = (H - *h) / 2;
}
/* tampon G, a la taille du traceur */
static int tampon_g(int l, int h){
    if (l <= 0 || h <= 0) return 0;
    if (GFBO && l == GW && h == GH) return 1;
    if (GFBO){ glDeleteFramebuffers(1, &GFBO); glDeleteTextures(3, GT); GFBO = 0; }
    GW = l; GH = h;
    glGenTextures(3, GT);
    for (int i = 0; i < 3; i++){
        glBindTexture(GL_TEXTURE_2D, GT[i]);
        glTexImage2D(GL_TEXTURE_2D, 0, i == 0 ? GL_RGBA32F : GL_RGBA8, l, h, 0, GL_RGBA, i == 0 ? GL_FLOAT : GL_UNSIGNED_BYTE, 0);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    }
    glGenFramebuffers(1, &GFBO); glBindFramebuffer(GL_FRAMEBUFFER, GFBO);
    for (int i = 0; i < 3; i++) glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0 + i, GL_TEXTURE_2D, GT[i], 0);
    static const GLenum B[3] = { GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT0 + 1, GL_COLOR_ATTACHMENT0 + 2 };
    glDrawBuffers(3, B);
    int ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (!ok){ glDeleteFramebuffers(1, &GFBO); glDeleteTextures(3, GT); GFBO = 0; GW = GH = 0; }
    return ok;
}
static void rendu_gl(void){
    int x, y, w, h; zone(&x, &y, &w, &h);
    if (w <= 0 || h <= 0) return;
    const uint8_t *mem = vr_memoire();
    const vr_sommet *tri = 0; int n = 0;
    int rt = MODE_GPU && RT_ON && RT_OK;
    double c0 = chrono();
    if (MODE_GPU){
        vr_rendu_rt_actif(rt);
        if (RENDU_INTERP) n = vr_rendu_gpu_interp(mem, RENDU_T, FOND, TETE, &tri);
        else n = vr_rendu_gpu_debut(mem, vr_liste_affichee(), vr_rendu3d_actif(), FOND, TETE, &tri);
        if (rt){
            /* le BVH se construit sur un fil pendant que la trame est soumise */
            const vr_rt_tri *t; const vr_rt_lot *L; int nl, lt;
            vr_rendu_rt_scene(&t, &L, &nl, &lt);
            if (lt >= 0) vr_rt_preparer_lancer(t + L[lt].t0, L[lt].tn);
        }
        vr_rendu_gpu_fin();
        vr_rendu_rampe(mem, RAMPE);
    } else {
        vr_rendu(mem, vr_liste_affichee(), vr_rendu3d_actif(), RGB);
        for (int i = 0; i < VR_LARG * VR_HAUT; i++)
            FOND[i] = (uint32_t)RGB[i*3] | ((uint32_t)RGB[i*3+1] << 8) | ((uint32_t)RGB[i*3+2] << 16) | 0xFF000000u;
    }
    CH_PREP += chrono() - c0;
    fbo_preparer(w, h);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, x * 2 + w, y * 2 + h);
    glDisable(GL_SCISSOR_TEST); glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT);
    if (FBO){ glBindFramebuffer(GL_FRAMEBUFFER, FBO); glViewport(0, 0, w, h); }
    else glViewport(x, y, w, h);
    glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE); glDisable(GL_BLEND);
    if (!MODE_GPU){
        envoyer(TEX_LOGICIEL, VR_LARG, VR_HAUT, FOND); image(TEX_LOGICIEL);
    } else {
        envoyer(TEX_FOND, VR_LARG, VR_HAUT, FOND);
        envoyer(TEX_TETE, VR_LARG, VR_HAUT, TETE);
        envoyer(TEX_RAMPE, 64, 32, RAMPE);
        image(TEX_FOND);
        /* lancer de rayons (hybride) : la trame reste celle du materiel ; le
           lot trace ecrit en plus un tampon G, le nuanceur de calcul en tire
           M et A, et l on compose trame * M + A avant les superpositions.
           Ordre : lots precedents, lot trace (hors superpositions), M et A,
           superpositions du lot, lots suivants, tete. */
        const vr_rt_tri *rtt = 0; const vr_rt_lot *lots = 0; int nlots = 0, lt = -1;
        if (n > 0){
            glBindVertexArray(VAO_TRI); glBindBuffer(GL_ARRAY_BUFFER, BUF_TRI);
            glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)n * (GLsizeiptr)sizeof(vr_sommet), tri, GL_STREAM_DRAW);
        }
        glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, TEX_RAMPE);
        if (rt && n > 0){
            vr_rendu_rt_scene(&rtt, &lots, &nlots, &lt);
            if (lt >= 0){
                const vr_rt_lot *L = &lots[lt];
                int gw = w / RT_DIV, gh = h / RT_DIV;
                if (tampon_g(gw, gh)){
                    glBindFramebuffer(GL_FRAMEBUFFER, GFBO); glViewport(0, 0, gw, gh);
                    static const GLfloat zero[4] = { 0, 0, 0, 0 };
                    glClearBufferfv(GL_COLOR, 0, zero); glClearBufferfv(GL_COLOR, 1, zero); glClearBufferfv(GL_COLOR, 2, zero);
                    glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, TEX_RAMPE);   /* tampon_g a pu lier ses textures */
                    glUseProgram(PROG_G); glUniform1i(U_GRAMPE, 1);
                    glDrawArrays(GL_TRIANGLES, L->s0, L->sn);
                    double c1 = chrono(); vr_rt_preparer_attendre(); CH_RT += chrono() - c1;
                    if (!vr_rt_tracer(L, TEX_RAMPE, GT[0], GT[1], GT[2], gw, gh)) lt = -1;
                    glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, TEX_RAMPE);
                } else lt = -1;
                if (FBO){ glBindFramebuffer(GL_FRAMEBUFFER, FBO); glViewport(0, 0, w, h); }
                else { glBindFramebuffer(GL_FRAMEBUFFER, 0); glViewport(x, y, w, h); }
                int frais; double ms = vr_rt_ms(&frais);
                if (frais){
                    RT_MS = ms; RT_SOMME += ms; RT_N++; if (ms > RT_MAX) RT_MAX = ms;
                    /* gouverneur : ~8 ms de GPU au plus pour le traceur. D abord
                       les rayons par pixel, puis la resolution du tampon G. */
                    if (RT_AUTO){
                        if (ms > 9.0){ if (vr_rt_spp > 1) vr_rt_spp--; else if (RT_DIV < 2) RT_DIV = 2; }
                        else if (ms < 3.5){ if (RT_DIV > 1 && ms < 2.5) RT_DIV = 1; else if (vr_rt_spp < 2) vr_rt_spp++; }
                    }
                }
            }
        }
        if (rt) vr_rt_preparer_attendre();     /* jamais de fil vivant d une image a l autre */
        glUseProgram(PROG_TRI); glBindVertexArray(VAO_TRI);
        glUniform1i(U_RAMPE, 1); glUniform1i(U_TRAME, TRAME);
        glUniform1f(U_ECH, (float)w / (float)VR_LARG);
        glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        if (lt >= 0){
            const vr_rt_lot *L = &lots[lt];
            glUniform1i(U_RT, 0);
            if (L->s0 > 0) glDrawArrays(GL_TRIANGLES, 0, L->s0);
            glUniform1i(U_RT, 2); glDrawArrays(GL_TRIANGLES, L->s0, L->sn);     /* le lot trace */
            unsigned tm, ta; vr_rt_textures(&tm, &ta);
            glUseProgram(PROG_RT); glBindVertexArray(VAO_IMG);
            glActiveTexture(GL_TEXTURE0); glUniform1i(U_TRT, 0);
            glBlendFunc(GL_DST_COLOR, GL_ZERO); glBindTexture(GL_TEXTURE_2D, tm); glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
            glBlendFunc(GL_ONE, GL_ONE);        glBindTexture(GL_TEXTURE_2D, ta); glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            glUseProgram(PROG_TRI); glBindVertexArray(VAO_TRI);
            glUniform1i(U_RT, 1); glDrawArrays(GL_TRIANGLES, L->s0, L->sn);     /* ses superpositions */
            glUniform1i(U_RT, 0);
            if (n > L->s0 + L->sn) glDrawArrays(GL_TRIANGLES, L->s0 + L->sn, n - L->s0 - L->sn);
        } else if (n > 0){ glUniform1i(U_RT, 0); glDrawArrays(GL_TRIANGLES, 0, n); }
        glDisable(GL_BLEND);
        image(TEX_TETE);
    }
    if (FBO){
        glBindFramebuffer(GL_READ_FRAMEBUFFER, FBO); glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
        glBlitFramebuffer(0, 0, w, h, x, y, x + w, y + h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }
    if (ESSAI_TRAME && (int)vr_trame() == ESSAI_TRAME){
        /* capture de ce qui vient d etre dessine (tampon arriere) */
        uint8_t *px = malloc((size_t)w * h * 4);
        glReadBuffer(GL_BACK); glReadPixels(x, y, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px);
        char nom[MAX_PATH + 64]; snprintf(nom, sizeof nom, "%s\\essai_gl.ppm", DOSSIER);
        FILE *f = fopen(nom, "wb");
        if (f){ fprintf(f, "P6\n%d %d\n255\n", w, h);
            for (int yy = h - 1; yy >= 0; yy--) for (int xx = 0; xx < w; xx++) fwrite(px + ((size_t)yy * w + xx) * 4, 1, 3, f);
            fclose(f); }
        if (GFBO && RT_ON){
            /* tampon G et images M, A (brut, en bas en premier) */
            unsigned tm, ta; vr_rt_textures(&tm, &ta);
            GLuint tx[5] = { GT[0], GT[1], GT[2], tm, ta };
            for (int i = 0; i < 5; i++){
                size_t o = i == 0 ? 16 : 4;
                void *b = malloc((size_t)GW * GH * o);
                glBindTexture(GL_TEXTURE_2D, tx[i]);
                glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, i == 0 ? GL_FLOAT : GL_UNSIGNED_BYTE, b);
                snprintf(nom, sizeof nom, "%s\\essai_g%d.bin", DOSSIER, i);
                FILE *g = fopen(nom, "wb"); if (g){ fwrite(&GW, 4, 1, g); fwrite(&GH, 4, 1, g); fwrite(b, o, (size_t)GW * GH, g); fclose(g); }
                free(b);
            }
        }
        snprintf(nom, sizeof nom, "%s\\essai_gl.txt", DOSSIER);
        f = fopen(nom, "w");
        if (f){ fprintf(f, "OpenGL %s / %s / %s\nzone %dx%d, AA %d (max %d), %d sommets\n",
                        (const char *)glGetString(GL_VERSION), (const char *)glGetString(GL_RENDERER),
                        (const char *)glGetString(GL_VENDOR), w, h, AA, AA_MAX, n);
            LARGE_INTEGER t1; QueryPerformanceCounter(&t1);
            double sec = (double)(t1.QuadPart - ESSAI_T0.QuadPart) / (double)FREQ.QuadPart;
            fprintf(f, "reseau : %s\n", vr_reseau_actif ? vr_reseau_etat : "inactif");
            fprintf(f, "lancer de rayons : %s%s, %d rayons/pixel%s%s, qualite %d, %.2f ms GPU\n", RT_OK ? "disponible" : "indisponible - ",
                    RT_OK ? (RT_ON ? ", actif" : ", inactif") : RT_ERREUR, vr_rt_spp, RT_DIV > 1 ? " (demi-resolution)" : "", RT_AUTO ? " (auto)" : "", vr_rt_qualite, RT_MS);
            fprintf(f, "scene : %d triangles, %d noeuds, BVH construit en %.2f ms (CPU)\n", vr_rt_ntri, vr_rt_nnoeuds, vr_rt_bvh_ms);
            fprintf(f, "traceur : %d mesures, moyenne %.2f ms, max %.2f ms ; rendu_gl (CPU) %.2f ms en moyenne sur %d\n", RT_N, RT_N ? RT_SOMME / RT_N : 0.0, RT_MAX,
                    ESSAI_NRENDU ? 1000.0 * ESSAI_RENDU / ESSAI_NRENDU : 0.0, ESSAI_NRENDU);
            if (ESSAI_NRENDU) fprintf(f, "  dont preparation %.2f ms, attente du BVH %.2f ms, SwapBuffers %.2f ms\n",
                    1000.0 * CH_PREP / ESSAI_NRENDU, 1000.0 * CH_RT / ESSAI_NRENDU, 1000.0 * CH_SWAP / ESSAI_NRENDU);
            fprintf(f, "son : %s, cadence mesuree %.3f trames/s, famines %d, debordements %d\n", SON_OK ? "waveOut ouvert" : "absent",
                    sec > 0 ? (vr_trame() - ESSAI_T0_TRAME) / sec : 0.0, son_vides, son_pleins);
            fclose(f); }
        free(px);
        ExitProcess(0);
    }
    glBindVertexArray(0);
    { int iv = IMAGES == 2 && !ESSAI_TRAME;
      if (iv != INTERVALLE && wglSwapIntervalEXT){ wglSwapIntervalEXT(iv); INTERVALLE = iv; } }
    { double c2 = chrono(); SwapBuffers(DC); CH_SWAP += chrono() - c2; }
    n_rendus++;
}
/* une trame de la machine : la liste et les tuiles sont gardees, puis la
   scene est dessinee avec le retard voulu */
static int interp_actif(void){ return GL_OK && MODE_GPU && IMAGES > 0; }
static void rendu_trame(void){
    RENDU_INTERP = interp_actif();
    if (RENDU_INTERP){
        vr_interp_noter(vr_memoire(), vr_liste_affichee(), vr_rendu3d_actif(), vr_trame());
        QueryPerformanceCounter(&T_TICK);
        RENDU_T = (double)vr_trame() - (IMAGES == 2 ? 2 : 1);
    }
    rendu_gl();
}
/* frequence de l ecran : entre deux trames de la machine, d autres images
   (SwapBuffers attend le balayage). Faux : rien a faire, on peut dormir. */
static int rendu_entre_deux(void){
    if (!RENDU_INTERP || IMAGES != 2) return 0;
    LARGE_INTEGER t; QueryPerformanceCounter(&t);
    double f = (double)(t.QuadPart - T_TICK.QuadPart) * VR_TRAME_HZ / (double)FREQ.QuadPart;
    if (f > 0.999) f = 0.999;
    if (f < 0) f = 0;
    RENDU_T = (double)vr_trame() - 2 + f;
    rendu_gl();
    return 1;
}

/* ------------------------------------------------ repli : GDI, sans OpenGL */
static BITMAPINFO BMI; static uint32_t BGRA[VR_LARG * VR_HAUT];
static void rendu_gdi(void){
    vr_rendu(vr_memoire(), vr_liste_affichee(), vr_rendu3d_actif(), RGB);
    for (int i = 0; i < VR_LARG * VR_HAUT; i++)
        BGRA[i] = (uint32_t)RGB[i*3+2] | ((uint32_t)RGB[i*3+1] << 8) | ((uint32_t)RGB[i*3] << 16);
    int x, y, w, h; zone(&x, &y, &w, &h);
    RECT r; GetClientRect(FEN, &r);
    SetStretchBltMode(DC, COLORONCOLOR);
    if (x > 0){ PatBlt(DC, 0, 0, x, r.bottom, BLACKNESS); PatBlt(DC, x + w, 0, r.right - x - w, r.bottom, BLACKNESS); }
    if (y > 0){ PatBlt(DC, 0, 0, r.right, y, BLACKNESS); PatBlt(DC, 0, y + h, r.right, r.bottom - y - h, BLACKNESS); }
    StretchDIBits(DC, x, y, w, h, 0, 0, VR_LARG, VR_HAUT, BGRA, &BMI, DIB_RGB_COLORS, SRCCOPY);
}

/* ------------------------------------------------------------ fenetre */
static WINDOWPLACEMENT PLACEMENT = { sizeof(WINDOWPLACEMENT) };
static void basculer_plein_ecran(void){
    DWORD style = GetWindowLongA(FEN, GWL_STYLE);
    if (!PLEIN_ECRAN){
        MONITORINFO mi = { sizeof mi };
        if (GetWindowPlacement(FEN, &PLACEMENT) && GetMonitorInfoA(MonitorFromWindow(FEN, MONITOR_DEFAULTTOPRIMARY), &mi)){
            SetWindowLongA(FEN, GWL_STYLE, style & ~WS_OVERLAPPEDWINDOW);
            SetWindowPos(FEN, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top,
                         mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top,
                         SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
            PLEIN_ECRAN = 1;
        }
    } else {
        SetWindowLongA(FEN, GWL_STYLE, style | WS_OVERLAPPEDWINDOW);
        SetWindowPlacement(FEN, &PLACEMENT);
        SetWindowPos(FEN, 0, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        PLEIN_ECRAN = 0;
    }
}
/* ------------------------------------------------------------- menu Options
   Touche O : fenetre de reglages. En haut, les reglages de la borne (ceux du
   mode test du jeu, ecrits dans sa copie de l EEPROM avec la somme de
   controle, donc aussi valables dans le mode test) ; en bas, ceux du
   portage PC, gardes dans donnees/reglages_pc.txt. Le jeu est en pause
   pendant ce temps. */
enum { ID_OK = 1, ID_ANNULER = 2, ID_ENREG = 3, ID_RACC = 4, ID_CMD = 5, ID_ROMSET = 6, ID_ANDROID = 7, ID_GAMESHARE = 8 };
static void ouvrir_commandes(HWND parent);
/* raccourcis sur le Bureau : le jeu et le lanceur (tient lieu d installeur) */
static int raccourci(const char *exe, const char *nom, const char *desc){
    char bureau[MAX_PATH], dossier[MAX_PATH], lien[MAX_PATH + 64];
    if (SHGetFolderPathA(0, CSIDL_DESKTOPDIRECTORY, 0, 0, bureau) != S_OK) return 0;
    GetModuleFileNameA(0, dossier, MAX_PATH);
    char *b = strrchr(dossier, '\\'); if (b) *b = 0;
    char cible[MAX_PATH + 32]; snprintf(cible, sizeof cible, "%s\\%s", dossier, exe);
    snprintf(lien, sizeof lien, "%s\\%s.lnk", bureau, nom);
    IShellLinkA *sl = 0; IPersistFile *pf = 0; int ok = 0;
    if (SUCCEEDED(CoCreateInstance(&CLSID_ShellLink, 0, CLSCTX_INPROC_SERVER, &IID_IShellLinkA, (void **)&sl))){
        IShellLinkA_SetPath(sl, cible); IShellLinkA_SetWorkingDirectory(sl, dossier);
        IShellLinkA_SetDescription(sl, desc); IShellLinkA_SetIconLocation(sl, cible, 0);
        if (SUCCEEDED(IShellLinkA_QueryInterface(sl, &IID_IPersistFile, (void **)&pf))){
            WCHAR w[MAX_PATH + 64]; MultiByteToWideChar(CP_ACP, 0, lien, -1, w, MAX_PATH + 64);
            ok = SUCCEEDED(IPersistFile_Save(pf, w, TRUE));
            IPersistFile_Release(pf);
        }
        IShellLinkA_Release(sl);
    }
    return ok;
}
static int LANCEUR;           /* lance en configurateur (Lanceur.exe ou -lanceur) */
static const char *const O_CREDITS[] = { "1 credit", "2 credits", "3 credits", "4 credits", "5 credits" };
static const char *const O_COULEUR[] = { "Red", "Blue", "Yellow", "Green", "Black", "Pink", "Light blue", "Orange" };
static const char *const O_CIRCUIT[] = { "Players' choice", "Beginner (Big Forest)", "Medium (Bay Bridge)", "Expert (Acropolis)" };
static const char *const O_MODE[]    = { "Normal", "Grand Prix" };
static const char *const O_PAYS[]    = { "Japan", "USA", "Export" };
static const char *const O_ECRAN[]   = { "4:3 normal", "16:9 wide" };
static const char *const O_BORNE[]   = { "Special", "Standard", "Upright", "2 players linked" };
static const char *const O_DIFF[]    = { "Easy", "Normal", "Hard", "Hardest" };
static const char *const O_RENDU[]   = { "GPU (high resolution)", "Software (original picture)" };
static const char *const O_ECL[]     = { "Original (flat)", "Smooth" };
static const char *const O_AA[]      = { "None", "4x", "8x" };
static const char *const O_TRANSP[]  = { "Smooth", "Original dithering" };
static const char *const O_FORMAT[]  = { "Game's monitor setting", "4:3 forced", "16:9 forced" };
static const char *const O_DIST[]    = { "Original", "\3272", "\3273" };
static const char *const O_SON[]     = { "On", "Off" };
static const char *const O_TEMPS[]   = { "Normal", "Infinite time (cheat)" };
static const char *const O_VIB[]     = { "Off", "Normal", "Strong" };
static const char *const O_RT[]      = { "Off", "On (shadows, reflections)" };
static const char *const O_IMAGES[]  = { "Original (30 fps)", "Interpolated (60 fps)", "Interpolated (screen refresh rate)" };
#define NB(t) (int)(sizeof t / sizeof t[0])

typedef struct { const char *nom; int k; int base; int n; const char *const *opts; } reglage_borne;
static const reglage_borne BORNE[] = {
    { "Credits to start", 0x15, 1, 5, O_CREDITS },
    { "Coin chute",              0x10, 0, 27, 0 },          /* textes lus dans la ROM */
    { "Car colour",  0x22, 0, 8, O_COULEUR },
    { "Course select",       0x21, 0, 4, O_CIRCUIT },
    { "Race mode",         0x23, 0, 2, O_MODE },
    { "Country",                   0x1B, 0, 3, O_PAYS },
    { "Monitor",                  0x0B, 0, 2, O_ECRAN },
    { "Cabinet type",          0x1A, 0, 4, O_BORNE },
    { "Difficulty",             0x20, 0, 4, O_DIFF },
};
enum { NBORNE = NB(BORNE) };
enum { P_RENDU, P_IMAGES, P_RT, P_ECL, P_AA, P_TRANSP, P_FORMAT, P_DIST, P_SON, P_VIB, P_TEMPS, NPC };
static const char *const P_NOMS[NPC] = { "3D renderer", "Smoothness", "Ray tracing", "Lighting", "Anti-aliasing", "Transparency",
                                         "Picture format", "Draw distance", "Sound", "Controller rumble", "Timer" };
static const char *const *const P_OPTS[NPC] = { O_RENDU, O_IMAGES, O_RT, O_ECL, O_AA, O_TRANSP, O_FORMAT, O_DIST, O_SON, O_VIB, O_TEMPS };
static const int P_N[NPC] = { 2, 3, 2, 2, 3, 2, 3, 3, 2, 3, 2 };

static int pc_lire(int i){
    switch (i){
    case P_RENDU: return MODE_GPU ? 0 : 1;
    case P_IMAGES: return IMAGES;
    case P_RT: return RT_ON;
    case P_ECL: return LISSE;
    case P_AA: return AA == 0 ? 0 : AA == 4 ? 1 : 2;
    case P_TRANSP: return TRAME;
    case P_FORMAT: return FORMAT;
    case P_DIST: return vr_distance == 0 ? 0 : vr_distance == 5 ? 1 : 2;
    case P_SON: return SON_MUET;
    case P_VIB: return VIB;
    case P_TEMPS: return vr_temps_infini;
    }
    return 0;
}
static void pc_ecrire(int i, int v){
    switch (i){
    case P_RENDU: MODE_GPU = GL_OK && v == 0; break;
    case P_IMAGES: IMAGES = v; break;
    case P_RT: RT_ON = v; break;
    case P_ECL: LISSE = v; vr_rendu_lissage(LISSE ? 50.0f : 0.0f); break;
    case P_AA: AA = v == 0 ? 0 : v == 1 ? 4 : 8; if (AA > AA_MAX) AA = AA_MAX >= 4 ? 4 : 0; break;
    case P_TRANSP: TRAME = v; break;
    case P_FORMAT: FORMAT = v; break;
    case P_DIST: vr_distance = v == 0 ? 0 : v == 1 ? 5 : 8; break;
    case P_SON: SON_MUET = v; break;
    case P_VIB: VIB = v; break;
    case P_TEMPS: vr_temps_infini = v; break;
    }
}
static const char *const P_CLES[NPC] = { "rendu", "images", "rayons", "eclairage", "aa", "transparences", "format", "distance", "son", "vibrations", 0 };
static void pc_sauver(void){
    char nom[MAX_PATH + 64]; snprintf(nom, sizeof nom, "%s\\reglages_pc.txt", DOSSIER);
    FILE *f = fopen(nom, "w"); if (!f) return;
    fprintf(f, "# reglages du portage PC (menu Options, touche O)\n");
    for (int i = 0; i < NPC; i++) if (P_CLES[i]) fprintf(f, "%s %d\n", P_CLES[i], pc_lire(i));
    fprintf(f, "reseau_mode %d\nport_local %d\nhote %s\nport_distant %d\n", vr_reseau_mode, vr_reseau_port_local,
            vr_reseau_hote[0] ? vr_reseau_hote : "auto", vr_reseau_port_distant);
    for (int i = 0; i < NCMD; i++) fprintf(f, "touche_%s %d\nmanette_%s %d\nvolant_%s %d\n", CMD_CLES[i], CMD_TOUCHE[i], CMD_CLES[i], CMD_PAD[i], CMD_CLES[i], CMD_VOL[i]);
    fprintf(f, "volant_inverse %d\n", VOLANT_INV);
    if (ROMSET[0]) fprintf(f, "romset %s\n", ROMSET);
    fclose(f);
}
static void pc_charger(void){
    char nom[MAX_PATH + 64]; snprintf(nom, sizeof nom, "%s\\reglages_pc.txt", DOSSIER);
    FILE *f = fopen(nom, "r"); if (!f) return;
    char l[256], cle[64], txt[128], hote_lu[128] = ""; int v, mode_vu = 0;
    while (fgets(l, sizeof l, f)){
        /* un fichier d avant le mode simple (sans reseau_mode) avait
           l adresse de l anneau : on la laisse de cote -> recherche auto */
        if (sscanf(l, "reseau_mode %d", &v) == 1){ if (v == 0 || v == 1) vr_reseau_mode = v; mode_vu = 1; continue; }
        if (sscanf(l, "hote %127s", txt) == 1){ snprintf(hote_lu, sizeof hote_lu, "%s", strcmp(txt, "auto") ? txt : ""); continue; }
        if (sscanf(l, "port_local %d", &v) == 1){ if (v > 0 && v < 65536) vr_reseau_port_local = v; continue; }
        if (sscanf(l, "port_distant %d", &v) == 1){ if (v > 0 && v < 65536) vr_reseau_port_distant = v; continue; }
        if (l[0] != '#' && sscanf(l, "%63s %d", cle, &v) == 2){
            for (int i = 0; i < NPC; i++) if (P_CLES[i] && !strcmp(cle, P_CLES[i]) && v >= 0 && v < P_N[i]) pc_ecrire(i, v);
            if (!strcmp(cle, "volant_inverse")) VOLANT_INV = v != 0;
            for (int i = 0; i < NCMD; i++){
                if (!strncmp(cle, "touche_", 7) && !strcmp(cle + 7, CMD_CLES[i]) && v >= 0 && v < 256 && !touche_reservee(v)) CMD_TOUCHE[i] = v;
                if (!strncmp(cle, "manette_", 8) && !strcmp(cle + 8, CMD_CLES[i]) && v >= 0) CMD_PAD[i] = v;
                if (!strncmp(cle, "volant_", 7) && !strcmp(cle + 7, CMD_CLES[i]) && (v == 0 || (v >= 0x100 && v < 0x120) || (v >= 0x200 && v < 0x200 + VV_AXES))) CMD_VOL[i] = v;
            }
        }
    }
    fclose(f);
    if (mode_vu) snprintf(vr_reseau_hote, sizeof vr_reseau_hote, "%s", hote_lu);
    else vr_reseau_port_local = 15112;         /* ancien anneau : port par defaut, le meme des deux cotes */
}

static int DLG_FIN, DLG_CAPTURE, RELANCER;

/* ------------------------------------------------ fenetre des commandes */
static void nom_touche(int vk, char *t, size_t n){
    static const struct { int vk; const char *nom; } S[] = {
        { VK_LEFT, "Left arrow" }, { VK_RIGHT, "Right arrow" }, { VK_UP, "Up arrow" },
        { VK_DOWN, "Down arrow" }, { VK_SPACE, "Space" }, { VK_RETURN, "Enter" }, { VK_SHIFT, "Shift" },
        { VK_CONTROL, "Ctrl" }, { VK_MENU, "Alt" }, { VK_TAB, "Tab" }, { VK_BACK, "Backspace" },
        { VK_INSERT, "Insert" }, { VK_DELETE, "Delete" }, { VK_HOME, "Home" }, { VK_END, "End" },
        { VK_PRIOR, "Page up" }, { VK_NEXT, "Page down" } };
    if (!vk){ snprintf(t, n, "\227"); return; }
    for (unsigned k = 0; k < sizeof S / sizeof S[0]; k++) if (S[k].vk == vk){ snprintf(t, n, "%s", tr(S[k].nom)); return; }
    if (vk >= VK_F1 && vk <= VK_F24){ snprintf(t, n, "F%d", vk - VK_F1 + 1); return; }
    if ((vk >= '0' && vk <= '9') || (vk >= 'A' && vk <= 'Z')){ snprintf(t, n, "%c", vk); return; }
    UINT sc = MapVirtualKeyA((UINT)vk, 0);
    if (!sc || !GetKeyNameTextA((LONG)(sc << 16), t, (int)n)) snprintf(t, n, tr("Key %d"), vk);
}
static void nom_pad(int c, char *t, size_t n){
    static const struct { int c; const char *nom; } P[] = {
        { 0x1000, "A" }, { 0x2000, "B" }, { 0x4000, "X" }, { 0x8000, "Y" }, { 0x0100, "LB" }, { 0x0200, "RB" },
        { 0x0010, "Start" }, { 0x0020, "Back" }, { 0x0001, "D-pad up" }, { 0x0002, "D-pad down" },
        { 0x0004, "D-pad left" }, { 0x0008, "D-pad right" }, { 0x0040, "Left stick click" },
        { 0x0080, "Right stick click" }, { MA_RT, "Right trigger" }, { MA_LT, "Left trigger" },
        { MA_HAUT, "Left stick up" }, { MA_BAS, "Left stick down" } };
    if (!c){ snprintf(t, n, "\227"); return; }
    for (unsigned k = 0; k < sizeof P / sizeof P[0]; k++) if (P[k].c == c){ snprintf(t, n, "%s", tr(P[k].nom)); return; }
    snprintf(t, n, "?");
}
static void nom_vol(int c, char *t, size_t n){
    if (!c) snprintf(t, n, "\227");
    else if (c >= 0x200) snprintf(t, n, "%s", tr(VV_NOMS_AXES[(c - 0x200) % VV_AXES]));
    else snprintf(t, n, tr("Button %d"), c - 0x100 + 1);
}
static int CMD_CLIC;
/* essai : copie d une fenetre dans donnees/<nom>.ppm */
static void capture_fenetre(HWND d, const char *nom_f){
    MSG msg;
    for (int i = 0; i < 20; i++){ while (PeekMessageA(&msg, 0, 0, 0, PM_REMOVE)){ TranslateMessage(&msg); DispatchMessageA(&msg); } Sleep(15); }
    RECT r; GetWindowRect(d, &r); int w = r.right - r.left, h = r.bottom - r.top;
    HDC dc = GetDC(d), mdc = CreateCompatibleDC(dc);
    HBITMAP bm = CreateCompatibleBitmap(dc, w, h); SelectObject(mdc, bm);
    PrintWindow(d, mdc, 0);
    BITMAPINFO bi; memset(&bi, 0, sizeof bi); bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = -h; bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
    uint8_t *px = malloc((size_t)w * h * 4);
    GetDIBits(mdc, bm, 0, (UINT)h, px, &bi, DIB_RGB_COLORS);
    char nom[MAX_PATH + 64]; snprintf(nom, sizeof nom, "%s\\%s.ppm", DOSSIER, nom_f);
    FILE *f = fopen(nom, "wb");
    if (f){ fprintf(f, "P6\n%d %d\n255\n", w, h); for (int i = 0; i < w*h; i++){ uint8_t q[3] = { px[i*4+2], px[i*4+1], px[i*4] }; fwrite(q, 1, 3, f); } fclose(f); }
    free(px); DeleteObject(bm); DeleteDC(mdc); ReleaseDC(d, dc);
}
static LRESULT CALLBACK cmd_proc(HWND h, UINT m, WPARAM w, LPARAM l){
    if (m == WM_COMMAND){ CMD_CLIC = LOWORD(w); return 0; }
    if (m == WM_CLOSE){ CMD_CLIC = ID_ANNULER; return 0; }
    return DefWindowProcA(h, m, w, l);
}
/* attend une touche (clavier) ou une entree de manette ; Echap annule */
static int capturer(int manette){
    MSG msg; Sleep(150);
    etat_pad_t e0; memset(&e0, 0, sizeof e0);
    if (XIGetState) XIGetState(0, &e0);
    uint32_t b0 = 0; float a0[VV_AXES]; memset(a0, 0, sizeof a0);
    for (int t = 0; t < 1000; t++){                    /* ~8 s */
        while (PeekMessageA(&msg, 0, 0, 0, PM_REMOVE)){
            if (msg.message == WM_KEYDOWN || msg.message == WM_SYSKEYDOWN) continue;   /* lus plus bas */
            TranslateMessage(&msg); DispatchMessageA(&msg);
        }
        if (GetAsyncKeyState(VK_ESCAPE) & 0x8000) return -1;
        if (!manette){
            for (int vk = 8; vk < 256; vk++){
                if (vk == VK_LSHIFT || vk == VK_RSHIFT || vk == VK_LCONTROL || vk == VK_RCONTROL || vk == VK_LMENU || vk == VK_RMENU) continue;
                if (GetAsyncKeyState(vk) & 0x8000) return vk;
            }
        } else if (manette == 2){
            vr_volant_lire();
            if (t == 0){ b0 = vr_volant.boutons; memcpy(a0, vr_volant.axe, sizeof a0); }
            uint32_t nb = vr_volant.boutons & ~b0;
            for (int b = 0; b < 32; b++) if (nb >> b & 1) return VV_B(b);
            b0 &= vr_volant.boutons;
            for (int k = 1; k < VV_AXES; k++)            /* pas l axe X : c est la direction */
                if (vr_volant.axe[k] > 0.5f && a0[k] < 0.25f) return VV_A(k);
        } else if (XIGetState){
            etat_pad_t e; if (XIGetState(0, &e) == 0){
                pad_t *p = &e.Gamepad;
                static const int codes[] = { 0x1000, 0x2000, 0x4000, 0x8000, 0x0100, 0x0200, 0x0010, 0x0020,
                                             0x0001, 0x0002, 0x0004, 0x0008, 0x0040, 0x0080, MA_RT, MA_LT, MA_HAUT, MA_BAS };
                for (unsigned k = 0; k < sizeof codes / sizeof codes[0]; k++)
                    if (pad_actif(p, codes[k]) && !pad_actif(&e0.Gamepad, codes[k])) return codes[k];
                e0 = e;
            }
        }
        Sleep(8);
    }
    return -1;
}
static void ouvrir_commandes(HWND parent){
    static int classe; HINSTANCE inst = GetModuleHandleA(0);
    if (!classe){
        WNDCLASSA wc; memset(&wc, 0, sizeof wc);
        wc.lpfnWndProc = cmd_proc; wc.hInstance = inst; wc.lpszClassName = "VRCommandes";
        wc.hCursor = LoadCursor(0, IDC_ARROW); wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
        wc.hIcon = LoadIcon(inst, MAKEINTRESOURCE(1));
        RegisterClassA(&wc); classe = 1;
    }
    int sauve_t[NCMD], sauve_p[NCMD], sauve_v[NCMD], sauve_inv = VOLANT_INV;
    memcpy(sauve_t, CMD_TOUCHE, sizeof sauve_t); memcpy(sauve_p, CMD_PAD, sizeof sauve_p); memcpy(sauve_v, CMD_VOL, sizeof sauve_v);
    int L = 730, lig = 32;
    RECT rp; GetWindowRect(parent, &rp);
    HWND d = CreateWindowExA(WS_EX_DLGMODALFRAME, "VRCommandes", tr("Virtua Racing - Controls"),
                             WS_POPUP | WS_CAPTION | WS_SYSMENU, rp.left + 20, rp.top + 40, L, 200, parent, 0, inst, 0);
    /* volant : ouvert ici s il ne l est pas deja (Lanceur) */
    int vol_ici = 0;
    if (!vr_volant.present) vol_ici = vr_volant_init(d);
    if (vol_ici) for (int k = 0; k < 12; k++){ vr_volant_lire(); Sleep(10); }   /* position de repos des pedales */
    HFONT police = CreateFontA(-15, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, "Segoe UI");
    HFONT gras = CreateFontA(-15, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, "Segoe UI");
    int yy = 12;
    #define T2(txt, fnt, xx, ww) do { HWND s_ = CreateWindowA("STATIC", tr(txt), WS_CHILD | WS_VISIBLE, xx, yy + 5, ww, 22, d, 0, inst, 0); SendMessageA(s_, WM_SETFONT, (WPARAM)fnt, 0); } while (0)
    T2("Action", gras, 16, 170); T2("Keyboard", gras, 196, 160); T2("Controller", gras, 370, 160); T2("Wheel", gras, 544, 160); yy += 30;
    HWND bt[NCMD], bp[NCMD], bv[NCMD]; char t[64];
    for (int i = 0; i < NCMD; i++){
        T2(CMD_NOMS[i], police, 16, 175);
        nom_touche(CMD_TOUCHE[i], t, sizeof t);
        bt[i] = CreateWindowA("BUTTON", t, WS_CHILD | WS_VISIBLE | WS_TABSTOP, 196, yy, 160, 28, d, (HMENU)(INT_PTR)(100 + i), inst, 0);
        SendMessageA(bt[i], WM_SETFONT, (WPARAM)police, 0);
        if (i == C_GAUCHE || i == C_DROITE){ T2("left stick", police, 376, 160); bp[i] = 0; T2("X axis", police, 550, 160); bv[i] = 0; }
        else {
            nom_pad(CMD_PAD[i], t, sizeof t);
            bp[i] = CreateWindowA("BUTTON", t, WS_CHILD | WS_VISIBLE | WS_TABSTOP, 370, yy, 160, 28, d, (HMENU)(INT_PTR)(200 + i), inst, 0);
            SendMessageA(bp[i], WM_SETFONT, (WPARAM)police, 0);
            nom_vol(CMD_VOL[i], t, sizeof t);
            bv[i] = CreateWindowA("BUTTON", t, WS_CHILD | WS_VISIBLE | WS_TABSTOP, 544, yy, 160, 28, d, (HMENU)(INT_PTR)(300 + i), inst, 0);
            SendMessageA(bv[i], WM_SETFONT, (WPARAM)police, 0);
        }
        yy += lig;
    }
    yy += 6;
    { char v[200];
      if (vr_volant.present) snprintf(v, sizeof v, tr(vr_volant.ffb ? "Wheel: %s (force feedback)" : "Wheel: %s (no force feedback)"), vr_volant.nom);
      else snprintf(v, sizeof v, "%s", tr("Wheel: none detected (plug it in before opening this window)"));
      { HWND s_ = CreateWindowA("STATIC", v, WS_CHILD | WS_VISIBLE, 16, yy + 5, 690, 22, d, 0, inst, 0); SendMessageA(s_, WM_SETFONT, (WPARAM)police, 0); } yy += 26; }
    HWND binv = CreateWindowA("BUTTON", tr("Reverse the force feedback direction"), WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
                              16, yy, 400, 24, d, (HMENU)(INT_PTR)ID_CMD, inst, 0);
    SendMessageA(binv, WM_SETFONT, (WPARAM)police, 0); SendMessageA(binv, BM_SETCHECK, VOLANT_INV ? BST_CHECKED : BST_UNCHECKED, 0);
    yy += 30;
    T2("Click a box, then press the key or button (Esc: cancel).", police, 16, 690); yy += 22;
    T2("Wheel: leave the pedals released when this window opens, then press the one you want.", police, 16, 690); yy += 22;
    T2("Reserved: Esc, F5-F8, F11, M, W, D, T, O, R.", police, 16, 530); yy += 30;
    HWND bdef = CreateWindowA("BUTTON", tr("Defaults"), WS_CHILD | WS_VISIBLE | WS_TABSTOP, 16, yy, 110, 30, d, (HMENU)(INT_PTR)ID_ENREG, inst, 0);
    HWND bok = CreateWindowA("BUTTON", tr("OK"), WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, L - 230, yy, 100, 30, d, (HMENU)(INT_PTR)ID_OK, inst, 0);
    HWND ban = CreateWindowA("BUTTON", tr("Cancel"), WS_CHILD | WS_VISIBLE | WS_TABSTOP, L - 122, yy, 100, 30, d, (HMENU)(INT_PTR)ID_ANNULER, inst, 0);
    SendMessageA(bdef, WM_SETFONT, (WPARAM)police, 0); SendMessageA(bok, WM_SETFONT, (WPARAM)police, 0); SendMessageA(ban, WM_SETFONT, (WPARAM)police, 0);
    RECT rc = { 0, 0, L, yy + 44 }; AdjustWindowRectEx(&rc, WS_POPUP | WS_CAPTION | WS_SYSMENU, FALSE, WS_EX_DLGMODALFRAME);
    SetWindowPos(d, HWND_TOP, 0, 0, rc.right - rc.left, rc.bottom - rc.top, SWP_NOMOVE);
    EnableWindow(parent, FALSE); ShowWindow(d, SW_SHOW); SetForegroundWindow(d);
    CMD_CLIC = 0; MSG msg; int fin = 0;
    if (DLG_CAPTURE){ capture_fenetre(d, "essai_commandes"); CMD_CLIC = ID_ANNULER; PostMessageA(d, WM_NULL, 0, 0); }
    while (!fin && GetMessageA(&msg, 0, 0, 0)){
        if (!IsDialogMessageA(d, &msg)){ TranslateMessage(&msg); DispatchMessageA(&msg); }
        int c = CMD_CLIC; CMD_CLIC = 0;
        if (c == ID_OK){ VOLANT_INV = SendMessageA(binv, BM_GETCHECK, 0, 0) == BST_CHECKED; pc_sauver(); fin = 1; }
        else if (c == ID_ANNULER){ memcpy(CMD_TOUCHE, sauve_t, sizeof sauve_t); memcpy(CMD_PAD, sauve_p, sizeof sauve_p);
                                   memcpy(CMD_VOL, sauve_v, sizeof sauve_v); VOLANT_INV = sauve_inv; fin = 1; }
        else if (c == ID_ENREG){
            commandes_defaut();
            for (int i = 0; i < NCMD; i++){ nom_touche(CMD_TOUCHE[i], t, sizeof t); SetWindowTextA(bt[i], t);
                if (bp[i]){ nom_pad(CMD_PAD[i], t, sizeof t); SetWindowTextA(bp[i], t); }
                if (bv[i]){ nom_vol(CMD_VOL[i], t, sizeof t); SetWindowTextA(bv[i], t); } }
        }
        else if (c >= 300 && c < 300 + NCMD && bv[c - 300]){
            int i = c - 300; SetWindowTextA(bv[i], tr(vr_volant.present ? "Press..." : "No wheel"));
            int code = vr_volant.present ? capturer(2) : -1;
            if (code > 0) CMD_VOL[i] = code;
            nom_vol(CMD_VOL[i], t, sizeof t); SetWindowTextA(bv[i], t);
        }
        else if (c >= 100 && c < 100 + NCMD){
            int i = c - 100; SetWindowTextA(bt[i], tr("Press..."));
            int vk = capturer(0);
            if (vk > 0 && touche_reservee(vk)) MessageBoxA(d, tr("This key is reserved by the port."), "Virtua Racing", MB_ICONINFORMATION);
            else if (vk > 0) CMD_TOUCHE[i] = vk;
            nom_touche(CMD_TOUCHE[i], t, sizeof t); SetWindowTextA(bt[i], t);
        }
        else if (c >= 200 && c < 200 + NCMD && bp[c - 200]){
            int i = c - 200; SetWindowTextA(bp[i], tr(XIGetState ? "Press..." : "No controller"));
            int code = XIGetState ? capturer(1) : -1;
            if (code > 0) CMD_PAD[i] = code;
            nom_pad(CMD_PAD[i], t, sizeof t); SetWindowTextA(bp[i], t);
        }
    }
    #undef T2
    if (vol_ici) vr_volant_fin();
    EnableWindow(parent, TRUE); DestroyWindow(d); DeleteObject(police); DeleteObject(gras);
    SetForegroundWindow(parent);
}
/* onglets de la fenetre des reglages : chaque controle est range dans sa
   page, on montre / cache au changement d onglet */
#define NONG 4
static HWND ONGLET_W[NONG][48], ONGLET_TAB;
static int ONGLET_N[NONG], ONGLET_COUR = -1, ONGLET_SEL;
static void onglet_ajoute(HWND w){ if (ONGLET_COUR >= 0 && ONGLET_N[ONGLET_COUR] < 48) ONGLET_W[ONGLET_COUR][ONGLET_N[ONGLET_COUR]++] = w; }
static void onglet_montrer(int k){
    if (k < 0 || k >= NONG) k = 0;
    ONGLET_SEL = k;
    for (int p = 0; p < NONG; p++) for (int i = 0; i < ONGLET_N[p]; i++) ShowWindow(ONGLET_W[p][i], p == k ? SW_SHOW : SW_HIDE);
}
/* "Generate the Android version": a RecompDroid game pack (kit_rdpack.c), the
   one file to copy to the phone. launcher.ini [android]: id, lib, thumb, abi,
   out (as the common launcher); the game image is the ROM set, as is. */
static void vers_utf8(const char *a, char *u, int n){
    WCHAR w[MAX_PATH * 2]; MultiByteToWideChar(CP_ACP, 0, a, -1, w, MAX_PATH * 2);
    WideCharToMultiByte(CP_UTF8, 0, w, -1, u, n, 0, 0);
}
static int SILENCE;                     /* test: no message box (donnees\\essai_rdpack.txt) */
#define BOITE(...) (SILENCE ? 0 : MessageBoxA(__VA_ARGS__))
static void android_generer(HWND h){
    char d[MAX_PATH], ini[MAX_PATH + 32]; dossier_exe(d, sizeof d); snprintf(ini, sizeof ini, "%s\\launcher.ini", d);
    char id[64], lib[MAX_PATH], thumb[MAX_PATH], abi[16], out[MAX_PATH], nom[128];
    GetPrivateProfileStringA("android", "id", "", id, sizeof id, ini);
    GetPrivateProfileStringA("android", "lib", "", lib, sizeof lib, ini);
    GetPrivateProfileStringA("android", "thumb", "", thumb, sizeof thumb, ini);
    GetPrivateProfileStringA("android", "abi", "2", abi, sizeof abi, ini);
    GetPrivateProfileStringA("android", "out", "Android", out, sizeof out, ini);
    GetPrivateProfileStringA("android", "name", "Virtua Racing", nom, sizeof nom, ini);
    if (!id[0] || !lib[0]){ BOITE(h, tr("launcher.ini has no [android] section."), "Virtua Racing", MB_ICONWARNING); return; }
    char img[MAX_PATH * 2]; romset_effectif(img, sizeof img);
    if (!img[0]){ BOITE(h, tr("Choose the ROM set (vr.zip) first."), "Virtua Racing", MB_ICONWARNING); return; }
    char a_lib[MAX_PATH * 2], a_thumb[MAX_PATH * 2], a_out[MAX_PATH * 2];
    snprintf(a_lib, sizeof a_lib, "%s\\%s", d, lib); snprintf(a_thumb, sizeof a_thumb, "%s\\%s", d, thumb); snprintf(a_out, sizeof a_out, "%s\\%s", d, out);
    const char *manq = !fichier_existe(a_lib) ? a_lib : (thumb[0] && !fichier_existe(a_thumb)) ? a_thumb : 0;
    if (manq){ char m[MAX_PATH * 2 + 100]; snprintf(m, sizeof m, tr("Missing file:\n%s"), manq); BOITE(h, m, "Virtua Racing", MB_ICONWARNING); return; }
    /* the module holds no code of the game (1.4.4): the program translated from this vr.zip goes in the pack */
#ifdef VR_JEU_EXTERNE
    if (!jeu_genere()) return;
#endif
    char a_gen[MAX_PATH + 32], a_tgp[MAX_PATH + 32];
    snprintf(a_gen, sizeof a_gen, "%s\\gen_all_pc.c", DOSSIER); snprintf(a_tgp, sizeof a_tgp, "%s\\tgp_prog.h", DOSSIER);
    if (!fichier_existe(a_gen) || !fichier_existe(a_tgp)){
        BOITE(h, tr("The translated program is missing from the donnees folder: this launcher was built with the game's code. Use the launcher of the release archive."), "Virtua Racing", MB_ICONWARNING);
        return;
    }
    CreateDirectoryA(a_out, 0);
    const char *bl = strrchr(lib, '\\'); bl = bl ? bl + 1 : lib;
    const char *bi = strrchr(img, '\\'); bi = bi ? bi + 1 : img;
    static char u_lib[MAX_PATH * 3], u_thumb[MAX_PATH * 3], u_img[MAX_PATH * 3], u_dest[MAX_PATH * 3], n_img[MAX_PATH * 3];
    vers_utf8(a_lib, u_lib, sizeof u_lib); vers_utf8(a_thumb, u_thumb, sizeof u_thumb); vers_utf8(img, u_img, sizeof u_img); vers_utf8(bi, n_img, sizeof n_img);
    char dest[MAX_PATH * 2]; snprintf(dest, sizeof dest, "%s\\%s.rdpack", a_out, nom); vers_utf8(dest, u_dest, sizeof u_dest);
    char manifeste[1200];
    snprintf(manifeste, sizeof manifeste, "[pack]\nformat=1\nid=%s\nname=%s\nversion=%s\nabi=%s\nlib=%s\n%simage=%s\n",
             id, nom, VR_VERSION, abi, bl, thumb[0] ? "thumb=thumb.webp\n" : "", n_img);
    static char u_gen[MAX_PATH * 3], u_tgp[MAX_PATH * 3];
    vers_utf8(a_gen, u_gen, sizeof u_gen); vers_utf8(a_tgp, u_tgp, sizeof u_tgp);
    const char *fic[5] = { u_lib, u_gen, u_tgp, u_thumb, u_img }, *noms[5] = { bl, "gen_all_pc.c", "tgp_prog.h", "thumb.webp", n_img };
    if (!thumb[0]){ fic[3] = u_img; noms[3] = n_img; }
    HCURSOR c0 = SetCursor(LoadCursor(0, IDC_WAIT));
    char err[300] = "";
    int rc = krp_write(u_dest, manifeste, fic, noms, thumb[0] ? 5 : 4, 0, 0, err, sizeof err);
    SetCursor(c0);
    if (rc){ char m[400]; snprintf(m, sizeof m, tr("The Android pack could not be written:\n%s"), err); BOITE(h, m, "Virtua Racing", MB_ICONERROR); return; }
    /* send it now over the local network (kit_rdsend.c), or copy it by hand */
    char m[MAX_PATH * 2 + 400]; snprintf(m, sizeof m, tr("Android version written:\n%s\n\nSend it to the phone now over the local network?\n(on the phone: RecompDroid > Add a game > Receive from the PC)\n\nNo: copy this file to the phone and open it in RecompDroid (Add a game)."), dest);
    if (BOITE(h, m, "Virtua Racing", MB_YESNO | MB_ICONQUESTION) == IDYES){
        char un[256], res[600]; vers_utf8(nom, un, sizeof un);
        int r = krs_send_dialog(h, u_dest, un, res, sizeof res);
        WCHAR wr[600]; MultiByteToWideChar(CP_UTF8, 0, res, -1, wr, 600);
        MessageBoxW(h, wr, L"Virtua Racing", r == KRS_OK ? MB_ICONINFORMATION : MB_ICONWARNING);
        if (r == KRS_OK) return;
    }
    char arg[MAX_PATH * 2 + 20]; snprintf(arg, sizeof arg, "/select,\"%s\"", dest);
    if (!SILENCE) ShellExecuteA(h, 0, "explorer.exe", arg, 0, SW_SHOWNORMAL);
}
/* a ROM set chosen (browse or drag and drop): saved, then the launcher restarts to load it */
static void romset_choisi(HWND h, const char *f){
    const char *x = strrchr(f, '.');
    if (!x || _stricmp(x, ".zip")){ MessageBoxA(h, tr("Drop MAME's Virtua Racing ROM set (vr.zip)."), "Virtua Racing", MB_ICONWARNING); return; }
    snprintf(ROMSET, sizeof ROMSET, "%s", f);
    DLG_FIN = 4;
}
/* ------------------------------------------------ Gameshare: join a link game hosted by a phone (RecompDroid
   0.13.0+, vr_gameshare.c). The PC has the game: it needs the phone's version, gets its cabinet in the ring, then
   the game starts with "-gameshare <next cabinet>". */
#define WM_GS_LISTE (WM_APP + 20)
#define WM_GS_FIN   (WM_APP + 21)
#define WM_GS_ETAPE (WM_APP + 22)
static vrgs_session GS_S[8]; static int GS_N, GS_FIN_DLG, GS_RC; static volatile int GS_QUITTE, GS_ANNULE, GS_EN_COURS;
static CRITICAL_SECTION GS_CS; static HWND GS_W, GS_LISTE, GS_ETAT, GS_BTN; static vrgs_start GS_ST; static char GS_ERR[200];
static DWORD WINAPI gs_cherche(LPVOID p){
    (void)p;
    while (!GS_QUITTE){
        if (!GS_EN_COURS){
            vrgs_session s[8]; int n = vrgs_find("virtuaracing", s, 8, 1200);
            EnterCriticalSection(&GS_CS); memcpy(GS_S, s, sizeof s); GS_N = n; LeaveCriticalSection(&GS_CS);
            if (!GS_QUITTE) PostMessageA(GS_W, WM_GS_LISTE, 0, 0);
        }
        Sleep(300);
    }
    return 0;
}
static void gs_etape(int e){ PostMessageA(GS_W, WM_GS_ETAPE, (WPARAM)e, 0); }
static DWORD WINAPI gs_rejoindre(LPVOID p){
    vrgs_session s = *(vrgs_session *)p; free(p);
    char pc[64] = "PC"; DWORD n = sizeof pc; GetComputerNameA(pc, &n);
    GS_RC = vrgs_join(&s, VR_VERSION, pc, &GS_ST, &GS_ANNULE, gs_etape, GS_ERR, sizeof GS_ERR);
    PostMessageA(GS_W, WM_GS_FIN, 0, 0);
    return 0;
}
static LRESULT CALLBACK gs_proc(HWND h, UINT m, WPARAM w, LPARAM l){
    switch (m){
    case WM_GS_LISTE:
        if (!GS_EN_COURS){
            int sel = (int)SendMessageA(GS_LISTE, LB_GETCURSEL, 0, 0);
            SendMessageA(GS_LISTE, LB_RESETCONTENT, 0, 0);
            EnterCriticalSection(&GS_CS);
            for (int i = 0; i < GS_N; i++){
                char t[400]; snprintf(t, sizeof t, "%s  -  %s  (v%s, %s)%s", GS_S[i].name, GS_S[i].host, GS_S[i].version, GS_S[i].players,
                                      strcmp(GS_S[i].version, VR_VERSION) ? "  -  " : "");
                if (strcmp(GS_S[i].version, VR_VERSION)) strncat(t, tr("other version"), sizeof t - strlen(t) - 1);
                SendMessageA(GS_LISTE, LB_ADDSTRING, 0, (LPARAM)t);
            }
            if (sel >= 0 && sel < GS_N) SendMessageA(GS_LISTE, LB_SETCURSEL, (WPARAM)sel, 0);
            else if (GS_N == 1) SendMessageA(GS_LISTE, LB_SETCURSEL, 0, 0);
            SetWindowTextA(GS_ETAT, GS_N ? tr("Choose the game to join.") : tr("Looking for games hosted by phones on this network..."));
            LeaveCriticalSection(&GS_CS);
        }
        return 0;
    case WM_GS_ETAPE:
        SetWindowTextA(GS_ETAT, w == VRGS_ST_LOBBY ? tr("Ready. Waiting for the phone to start the game...") : tr("Joining..."));
        return 0;
    case WM_GS_FIN:
        GS_EN_COURS = 0;
        if (GS_RC == VRGS_OK){ GS_FIN_DLG = 1; return 0; }
        if (GS_RC != VRGS_CANCEL){ char t[300]; snprintf(t, sizeof t, tr("Could not join: %s"), GS_ERR); SetWindowTextA(GS_ETAT, t); }
        EnableWindow(GS_BTN, TRUE);
        return 0;
    case WM_COMMAND:
        if (LOWORD(w) == ID_OK || (LOWORD(w) == 100 && HIWORD(w) == LBN_DBLCLK)){
            if (GS_EN_COURS) return 0;
            int i = (int)SendMessageA(GS_LISTE, LB_GETCURSEL, 0, 0);
            EnterCriticalSection(&GS_CS);
            if (i >= 0 && i < GS_N){
                vrgs_session *s = (vrgs_session *)malloc(sizeof *s); *s = GS_S[i];
                GS_EN_COURS = 1; GS_ANNULE = 0; EnableWindow(GS_BTN, FALSE); SetWindowTextA(GS_ETAT, tr("Joining..."));
                HANDLE t = CreateThread(0, 0, gs_rejoindre, s, 0, 0); if (t) CloseHandle(t);
            }
            LeaveCriticalSection(&GS_CS);
            return 0;
        }
        if (LOWORD(w) == ID_ANNULER){ GS_ANNULE = 1; GS_FIN_DLG = 2; return 0; }
        break;
    case WM_CLOSE: GS_ANNULE = 1; GS_FIN_DLG = 2; return 0;
    }
    return DefWindowProcA(h, m, w, l);
}
static void gameshare_rejoindre(HWND parent){
    static int classe; HINSTANCE inst = GetModuleHandleA(0);
    if (!classe){
        WNDCLASSA wc; memset(&wc, 0, sizeof wc);
        wc.lpfnWndProc = gs_proc; wc.hInstance = inst; wc.lpszClassName = "VRGameshare"; wc.hIcon = LoadIcon(inst, MAKEINTRESOURCE(1));
        wc.hCursor = LoadCursor(0, IDC_ARROW); wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
        RegisterClassA(&wc); InitializeCriticalSection(&GS_CS); classe = 1;
    }
    NONCLIENTMETRICSA nm; memset(&nm, 0, sizeof nm); nm.cbSize = sizeof nm; SystemParametersInfoA(SPI_GETNONCLIENTMETRICS, sizeof nm, &nm, 0);
    HFONT f = CreateFontIndirectA(&nm.lfMessageFont);
    RECT pr; GetWindowRect(parent, &pr);
    RECT rc = { 0, 0, 480, 270 }; AdjustWindowRectEx(&rc, WS_POPUP | WS_CAPTION | WS_SYSMENU, FALSE, WS_EX_DLGMODALFRAME);
    int ww = rc.right - rc.left, wh = rc.bottom - rc.top;
    GS_W = CreateWindowExA(WS_EX_DLGMODALFRAME | WS_EX_TOPMOST, "VRGameshare", tr("Join a link game hosted by a phone"), WS_POPUP | WS_CAPTION | WS_SYSMENU,
                           (pr.left + pr.right - ww) / 2, (pr.top + pr.bottom - wh) / 2, ww, wh, parent, 0, inst, 0);
    GS_LISTE = CreateWindowExA(WS_EX_CLIENTEDGE, "LISTBOX", "", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY, 16, 16, 448, 150, GS_W, (HMENU)(INT_PTR)100, inst, 0);
    GS_ETAT = CreateWindowA("STATIC", tr("Looking for games hosted by phones on this network..."), WS_CHILD | WS_VISIBLE, 16, 172, 448, 40, GS_W, 0, inst, 0);
    GS_BTN = CreateWindowA("BUTTON", tr("Join"), WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, 256, 222, 100, 30, GS_W, (HMENU)(INT_PTR)ID_OK, inst, 0);
    HWND an = CreateWindowA("BUTTON", tr("Cancel"), WS_CHILD | WS_VISIBLE | WS_TABSTOP, 364, 222, 100, 30, GS_W, (HMENU)(INT_PTR)ID_ANNULER, inst, 0);
    HWND c[4] = { GS_LISTE, GS_ETAT, GS_BTN, an }; for (int i = 0; i < 4; i++) SendMessageA(c[i], WM_SETFONT, (WPARAM)f, 0);
    EnableWindow(parent, FALSE); ShowWindow(GS_W, SW_SHOW); SetFocus(GS_LISTE);
    GS_FIN_DLG = 0; GS_QUITTE = 0; GS_EN_COURS = 0; GS_N = 0;
    HANDLE th = CreateThread(0, 0, gs_cherche, 0, 0, 0); if (th) CloseHandle(th);
    MSG msg;
    while (!GS_FIN_DLG && GetMessageA(&msg, 0, 0, 0)){
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE){ GS_ANNULE = 1; GS_FIN_DLG = 2; continue; }
        if (!IsDialogMessageA(GS_W, &msg)){ TranslateMessage(&msg); DispatchMessageA(&msg); }
    }
    GS_QUITTE = 1;
    EnableWindow(parent, TRUE); DestroyWindow(GS_W); GS_W = 0; DeleteObject(f);
    SetForegroundWindow(parent);
    if (GS_FIN_DLG == 1){                                         /* joined: the game, as a slave of the ring */
        char exe[MAX_PATH]; GetModuleFileNameA(0, exe, MAX_PATH);
        char *b = strrchr(exe, '\\'); if (b) b[1] = 0;
        strncat(exe, "vr.exe", MAX_PATH - strlen(exe) - 1);
        char cmd[MAX_PATH + 100]; snprintf(cmd, sizeof cmd, "\"%s\" -gameshare %s %d", exe, GS_ST.next, GS_ST.count);
        STARTUPINFOA si; PROCESS_INFORMATION pi; memset(&si, 0, sizeof si); si.cb = sizeof si;
        if (CreateProcessA(exe, cmd, 0, 0, FALSE, 0, 0, 0, &si, &pi)){ CloseHandle(pi.hProcess); CloseHandle(pi.hThread); ExitProcess(0); }
        MessageBoxA(parent, tr("vr.exe not found next to the launcher."), "Virtua Racing", MB_ICONERROR);
    }
}

static LRESULT CALLBACK dlg_proc(HWND h, UINT m, WPARAM w, LPARAM l){
    switch (m){
    case WM_NOTIFY: {
        NMHDR *n = (NMHDR *)l;
        if (ONGLET_TAB && n->hwndFrom == ONGLET_TAB && n->code == TCN_SELCHANGE)
            onglet_montrer((int)SendMessageA(ONGLET_TAB, TCM_GETCURSEL, 0, 0));
        return 0; }
    case WM_COMMAND:
        if (LOWORD(w) == ID_OK){ DLG_FIN = 1; return 0; }
        if (LOWORD(w) == ID_ANNULER){ DLG_FIN = 2; return 0; }
        if (LOWORD(w) == ID_ENREG){ DLG_FIN = 3; return 0; }
        if (LOWORD(w) == ID_CMD){ ouvrir_commandes(h); return 0; }
        if (LOWORD(w) == ID_ANDROID){ android_generer(h); return 0; }
        if (LOWORD(w) == ID_GAMESHARE){ gameshare_rejoindre(h); return 0; }
        if (LOWORD(w) == ID_ROMSET){
            char f[MAX_PATH * 2] = ""; OPENFILENAMEA o; memset(&o, 0, sizeof o);
            o.lStructSize = sizeof o; o.hwndOwner = h; o.lpstrFile = f; o.nMaxFile = sizeof f;
            o.lpstrFilter = "vr.zip\0*.zip\0"; o.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
            if (GetOpenFileNameA(&o)) romset_choisi(h, f);
            return 0;
        }
        if (LOWORD(w) == ID_RACC){
            CoInitialize(0);
            char lanceur[MAX_PATH]; GetModuleFileNameA(0, lanceur, MAX_PATH);
            { const char *nb = strrchr(lanceur, '\\'); if (nb) memmove(lanceur, nb + 1, strlen(nb)); }
            int a = raccourci("vr.exe", "Virtua Racing", tr("Virtua Racing (native recompilation)"));
            int b = raccourci(LANCEUR ? lanceur : "launcher.exe", tr("Virtua Racing - Settings"), tr("Virtua Racing settings"));
            CoUninitialize();
            MessageBoxA(h, tr(a && b ? "Desktop shortcuts created:\n  Virtua Racing\n  Virtua Racing - Settings"
                                     : "Could not create the desktop shortcuts."), "Virtua Racing",
                        a && b ? MB_ICONINFORMATION : MB_ICONWARNING);
            return 0;
        }
        break;
    case WM_DROPFILES: {
        char f[MAX_PATH * 2];
        if (DragQueryFileA((HDROP)w, 0, f, sizeof f)) romset_choisi(h, f);
        DragFinish((HDROP)w); return 0; }
    case WM_CLOSE: DLG_FIN = 2; return 0;
    }
    return DefWindowProcA(h, m, w, l);
}
/* texte du monnayeur n : « chute 1 / chute 2 » lus dans les tables de la ROM */
static void texte_monnayeur(int n, char *t, size_t taille){
    if (!DONNEES_OK){ snprintf(t, taille, "%d", n); return; }
    const uint8_t *M = vr_memoire();
    #define LIT32(a) ((uint32_t)M[a] | ((uint32_t)M[(a)+1] << 8) | ((uint32_t)M[(a)+2] << 16) | ((uint32_t)M[(a)+3] << 24))
    uint32_t a1 = LIT32(0xFC81FAu + 4u*n), a2 = LIT32(0xFC8266u + 4u*n);
    char s1[40] = "", s2[40] = "";
    for (int i = 0; i < 39 && a1 && M[a1 + i]; i++) s1[i] = (char)M[a1 + i];
    for (int i = 0; i < 39 && a2 && M[a2 + i]; i++) s2[i] = (char)M[a2 + i];
    if (strstr(s1, "FREE")) snprintf(t, taille, "%s", tr("Free play"));
    else snprintf(t, taille, "%s  /  %s", s1, s2);
}
static void ouvrir_reglages(void){
    static int classe;
    HINSTANCE inst = GetModuleHandleA(0);
    if (!classe){
        WNDCLASSA wc; memset(&wc, 0, sizeof wc);
        wc.lpfnWndProc = dlg_proc; wc.hInstance = inst; wc.lpszClassName = "VROptions"; wc.hIcon = LoadIcon(inst, MAKEINTRESOURCE(1));
        wc.hCursor = LoadCursor(0, IDC_ARROW); wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
        RegisterClassA(&wc); classe = 1;
    }
    if (SON_OK) waveOutPause(SON);
    { int v = VIB; VIB = 0; vibrations(); VIB = v; }     /* pas de vibration menu ouvert */
    int L = 560, lig = 30, H = 560;          /* hauteur approchee pour centrer ; ajustee plus bas */
    RECT rf;
    if (FEN) GetWindowRect(FEN, &rf);
    else { rf.left = rf.top = 0; rf.right = GetSystemMetrics(SM_CXSCREEN); rf.bottom = GetSystemMetrics(SM_CYSCREEN) - 60; }
    int x = (rf.left + rf.right - L) / 2, y = (rf.top + rf.bottom - H) / 2; if (y < 0) y = 0;
    char titre_dlg[160];
    if (LANCEUR) snprintf(titre_dlg, sizeof titre_dlg, tr("Virtua Racing - Launcher - version %s"), VR_VERSION_FULL);
    else snprintf(titre_dlg, sizeof titre_dlg, "%s", tr("Virtua Racing - Options"));
    HWND d = CreateWindowExA(LANCEUR ? WS_EX_APPWINDOW : (WS_EX_DLGMODALFRAME | WS_EX_TOPMOST), "VROptions",
                             titre_dlg,
                             WS_POPUP | WS_CAPTION | WS_SYSMENU | (LANCEUR ? WS_MINIMIZEBOX : 0), x, y, L, H, FEN, 0, inst, 0);
    HFONT police = CreateFontA(-15, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, "Segoe UI");
    HFONT gras = CreateFontA(-15, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, "Segoe UI");
    HWND cb[NBORNE + NPC];
    int yy = 12;
    #define TEXTE(txt, fnt, xx, ww) do { HWND s_ = CreateWindowA("STATIC", tr(txt), WS_CHILD | WS_VISIBLE, xx, yy + 3, ww, 22, d, 0, inst, 0); SendMessageA(s_, WM_SETFONT, (WPARAM)fnt, 0); onglet_ajoute(s_); } while (0)
    /* onglets : Jeu (borne), Graphismes, Son et commandes, Reseau */
    { INITCOMMONCONTROLSEX ic = { sizeof ic, ICC_TAB_CLASSES }; InitCommonControlsEx(&ic); }
    static const char *const ONG[NONG] = { "Game (cabinet)", "Graphics", "Sound and controls", "Network" };
    HWND tab = CreateWindowExA(0, WC_TABCONTROLA, "", WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | WS_TABSTOP, 8, 8, L - 16, 300, d, 0, inst, 0);
    SendMessageA(tab, WM_SETFONT, (WPARAM)police, 0);
    for (int k = 0; k < NONG; k++){
        TCITEMA it; memset(&it, 0, sizeof it); it.mask = TCIF_TEXT; it.pszText = (char *)tr(ONG[k]);
        SendMessageA(tab, TCM_INSERTITEMA, (WPARAM)k, (LPARAM)&it);
    }
    RECT rt = { 0, 0, L - 16, 300 }; SendMessageA(tab, TCM_ADJUSTRECT, FALSE, (LPARAM)&rt);
    const int y0 = 8 + rt.top + 10;
    int ymax = y0;
    memset(ONGLET_N, 0, sizeof ONGLET_N);
    /* une ligne "libelle + liste" ; i < NBORNE : borne, sinon portage PC */
    #define LIGNE(i_) do { int ix_ = (i_); \
        const char *nom = ix_ < NBORNE ? BORNE[ix_].nom : P_NOMS[ix_ - NBORNE]; \
        TEXTE(nom, police, 24, 190); \
        HWND c = CreateWindowA("COMBOBOX", "", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, 220, yy, 310, 400, d, 0, inst, 0); \
        SendMessageA(c, WM_SETFONT, (WPARAM)police, 0); onglet_ajoute(c); \
        int n, cour; \
        if (ix_ < NBORNE){ \
            n = BORNE[ix_].n; cour = vr_reglage_lire(BORNE[ix_].k) - BORNE[ix_].base; \
            for (int j = 0; j < n; j++){ char t[96]; \
                if (BORNE[ix_].opts) snprintf(t, sizeof t, "%s", tr(BORNE[ix_].opts[j])); else texte_monnayeur(j, t, sizeof t); \
                SendMessageA(c, CB_ADDSTRING, 0, (LPARAM)t); } \
        } else { int p = ix_ - NBORNE; n = P_N[p]; cour = pc_lire(p); \
            for (int j = 0; j < n; j++) SendMessageA(c, CB_ADDSTRING, 0, (LPARAM)tr(P_OPTS[p][j])); } \
        if (cour < 0 || cour >= n) cour = 0; \
        SendMessageA(c, CB_SETCURSEL, (WPARAM)cour, 0); \
        cb[ix_] = c; yy += lig; } while (0)
    #define FIN_PAGE() do { if (yy > ymax) ymax = yy; } while (0)
    /* 1. Jeu : les reglages de la borne (mode test) + chrono */
    ONGLET_COUR = 0; yy = y0;
    if (LANCEUR){
        char z[MAX_PATH * 2]; romset_effectif(z, sizeof z);
        TEXTE("ROM set (vr.zip)", police, 24, 190);
        HWND ez = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", z[0] ? z : (DONNEES_OK ? tr("(files in donnees)") : tr("(none: drop vr.zip here)")),
                                  WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | ES_READONLY, 220, yy, 220, 24, d, 0, inst, 0);
        SendMessageA(ez, WM_SETFONT, (WPARAM)police, 0); onglet_ajoute(ez);
        HWND bz = CreateWindowA("BUTTON", tr("Browse..."), WS_CHILD | WS_VISIBLE | WS_TABSTOP, 446, yy - 1, 84, 26, d, (HMENU)(INT_PTR)ID_ROMSET, inst, 0);
        SendMessageA(bz, WM_SETFONT, (WPARAM)police, 0); onglet_ajoute(bz);
        yy += lig + 6;
    }
    TEXTE("As in the arcade cabinet's test mode", gras, 24, 500); yy += 30;
    for (int i = 0; i < NBORNE; i++) LIGNE(i);
    LIGNE(NBORNE + P_TEMPS);
    FIN_PAGE();
    /* 2. Graphismes */
    ONGLET_COUR = 1; yy = y0;
    TEXTE("PC port rendering", gras, 24, 500); yy += 30;
    for (int p = P_RENDU; p <= P_DIST; p++) LIGNE(NBORNE + p);
    FIN_PAGE();
    /* 3. Son et commandes */
    ONGLET_COUR = 2; yy = y0;
    TEXTE("Sound", gras, 24, 500); yy += 30;
    LIGNE(NBORNE + P_SON);
    yy += 10; TEXTE("Controls", gras, 24, 500); yy += 30;
    LIGNE(NBORNE + P_VIB);
    { HWND bc = CreateWindowA("BUTTON", tr("Keyboard, controller and wheel controls..."), WS_CHILD | WS_VISIBLE | WS_TABSTOP, 24, yy + 4, 300, 30, d, (HMENU)(INT_PTR)ID_CMD, inst, 0);
      SendMessageA(bc, WM_SETFONT, (WPARAM)police, 0); onglet_ajoute(bc); yy += 42; }
    TEXTE("Keys, XInput controller buttons, force feedback wheel (DirectInput).", police, 24, 510); yy += 24;
    FIN_PAGE();
    /* 4. Reseau : le mode est le reglage LINK ID du jeu (0x0C) */
    ONGLET_COUR = 3; yy = y0;
    TEXTE("Two linked cabinets", gras, 24, 500); yy += 30;
    static const char *const O_RESEAU[] = { "Off (single cabinet)", "Cabinet 1 (master)", "Cabinet 2 (slave)" };
    TEXTE("Role of this cabinet", police, 24, 190);
    HWND cb_res = CreateWindowA("COMBOBOX", "", WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST, 220, yy, 310, 200, d, 0, inst, 0);
    SendMessageA(cb_res, WM_SETFONT, (WPARAM)police, 0); onglet_ajoute(cb_res);
    for (int j = 0; j < 3; j++) SendMessageA(cb_res, CB_ADDSTRING, 0, (LPARAM)tr(O_RESEAU[j]));
    int role_avant = vr_reglage_lire(0x0C); if (role_avant > 2) role_avant = 0;
    SendMessageA(cb_res, CB_SETCURSEL, (WPARAM)role_avant, 0); yy += lig;
    char tmp[64];
    #define CHAMP(var, lib, texte) do { TEXTE(lib, police, 24, 190); var = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", texte, WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL, 220, yy, 310, 24, d, 0, inst, 0); SendMessageA(var, WM_SETFONT, (WPARAM)police, 0); onglet_ajoute(var); yy += lig; } while (0)
    /* mode simple : le maitre attend sur son port et s annonce sur le reseau
       local, l esclave le trouve seul ; adresse a saisir seulement par
       Internet (cote esclave). L anneau de MAME reste en option avancee. */
    HWND ed_pl, ed_h, ed_pd;
    snprintf(tmp, sizeof tmp, "%d", vr_reseau_port_local);   CHAMP(ed_pl, "Port", tmp);
    CHAMP(ed_h, "Master's address", vr_reseau_hote);
    TEXTE("(slave, over the Internet; empty = search the local network)", police, 24, 510); yy += 24;
    { char ip[64], t2[160]; vr_reseau_adresse_locale(ip, sizeof ip);
      snprintf(t2, sizeof t2, tr("This PC's address: %s"), ip); TEXTE(t2, police, 24, 510); yy += 24; }
    TEXTE(vr_reseau_actif ? vr_reseau_etat : "Just pick the role on each PC (same port on both sides).", police, 24, 510); yy += 34;
    TEXTE("Advanced", gras, 24, 500); yy += 28;
    HWND ck_mame = CreateWindowA("BUTTON", tr("MAME-compatible ring"), WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
                                 24, yy, 300, 24, d, 0, inst, 0);
    SendMessageA(ck_mame, WM_SETFONT, (WPARAM)police, 0); SendMessageA(ck_mame, BM_SETCHECK, vr_reseau_mode ? BST_CHECKED : BST_UNCHECKED, 0);
    onglet_ajoute(ck_mame); yy += lig;
    snprintf(tmp, sizeof tmp, "%d", vr_reseau_port_distant); CHAMP(ed_pd, "Other side's port (MAME)", tmp);
    FIN_PAGE();
    #undef LIGNE
    #undef FIN_PAGE
    /* cadre des onglets a la taille de la plus grande page, sous les controles */
    SetWindowPos(tab, HWND_BOTTOM, 8, 8, L - 16, ymax + 6 - 8, 0);
    ONGLET_TAB = tab; ONGLET_COUR = -1;
    SendMessageA(tab, TCM_SETCURSEL, (WPARAM)ONGLET_SEL, 0);
    onglet_montrer(ONGLET_SEL);
    yy = ymax + 16;
    if (LANCEUR){
        TEXTE("Settings are saved in the donnees folder (eeprom.bin, reglages_pc.txt).", police, 16, 530); yy += 20;
        TEXTE("In game, the O key opens this menu again.", police, 16, 530); yy += 30;
    } else {
        TEXTE("Cabinet settings are saved as in the test mode; some of them", police, 16, 530); yy += 20;
        TEXTE("only take effect at the next race (or the next start).", police, 16, 530); yy += 30;
    }
    HWND ok = CreateWindowA("BUTTON", tr(LANCEUR ? "Play" : "OK"), WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, L - 230, yy, 100, 30, d, (HMENU)(INT_PTR)ID_OK, inst, 0);
    HWND an = CreateWindowA("BUTTON", tr(LANCEUR ? "Quit" : "Cancel"), WS_CHILD | WS_VISIBLE | WS_TABSTOP, L - 122, yy, 100, 30, d, (HMENU)(INT_PTR)ID_ANNULER, inst, 0);
    SendMessageA(ok, WM_SETFONT, (WPARAM)police, 0); SendMessageA(an, WM_SETFONT, (WPARAM)police, 0);
    if (LANCEUR){
        HWND en = CreateWindowA("BUTTON", tr("Save"), WS_CHILD | WS_VISIBLE | WS_TABSTOP, 16, yy, 110, 30, d, (HMENU)(INT_PTR)ID_ENREG, inst, 0);
        SendMessageA(en, WM_SETFONT, (WPARAM)police, 0);
        HWND rc = CreateWindowA("BUTTON", tr("Desktop shortcuts"), WS_CHILD | WS_VISIBLE | WS_TABSTOP, 134, yy, 150, 30, d, (HMENU)(INT_PTR)ID_RACC, inst, 0);
        SendMessageA(rc, WM_SETFONT, (WPARAM)police, 0);
        HWND ba = CreateWindowA("BUTTON", tr("Generate the Android version"), WS_CHILD | WS_VISIBLE | WS_TABSTOP, 16, yy + 38, 268, 30, d, (HMENU)(INT_PTR)ID_ANDROID, inst, 0);
        SendMessageA(ba, WM_SETFONT, (WPARAM)police, 0);
        HWND bg = CreateWindowA("BUTTON", tr("Join a phone game (Gameshare)"), WS_CHILD | WS_VISIBLE | WS_TABSTOP, 292, yy + 38, L - 314, 30, d, (HMENU)(INT_PTR)ID_GAMESHARE, inst, 0);
        SendMessageA(bg, WM_SETFONT, (WPARAM)police, 0);
        DragAcceptFiles(d, TRUE);
    }
    /* ajuste la hauteur a ce qui a ete place */
    RECT rc = { 0, 0, L, yy + (LANCEUR ? 82 : 44) }; AdjustWindowRectEx(&rc, WS_POPUP | WS_CAPTION | WS_SYSMENU, FALSE, WS_EX_DLGMODALFRAME);
    SetWindowPos(d, HWND_TOPMOST, x, y, rc.right - rc.left, rc.bottom - rc.top, 0);
    if (FEN) EnableWindow(FEN, FALSE);
    ShowWindow(d, SW_SHOW); SetForegroundWindow(d); SetFocus(tab);
    DLG_FIN = 0;
    MSG msg;
    if (DLG_CAPTURE){
        /* essai : capture de chaque onglet (essai_options.ppm, _1, _2, _3) puis fermeture */
        for (int k = 0; k < NONG; k++){
            SendMessageA(tab, TCM_SETCURSEL, (WPARAM)k, 0); onglet_montrer(k);
            char nm[32]; if (k) snprintf(nm, sizeof nm, "essai_options_%d", k); else snprintf(nm, sizeof nm, "essai_options");
            capture_fenetre(d, nm);
        }
        onglet_montrer(0);
        ouvrir_commandes(d);
        DLG_FIN = 2;
    }
    while (!DLG_FIN && GetMessageA(&msg, 0, 0, 0)){
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE){ DLG_FIN = 2; continue; }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN){ DLG_FIN = 1; continue; }
        if (!IsDialogMessageA(d, &msg)){ TranslateMessage(&msg); DispatchMessageA(&msg); }
    }
    if (DLG_FIN == 1 || DLG_FIN == 3 || DLG_FIN == 4){
        for (int i = 0; i < NBORNE + NPC; i++){
            int v = (int)SendMessageA(cb[i], CB_GETCURSEL, 0, 0); if (v < 0) continue;
            if (i < NBORNE){ if (DONNEES_OK && vr_reglage_lire(BORNE[i].k) != v + BORNE[i].base) vr_reglage_ecrire(BORNE[i].k, v + BORNE[i].base); }
            else pc_ecrire(i - NBORNE, v);
        }
        { char t[128]; int v;
          GetWindowTextA(ed_pl, t, sizeof t); v = atoi(t); if (v > 0 && v < 65536) vr_reseau_port_local = v;
          GetWindowTextA(ed_pd, t, sizeof t); v = atoi(t); if (v > 0 && v < 65536) vr_reseau_port_distant = v;
          GetWindowTextA(ed_h, t, sizeof t); { char *q = t; while (*q == ' ') q++; char *z = q + strlen(q); while (z > q && z[-1] == ' ') *--z = 0;
            snprintf(vr_reseau_hote, sizeof vr_reseau_hote, "%s", strcmp(q, "auto") ? q : ""); }
          vr_reseau_mode = SendMessageA(ck_mame, BM_GETCHECK, 0, 0) == BST_CHECKED;
          int role = (int)SendMessageA(cb_res, CB_GETCURSEL, 0, 0);
          if (role >= 0 && role != role_avant && DONNEES_OK){
              vr_reglage_ecrire(0x0C, role);
              if (!LANCEUR) RELANCER = MessageBoxA(d, tr("The link role changes when the game starts.\nRestart the game now?"),
                                     "Virtua Racing", MB_YESNO | MB_ICONQUESTION) == IDYES;
          } }
        pc_sauver();
    }
    if (LANCEUR){
        /* Jouer : le jeu dans son propre processus, puis le lanceur se ferme ;
           Enregistrer : on reste ; Quitter : rien n est ecrit */
        if (DLG_FIN == 1){
            char exe[MAX_PATH]; GetModuleFileNameA(0, exe, MAX_PATH);
            char *b = strrchr(exe, '\\'); if (b) b[1] = 0;
            strncat(exe, "vr.exe", MAX_PATH - strlen(exe) - 1);
            STARTUPINFOA si; PROCESS_INFORMATION pi; memset(&si, 0, sizeof si); si.cb = sizeof si;
            if (CreateProcessA(exe, 0, 0, 0, FALSE, 0, 0, 0, &si, &pi)){ CloseHandle(pi.hProcess); CloseHandle(pi.hThread); }
            else MessageBoxA(d, tr("vr.exe not found next to the launcher."), "Virtua Racing", MB_ICONERROR);
        }
        ONGLET_TAB = 0; DestroyWindow(d); DeleteObject(police); DeleteObject(gras);
        if (DLG_FIN == 3){ ouvrir_reglages(); return; }     /* enregistre : on rouvre, a jour */
        if (DLG_FIN == 4){                                    /* new ROM set: restart the launcher to load it */
            char exe[MAX_PATH]; GetModuleFileNameA(0, exe, MAX_PATH);
            char cmd[MAX_PATH + 32]; snprintf(cmd, sizeof cmd, "\"%s\" -lanceur", exe);
            STARTUPINFOA si; PROCESS_INFORMATION pi; memset(&si, 0, sizeof si); si.cb = sizeof si;
            if (CreateProcessA(exe, cmd, 0, 0, FALSE, 0, 0, 0, &si, &pi)){ CloseHandle(pi.hProcess); CloseHandle(pi.hThread); }
        }
        ExitProcess(0);
    }
    EnableWindow(FEN, TRUE);
    ONGLET_TAB = 0; DestroyWindow(d); DeleteObject(police); DeleteObject(gras);
    SetForegroundWindow(FEN); SetFocus(FEN);
    if (SON_OK) waveOutRestart(SON);
    PROCHAINE.QuadPart = 0;
}

static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l){
    switch (m){
    case WM_CLOSE: QUITTER = 1; return 0;
    case WM_KEYDOWN:
        if (w == VK_ESCAPE) QUITTER = 1;
        else if (w == VK_F5 && GL_OK) MODE_GPU = !MODE_GPU;
        else if (w == VK_F6){ LISSE = !LISSE; vr_rendu_lissage(LISSE ? 50.0f : 0.0f); }
        else if (w == VK_F7){ AA = AA == 0 ? 4 : AA == 4 ? 8 : 0; if (AA > AA_MAX) AA = 0; }
        else if (w == VK_F8) TRAME = !TRAME;
        else if (w == VK_F11) basculer_plein_ecran();
        else if (w == 'M') SON_MUET = !SON_MUET;
        else if (w == 'W') FORMAT = (FORMAT + 1) % 3;
        else if (w == 'D') vr_distance = vr_distance == 0 ? 5 : vr_distance == 5 ? 8 : 0;
        else if (w == 'T') vr_temps_infini = !vr_temps_infini;
        else if (w == 'O') OUVRIR_OPTIONS = 1;
        else if (w == 'R') RT_ON = !RT_ON;   /* ouvert hors du traitement du message */
        return 0;
    case WM_SYSKEYDOWN:
        if (w == VK_RETURN){ basculer_plein_ecran(); return 0; }   /* Alt+Entree */
        break;
    case WM_PAINT: { PAINTSTRUCT ps; BeginPaint(h, &ps); EndPaint(h, &ps); return 0; }
    case WM_ERASEBKGND: return 1;
    }
    return DefWindowProcA(h, m, w, l);
}

static void quitter(void){
    if (GS_ROLE_AVANT >= 0){ vr_reglage_ecrire(0x0C, GS_ROLE_AVANT); GS_ROLE_AVANT = -1; }   /* Gameshare: own role back */
    vr_volant_cmd = 0; VIB = 0; vibrations();       /* ne pas laisser la manette vibrer */
    vr_volant_fin();
    vr_nvram_sauver();
    vr_reseau_fermer();
    if (SON_OK){ waveOutReset(SON); waveOutClose(SON); }
    if (ENR) fclose(ENR);
    timeEndPeriod(1);
    ExitProcess(0);
}

/* ------------------------------------------------ appele a chaque balayage */
void vr_frontal_trame(void){
    MSG msg;
    while (PeekMessageA(&msg, 0, 0, 0, PM_REMOVE)){ TranslateMessage(&msg); DispatchMessageA(&msg); }
    if (QUITTER) quitter();
    if (OUVRIR_OPTIONS){ OUVRIR_OPTIONS = 0; ouvrir_reglages(); }
    if (RELANCER){
        /* relance : un nouveau processus, puis sortie propre de celui-ci */
        char exe[MAX_PATH]; GetModuleFileNameA(0, exe, MAX_PATH);
        STARTUPINFOA si; PROCESS_INFORMATION pi; memset(&si, 0, sizeof si); si.cb = sizeof si;
        vr_nvram_sauver(); vr_reseau_fermer();
        if (CreateProcessA(exe, 0, 0, 0, FALSE, 0, 0, 0, &si, &pi)){ CloseHandle(pi.hProcess); CloseHandle(pi.hThread); }
        quitter();
    }
    if (ESSAI_TRAME){
        /* entrees du script d essai (trame port valeur), rendu seulement a la trame visee */
        static unsigned T[512]; static uint8_t P[512], V[512]; static int N = -1;
        if (N < 0){ N = 0; FILE *f = fopen(ESSAI_SCRIPT, "r"); char l[128]; unsigned t, p, v;
            while (f && fgets(l, sizeof l, f) && N < 512) if (l[0] != '#' && sscanf(l, "%u %X %X", &t, &p, &v) == 3){ T[N] = t; P[N] = (uint8_t)p; V[N] = (uint8_t)v; N++; }
            if (f) fclose(f); }
        for (int i = 0; i < N; i++) if (T[i] == vr_trame() + 1) vr_entrees[P[i] >> 1] = V[i];
        if (SON_OK){
            son_trame();
            for (int garde = 0; son_en_file() > SON_AVANCE && garde < 200; garde++) Sleep(1);
            if ((int)vr_trame() == ESSAI_TRAME - 300){ QueryPerformanceCounter(&ESSAI_T0); ESSAI_T0_TRAME = (int)vr_trame(); }
        }
        if ((int)vr_trame() == ESSAI_TRAME - 50){
            char nom[MAX_PATH + 64]; snprintf(nom, sizeof nom, "%s\\essai_options.txt", DOSSIER);
            FILE *f = fopen(nom, "r"); if (f){ fclose(f); DLG_CAPTURE = 1; ouvrir_reglages(); DLG_CAPTURE = 0; }
        }
        /* les 240 dernieres trames sont dessinees (mesure du temps GPU) */
        if ((int)vr_trame() > ESSAI_TRAME - ESSAI_MESURE && GL_OK){
            LARGE_INTEGER a, b; QueryPerformanceCounter(&a); rendu_trame(); QueryPerformanceCounter(&b);
            ESSAI_RENDU += (double)(b.QuadPart - a.QuadPart) / (double)FREQ.QuadPart; ESSAI_NRENDU++;
        }
        else if (vr_rendu3d_actif()) vr_rendu_envois(vr_memoire(), vr_liste_affichee());
        if ((int)vr_trame() > ESSAI_TRAME) ExitProcess(2);
        return;
    }
    lire_commandes();
    vibrations();
    enr_trame();
    if (GL_OK) rendu_trame(); else rendu_gdi();

    /* cadence d origine : 16 MHz / (656 x 424) = 57,52 Hz. Avec le son, c est
       l horloge audio qui mene ; sans, le compteur de performance. */
    LARGE_INTEGER t;
    if (SON_OK){
        son_trame();
        for (int garde = 0; son_en_file() > SON_AVANCE && garde < 200; garde++) if (!rendu_entre_deux()) Sleep(1);
    } else {
        QueryPerformanceCounter(&t);
        LONGLONG pas = (LONGLONG)((double)FREQ.QuadPart / VR_TRAME_HZ);
        if (PROCHAINE.QuadPart == 0 || t.QuadPart - PROCHAINE.QuadPart > FREQ.QuadPart / 4) PROCHAINE = t;
        PROCHAINE.QuadPart += pas;
        for (;;){
            QueryPerformanceCounter(&t);
            LONGLONG reste = PROCHAINE.QuadPart - t.QuadPart;
            if (reste <= 0) break;
            if (reste > FREQ.QuadPart / 250 && rendu_entre_deux()) continue;
            if (reste > FREQ.QuadPart / 500) Sleep(1);
        }
    }
    if (++n_images == 60){
        QueryPerformanceCounter(&t);
        double s = (double)(t.QuadPart - t_fps.QuadPart) / (double)FREQ.QuadPart;
        char titre[400]; size_t l;
        #define AJOUT(...) do { l = strlen(titre); snprintf(titre + l, sizeof titre - l, __VA_ARGS__); } while (0)
        snprintf(titre, sizeof titre, "Virtua Racing %s - %.1f %s", VR_VERSION, (interp_actif() ? n_rendus : n_images / 2.0) / s, tr("fps"));
        if (interp_actif()) AJOUT(" (%s)", tr("interpolated"));
        if (!GL_OK) AJOUT(" - %s", tr("software (OpenGL unavailable)"));
        else if (!MODE_GPU) AJOUT(" - %s", tr("software"));
        else {
            AJOUT(" - GPU, %s, ", tr(LISSE ? "smooth lighting" : "original lighting"));
            if (AA) AJOUT("AA x%d", AA); else AJOUT("%s", tr("no AA"));
            if (RT_ON){ if (RT_OK) AJOUT(" - %s %d/px%s %.1f ms", tr("ray tracing"), vr_rt_spp, RT_DIV > 1 ? " (1/2)" : "", RT_MS);
                        else AJOUT(" - %s", tr("ray tracing unavailable")); }
            AJOUT(" - %s%s - %s %s", format_large() ? "16:9" : "4:3", FORMAT ? " *" : "", tr("draw distance"),
                  vr_distance == 0 ? tr("original") : vr_distance == 5 ? "x2" : "x3");
        }
        if (!SON_OK) AJOUT(" - %s", tr("no sound")); else if (SON_MUET) AJOUT(" - %s", tr("sound muted"));
        if (vr_temps_infini) AJOUT(" - %s", tr("INFINITE TIME"));
        AJOUT(" - %s %+d", tr("wheel"), volant_envoye);
        if (vr_reseau_actif) AJOUT(" - %s: %s", tr("link"), vr_reseau_etat);
        #undef AJOUT
        SetWindowTextA(FEN, titre);
        /* journal du reseau : chaque changement d etat dans donnees\reseau.txt */
        if (vr_reseau_actif && !ESSAI_TRAME){
            static char prec[128]; static int ouvert;
            if (strcmp(prec, vr_reseau_etat)){
                char nom[MAX_PATH + 64]; snprintf(nom, sizeof nom, "%s\\reseau.txt", DOSSIER);
                FILE *f = fopen(nom, ouvert ? "a" : "w");
                if (f){ SYSTEMTIME st; GetLocalTime(&st);
                    if (!ouvert){ char ip[64]; vr_reseau_adresse_locale(ip, sizeof ip);
                        fprintf(f, "role %d, port %d, maitre %s, mode %s, ce PC %s\n", vr_reglage_eeprom(0x0C), vr_reseau_port_local,
                                vr_reseau_hote[0] ? vr_reseau_hote : "auto", vr_reseau_mode ? "anneau MAME" : "simple", ip); }
                    fprintf(f, "%02d:%02d:%02d trame %u : %s\n", st.wHour, st.wMinute, st.wSecond, vr_trame(), vr_reseau_etat); fclose(f); }
                ouvert = 1; snprintf(prec, sizeof prec, "%s", vr_reseau_etat);
            }
        }
        t_fps = t; n_images = 0; n_rendus = 0;
    }
}

static void erreur(const char *m){ MessageBoxA(FEN, m, "Virtua Racing", MB_ICONERROR); }
extern void (*vr_rappel_erreur)(const char *);

int WINAPI WinMain(HINSTANCE inst, HINSTANCE prec, LPSTR ligne, int montrer){
    (void)prec;
    GetModuleFileNameA(0, DOSSIER, MAX_PATH);
    char *s = strrchr(DOSSIER, '\\'); if (s) *s = 0;
    strncat(DOSSIER, "\\donnees", MAX_PATH - strlen(DOSSIER) - 1);
    CreateDirectoryA(DOSSIER, 0);                 /* settings, EEPROM, NVRAM, logs */
    langue_charger();
    /* launcher: launcher.exe (or Lanceur.exe), or vr.exe -lanceur. No game
       window, no V60 started. */
    { char exe[MAX_PATH]; GetModuleFileNameA(0, exe, MAX_PATH);
      const char *n = strrchr(exe, '\\'); n = n ? n + 1 : exe;
      if (!_strnicmp(n, "lanceur", 7) || !_strnicmp(n, "launcher", 8)) LANCEUR = 1; }
    if (ligne && strstr(ligne, "-lanceur")) LANCEUR = 1;
    romset_lire_reglage();
    romset_ouvrir();
#ifdef VR_JEU_EXTERNE
    if (!jeu_genere() && !LANCEUR) return 1;
#endif
    DONNEES_OK = !vr_machine_init(DOSSIER) && !vr_rendu_init(DOSSIER);
    if (!DONNEES_OK && !LANCEUR){
        MessageBoxA(0, tr("Virtua Racing's ROM set was not found.\n\nOpen the launcher and drop MAME's vr.zip on its window,\nor put vr.zip next to vr.exe."), "Virtua Racing", MB_ICONERROR);
        return 1;
    }
    commandes_defaut();
    if (LANCEUR){
        xinput_charger();
        GL_OK = 1; AA_MAX = 8;        /* pas de contexte ici : on suppose le GPU present */
        if (ligne && strstr(ligne, "-autoboot_script")) DLG_CAPTURE = 1;   /* essai : capture puis sortie */
        if (DONNEES_OK) vr_reglages_depuis_eeprom();
        { char t[MAX_PATH + 64]; snprintf(t, sizeof t, "%s\\essai_rdpack.txt", DOSSIER);
          if (ligne && strstr(ligne, "-autoboot_script") && fichier_existe(t)){ SILENCE = 1; android_generer(0); return 0; } }
        vr_distance = 5;
        pc_charger();
        ouvrir_reglages();
        return 0;
    }
    WNDCLASSA wc; memset(&wc, 0, sizeof wc);
    wc.style = CS_OWNDC; wc.lpfnWndProc = proc; wc.hInstance = inst; wc.lpszClassName = "VirtuaRacing";
    wc.hCursor = LoadCursor(0, IDC_ARROW); wc.hIcon = LoadIcon(inst, MAKEINTRESOURCE(1));
    RegisterClassA(&wc);
    RECT r = { 0, 0, VR_LARG * 2, VR_HAUT * 2 };
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    FEN = CreateWindowA("VirtuaRacing", "Virtua Racing " VR_VERSION, WS_OVERLAPPEDWINDOW,
                        CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, 0, 0, inst, 0);
    DC = GetDC(FEN);
    /* essai automatique : lance avec "-autoboot_script" (outil de test) */
    if (ligne && strstr(ligne, "-autoboot_script")){
        static char sc[MAX_PATH + 32]; snprintf(sc, sizeof sc, "%s\\entrees_essai.txt", DOSSIER);
        ESSAI_SCRIPT = sc; ESSAI_TRAME = 1000; AA = 4;
        /* donnees/essai_rt.txt : "trame rayons spp qualite" */
        char nom[MAX_PATH + 64]; snprintf(nom, sizeof nom, "%s\\essai_rt.txt", DOSSIER);
        FILE *f = fopen(nom, "r");
        if (f){ int t, r, sp, q, m; if (fscanf(f, "%d %d %d %d", &t, &r, &sp, &q) == 4){ ESSAI_TRAME = t; RT_ON = r; vr_rt_spp = sp > 0 ? sp : 1; RT_AUTO = sp <= 0; vr_rt_qualite = q; }
                if (fscanf(f, "%d", &m) == 1 && m >= 1 && m <= 280) ESSAI_MESURE = m; fclose(f);
                /* meme depart que vr_tete : NVRAM de reference */
                static char nv[MAX_PATH + 64]; snprintf(nv, sizeof nv, "%s\\nvram_ref.bin", DOSSIER); vr_nvram_fichier = nv; }
        SetWindowPos(FEN, 0, 0, 0, 992 + 16, 768 + 39, SWP_NOMOVE | SWP_NOZORDER);
    }
    GL_OK = gl_init();
    if (ESSAI_TRAME && !GL_OK){
        char nom[MAX_PATH + 64]; snprintf(nom, sizeof nom, "%s\\essai_gl.txt", DOSSIER);
        FILE *f = fopen(nom, "w"); if (f){ fprintf(f, "ECHEC OpenGL : %s\n", GL_ERREUR); fclose(f); }
        return 3;
    }
    if (!GL_OK && !ESSAI_TRAME){
        char m[1400]; snprintf(m, sizeof m, tr("GPU rendering unavailable, using the software renderer.\n\n%s"), GL_ERREUR);
        MessageBoxA(0, m, "Virtua Racing", MB_ICONWARNING);
    }
    memset(&BMI, 0, sizeof BMI);
    BMI.bmiHeader.biSize = sizeof BMI.bmiHeader;
    BMI.bmiHeader.biWidth = VR_LARG; BMI.bmiHeader.biHeight = -VR_HAUT;
    BMI.bmiHeader.biPlanes = 1; BMI.bmiHeader.biBitCount = 32; BMI.bmiHeader.biCompression = BI_RGB;
    ShowWindow(FEN, montrer); UpdateWindow(FEN);
    QueryPerformanceFrequency(&FREQ); QueryPerformanceCounter(&t_fps);
    timeBeginPeriod(1);
    xinput_charger();
    if (!ESSAI_TRAME) vr_volant_init(FEN);
    vr_rappel_erreur = erreur;
    son_init();
    vr_distance = 5;                  /* distance d affichage allongee par defaut */
    if (!ESSAI_TRAME) pc_charger();
    if (ESSAI_TRAME){
        vr_nvram_active = 0;      /* un essai ne touche ni nvram.bin ni eeprom.bin */
        /* essai reseau : donnees/essai_reseau.txt = "role port_local hote port_distant" */
        char nom[MAX_PATH + 64]; snprintf(nom, sizeof nom, "%s\\essai_reseau.txt", DOSSIER);
        FILE *f = fopen(nom, "r"); int role;
        /* "role port_local hote port_distant [mode]" ; hote "auto" = recherche */
        if (f){ if (fscanf(f, "%d %d %127s %d", &role, &vr_reseau_port_local, vr_reseau_hote, &vr_reseau_port_distant) == 4){
                    vr_reglage_ecrire(0x0C, role);
                    if (fscanf(f, "%d", &vr_reseau_mode) != 1) vr_reseau_mode = 1;     /* anciens essais : anneau */
                    if (!strcmp(vr_reseau_hote, "auto")) vr_reseau_hote[0] = 0; }
                fclose(f); }
    }
    /* role reseau : LINK ID de l EEPROM, que le jeu relit au demarrage (FE08DD).
       Pas la copie de travail : elle sort de nvram.bin (derniere partie) et
       ignorait un role choisi dans le Lanceur -> carte muette, le jeu restait
       sur THIS IS MASTER CONTROLLER (test de kazuyette sur deux PC, 27/09) */
    /* "-gameshare <next cabinet>": the launcher joined a phone's link session (RecompDroid Gameshare): this PC is a
       slave of the ring (the board numbers the cabinets), for this game only (its own role comes back in quitter) */
    { const char *g = ligne ? strstr(ligne, "-gameshare ") : 0;
      if (g && DONNEES_OK){ char nx[64] = ""; int nb = 0; sscanf(g + 11, "%63s %d", nx, &nb);
          if (nx[0]){ GS_ROLE_AVANT = vr_reglage_eeprom(0x0C); vr_reglages_depuis_eeprom(); vr_reglage_ecrire(0x0C, 2);
                      /* two cabinets: simple mode (the next one is the master; two frames in flight absorb Wi-Fi
                         jitter); more: MAME's ring */
                      vr_reseau_mode = nb == 2 ? 0 : 1; vr_reseau_port_local = vr_reseau_port_distant = 15112;
                      snprintf(vr_reseau_hote, sizeof vr_reseau_hote, "%s", nx); } } }
    { int role = vr_reglage_eeprom(0x0C); vr_reseau_actif = role == 1 || role == 2; }
    if (!ESSAI_TRAME) enr_init();
    vr_machine_lancer();          /* ne revient pas : le jeu tourne */
    quitter();
    return 0;
}
