/* Virtua Racing, recompile pour PC : volant a retour de force.
 *
 * Le jeu pilote le moteur du volant de la borne par un octet (C00022, voir
 * vr_machine.c et claude/retour-de-force.md) :
 *   1X ressort, 2X embrayage (volant libre), 3X centrage (croit avec la
 *   vitesse), 4X decentrage (secousses), 5X coup a gauche, 6X coup a droite.
 * On les rend avec trois effets DirectInput : un RESSORT (1X/3X : coefficient
 * X/15 ; 2X : nul), une FORCE CONSTANTE (5X/6X : X/15 vers la gauche /
 * droite) et une SINUSOIDE (4X : secousses, X/15). Hors course, seul un
 * ressort doux reste (le volant ne flotte pas au menu).
 *
 * Sens : pour DirectInput, la direction d un effet est celle D OU VIENT la
 * force ; avec un axe et la direction +1, une amplitude positive pousse
 * donc vers la GAUCHE. Le reglage volant_ffb_inverse retourne tout, au cas
 * ou un pilote fasse autrement (ecrit sans volant pour essayer). */
#define DIRECTINPUT_VERSION 0x0800
#include <windows.h>
#include <dinput.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "vr_volant.h"

vr_volant_etat vr_volant;
const char *const VV_NOMS_AXES[VV_AXES] = { "X axis", "Y axis", "Z axis", "Rx axis", "Ry axis", "Rz axis", "Slider 1", "Slider 2" };

typedef HRESULT (WINAPI *di8create_t)(HINSTANCE, DWORD, REFIID, LPVOID *, LPUNKNOWN);
static IDirectInput8A *DI;
static IDirectInputDevice8A *DEV;
static IDirectInputEffect *E_RESSORT, *E_FORCE, *E_SINUS;
static GUID G_DEV; static int TROUVE;
static long REPOS[VV_AXES]; static int REPOS_OK, NLUES;

static BOOL CALLBACK enum_dev(LPCDIDEVICEINSTANCEA d, LPVOID p){
    (void)p;
    if (GET_DIDEVICE_TYPE(d->dwDevType) != DI8DEVTYPE_DRIVING) return DIENUM_CONTINUE;
    G_DEV = d->guidInstance; TROUVE = 1;
    snprintf(vr_volant.nom, sizeof vr_volant.nom, "%s", d->tszProductName);
    return DIENUM_STOP;
}
static BOOL CALLBACK enum_axe(LPCDIDEVICEOBJECTINSTANCEA o, LPVOID p){
    IDirectInputDevice8A *dev = p;
    DIPROPRANGE r; memset(&r, 0, sizeof r);
    r.diph.dwSize = sizeof r; r.diph.dwHeaderSize = sizeof r.diph;
    r.diph.dwHow = DIPH_BYID; r.diph.dwObj = o->dwType; r.lMin = -1000; r.lMax = 1000;
    IDirectInputDevice8_SetProperty(dev, DIPROP_RANGE, &r.diph);
    return DIENUM_CONTINUE;
}
static IDirectInputEffect *effet(REFGUID g, void *param, DWORD taille){
    DWORD axes[1] = { DIJOFS_X }; LONG dir[1] = { 1 };
    DIEFFECT e; memset(&e, 0, sizeof e);
    e.dwSize = sizeof e; e.dwFlags = DIEFF_CARTESIAN | DIEFF_OBJECTOFFSETS;
    e.dwDuration = INFINITE; e.dwGain = DI_FFNOMINALMAX; e.dwTriggerButton = DIEB_NOTRIGGER;
    e.cAxes = 1; e.rgdwAxes = axes; e.rglDirection = dir;
    e.cbTypeSpecificParams = taille; e.lpvTypeSpecificParams = param;
    IDirectInputEffect *fx = 0;
    if (FAILED(IDirectInputDevice8_CreateEffect(DEV, g, &e, &fx, 0))) return 0;
    IDirectInputEffect_Start(fx, 1, 0);
    return fx;
}
int vr_volant_init(HWND fen){
    memset(&vr_volant, 0, sizeof vr_volant);
    HMODULE m = LoadLibraryA("dinput8.dll"); if (!m) return 0;
    di8create_t cree = (di8create_t)(void *)GetProcAddress(m, "DirectInput8Create"); if (!cree) return 0;
    if (FAILED(cree(GetModuleHandleA(0), DIRECTINPUT_VERSION, &IID_IDirectInput8A, (void **)&DI, 0))) return 0;
    IDirectInput8_EnumDevices(DI, DI8DEVCLASS_GAMECTRL, enum_dev, 0, DIEDFL_ATTACHEDONLY);
    if (!TROUVE) return 0;
    if (FAILED(IDirectInput8_CreateDevice(DI, &G_DEV, &DEV, 0))) return 0;
    IDirectInputDevice8_SetDataFormat(DEV, &c_dfDIJoystick2);
    IDirectInputDevice8_EnumObjects(DEV, enum_axe, DEV, DIDFT_AXIS);
    DIDEVCAPS caps; memset(&caps, 0, sizeof caps); caps.dwSize = sizeof caps;
    IDirectInputDevice8_GetCapabilities(DEV, &caps);
    int ff = (caps.dwFlags & DIDC_FORCEFEEDBACK) != 0;
    /* le retour de force exige l acces exclusif */
    if (FAILED(IDirectInputDevice8_SetCooperativeLevel(DEV, fen, (ff ? DISCL_EXCLUSIVE : DISCL_NONEXCLUSIVE) | DISCL_BACKGROUND))) ff = 0;
    IDirectInputDevice8_Acquire(DEV);
    vr_volant.present = 1;
    if (ff){
        DIPROPDWORD ac; memset(&ac, 0, sizeof ac);
        ac.diph.dwSize = sizeof ac; ac.diph.dwHeaderSize = sizeof ac.diph; ac.diph.dwHow = DIPH_DEVICE;
        ac.dwData = DIPROPAUTOCENTER_OFF;
        IDirectInputDevice8_SetProperty(DEV, DIPROP_AUTOCENTER, &ac.diph);
        DICONDITION c; memset(&c, 0, sizeof c);
        c.lPositiveCoefficient = c.lNegativeCoefficient = 2000; c.dwPositiveSaturation = c.dwNegativeSaturation = 10000;
        E_RESSORT = effet(&GUID_Spring, &c, sizeof c);
        DICONSTANTFORCE f = { 0 };
        E_FORCE = effet(&GUID_ConstantForce, &f, sizeof f);
        DIPERIODIC s; memset(&s, 0, sizeof s); s.dwPeriod = 70000;   /* ~14 Hz */
        E_SINUS = effet(&GUID_Sine, &s, sizeof s);
        vr_volant.ffb = E_RESSORT || E_FORCE || E_SINUS;
    }
    return 1;
}
void vr_volant_lire(void){
    if (!DEV) return;
    DIJOYSTATE2 j;
    if (FAILED(IDirectInputDevice8_Poll(DEV))) IDirectInputDevice8_Acquire(DEV);
    if (FAILED(IDirectInputDevice8_GetDeviceState(DEV, sizeof j, &j))){ IDirectInputDevice8_Acquire(DEV); return; }
    long v[VV_AXES] = { j.lX, j.lY, j.lZ, j.lRx, j.lRy, j.lRz, j.rglSlider[0], j.rglSlider[1] };
    /* position de repos des pedales (pieds leves) : prise a la 10e lecture,
       certains pilotes renvoient des zeros juste apres l acquisition */
    if (!REPOS_OK){ if (++NLUES >= 10){ for (int k = 0; k < VV_AXES; k++) REPOS[k] = v[k]; REPOS_OK = 1; } else return; }
    vr_volant.volant = v[0] / 1000.0f;
    for (int k = 0; k < VV_AXES; k++){
        float e = fabsf((float)(v[k] - REPOS[k])) / 2000.0f;
        vr_volant.axe[k] = e > 1.0f ? 1.0f : e;
    }
    vr_volant.boutons = 0;
    for (int b = 0; b < 32; b++) if (j.rgbButtons[b] & 0x80) vr_volant.boutons |= 1u << b;
}
static void ressort(long coef){
    if (!E_RESSORT) return;
    DICONDITION c; memset(&c, 0, sizeof c);
    c.lPositiveCoefficient = c.lNegativeCoefficient = coef; c.dwPositiveSaturation = c.dwNegativeSaturation = 10000;
    DIEFFECT e; memset(&e, 0, sizeof e); e.dwSize = sizeof e;
    e.cbTypeSpecificParams = sizeof c; e.lpvTypeSpecificParams = &c;
    IDirectInputEffect_SetParameters(E_RESSORT, &e, DIEP_TYPESPECIFICPARAMS);
}
static void force(long mag){
    if (!E_FORCE) return;
    DICONSTANTFORCE f = { mag };
    DIEFFECT e; memset(&e, 0, sizeof e); e.dwSize = sizeof e;
    e.cbTypeSpecificParams = sizeof f; e.lpvTypeSpecificParams = &f;
    IDirectInputEffect_SetParameters(E_FORCE, &e, DIEP_TYPESPECIFICPARAMS);
}
static void sinus(DWORD mag){
    if (!E_SINUS) return;
    DIPERIODIC s; memset(&s, 0, sizeof s); s.dwMagnitude = mag; s.dwPeriod = 70000;
    DIEFFECT e; memset(&e, 0, sizeof e); e.dwSize = sizeof e;
    e.cbTypeSpecificParams = sizeof s; e.lpvTypeSpecificParams = &s;
    IDirectInputEffect_SetParameters(E_SINUS, &e, DIEP_TYPESPECIFICPARAMS);
}
void vr_volant_ffb(uint8_t cmd, int course, float gain, int inverse){
    if (!vr_volant.ffb) return;
    static long pr = -1, pf = -1; static DWORD ps = 0xFFFFFFFFu;
    int f = cmd & 15, t = cmd >> 4;
    long r = 1500, fc = 0; DWORD sn = 0;
    if (course){
        if (t == 1 || t == 3) r = 1000 + f * 600;       /* ressort / centrage : durcit avec la vitesse */
        else if (t == 2) r = 0;                          /* embrayage : volant libre */
        if (t == 4) sn = (DWORD)(f * 10000 / 15 * 0.6f);
        if (t == 5) fc =  f * 10000 / 15;                /* vers la gauche (voir l en-tete) */
        if (t == 6) fc = -f * 10000 / 15;
    }
    r = (long)(r * gain); fc = (long)(fc * gain * (inverse ? -1 : 1)); sn = (DWORD)(sn * gain);
    if (r != pr){ ressort(r); pr = r; }
    if (fc != pf){ force(fc); pf = fc; }
    if (sn != ps){ sinus(sn); ps = sn; }
}
void vr_volant_fin(void){
    if (E_RESSORT){ IDirectInputEffect_Stop(E_RESSORT); IDirectInputEffect_Release(E_RESSORT); E_RESSORT = 0; }
    if (E_FORCE){ IDirectInputEffect_Stop(E_FORCE); IDirectInputEffect_Release(E_FORCE); E_FORCE = 0; }
    if (E_SINUS){ IDirectInputEffect_Stop(E_SINUS); IDirectInputEffect_Release(E_SINUS); E_SINUS = 0; }
    if (DEV){ IDirectInputDevice8_Unacquire(DEV); IDirectInputDevice8_Release(DEV); DEV = 0; }
    if (DI){ IDirectInput8_Release(DI); DI = 0; }
    TROUVE = 0; REPOS_OK = 0; NLUES = 0; memset(&vr_volant, 0, sizeof vr_volant);
}
