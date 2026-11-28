/* Couche HAL minimale pour le code V60 recompile de Virtua Racing.
   Modele memoire plat sur les 16 premiers Mo (tout ce que le jeu adresse),
   little-endian, avec journal des ecritures pour la verification. */
#ifndef V60HAL_H
#define V60HAL_H
#ifdef VR_JEU_TCC
/* compiled by libtcc on the player's machine (pc/vr_jeu.c): no system header,
   the runtime gives these functions itself */
typedef signed char int8_t; typedef unsigned char uint8_t;
typedef short int16_t; typedef unsigned short uint16_t;
typedef int int32_t; typedef unsigned int uint32_t;
typedef long long int64_t; typedef unsigned long long uint64_t;
typedef __SIZE_TYPE__ size_t;
void *memcpy(void *, const void *, size_t);
void *memset(void *, int, size_t);
void *memmove(void *, const void *, size_t);
float roundf(float); float floorf(float); float ceilf(float); float truncf(float);
#  ifdef _WIN32       /* Windows: data of the executable is reached through an import pointer */
#    define VR_IMPORT __declspec(dllimport)
#  endif
#else
#include <stdint.h>
#include <string.h>
#include <math.h>
#include <stdio.h>
#endif
#ifndef VR_IMPORT
#define VR_IMPORT
#endif

#define MEMSZ 0x1000000u
extern VR_IMPORT uint8_t  MEM[MEMSZ];
extern VR_IMPORT uint32_t R[32];

typedef struct { uint32_t addr; uint32_t val; uint8_t size; } wlog_t;
extern wlog_t WLOG[1u<<20];
extern uint32_t WLOGN;

static inline void logw(uint32_t a, uint32_t v, uint8_t s){
#ifdef V60_SANS_JOURNAL
    (void)a; (void)v; (void)s;          /* executable de jeu : pas de journal */
#else
    if (WLOGN < (1u<<20)) { WLOG[WLOGN].addr=a; WLOG[WLOGN].val=v; WLOG[WLOGN].size=s; WLOGN++; }
#endif
}
/* Crochet d ECRITURE, pour brancher un peripherique sur l espace memoire
   (le TGP se pilote par des ecritures en D80010 et D00000). Sans
   V60_ECRITURE le surcout est nul. */
#ifdef V60_ECRITURE
void v60_ecriture(uint32_t a, uint32_t v, int taille);
#  define WHOOK(a,v,s) v60_ecriture((a),(v),(s))
#else
#  define WHOOK(a,v,s) ((void)0)
#endif
static inline void W8 (uint32_t a, uint32_t v){ if(a<MEMSZ){ MEM[a]=(uint8_t)v; } logw(a,v&0xff,1); WHOOK(a,v&0xff,1); }
static inline void W16(uint32_t a, uint32_t v){ if(a+1<MEMSZ){ MEM[a]=(uint8_t)v; MEM[a+1]=(uint8_t)(v>>8);} logw(a,v&0xffff,2); WHOOK(a,v&0xffff,2); }
static inline void W32(uint32_t a, uint32_t v){ if(a+3<MEMSZ){ MEM[a]=(uint8_t)v; MEM[a+1]=(uint8_t)(v>>8); MEM[a+2]=(uint8_t)(v>>16); MEM[a+3]=(uint8_t)(v>>24);} logw(a,v,4); WHOOK(a,v,4); }
/* Certaines adresses ne sont pas de la memoire mais des registres de la carte
   d E/S : leur valeur change toute seule. Le harnais differentiel les rejoue a
   partir de la suite observee sur le materiel. Hors de ce harnais (V60_VOLATILE
   non defini) les lectures restent de simples acces memoire, sans surcout. */
#ifdef V60_VOLATILE
uint32_t v60_volatile_read(uint32_t a, int size, uint32_t fallback);
#  define VOL(a, sz, v) v60_volatile_read((a), (sz), (v))
#else
#  define VOL(a, sz, v) (v)
#endif
static inline uint32_t Rd8 (uint32_t a){ return VOL(a, 1, a<MEMSZ?MEM[a]:0); }
static inline uint32_t Rd16(uint32_t a){ return VOL(a, 2, a+1<MEMSZ?(uint32_t)(MEM[a]|(MEM[a+1]<<8)):0); }
static inline uint32_t Rd32(uint32_t a){ return VOL(a, 4, a+3<MEMSZ?((uint32_t)MEM[a]|((uint32_t)MEM[a+1]<<8)|((uint32_t)MEM[a+2]<<16)|((uint32_t)MEM[a+3]<<24)):0); }

/* ---- Drapeaux -------------------------------------------------------
   Modele repris tel quel du coeur CPU :
     #define NORMALIZEFLAGS() { _S=_S?1:0; _OV=_OV?1:0; _Z=_Z?1:0; _CY=_CY?1:0; }
     SUBx(dst,src,c) { res = dst-src-c; SetCFx(res); SetOFx_Sub(res,src,dst);
                       SetSZPF_x(res); dst = res; }
     ANDx            { dst &= src; _OV = 0; SetSZPF_x(dst); }
   SetOFB_Sub(x,y,z) vaut ((z^y) & (z^x) & 0x80), appele avec (res, src, dst).  */
extern VR_IMPORT uint8_t FCY, FOV, FS, FZ;
#define SPREG R[31]
#define APREG R[29]   /* pointeur d arguments, pose par call */
#define FPREG R[30]

static inline void NORMFLAGS(void){ FS=!!FS; FOV=!!FOV; FZ=!!FZ; FCY=!!FCY; }

static inline uint32_t sub_b(uint32_t dst, uint32_t src){
    unsigned res = (unsigned)(uint8_t)dst - (unsigned)(uint8_t)src;
    FCY = (res & 0x100) ? 1 : 0;
    FOV = ((((uint32_t)dst ^ (uint32_t)src) & ((uint32_t)dst ^ res)) & 0x80) ? 1 : 0;
    FZ  = ((uint8_t)res == 0); FS = (res & 0x80) ? 1 : 0;
    return (uint8_t)res;
}
static inline uint32_t sub_h(uint32_t dst, uint32_t src){
    unsigned res = (unsigned)(uint16_t)dst - (unsigned)(uint16_t)src;
    FCY = (res & 0x10000) ? 1 : 0;
    FOV = ((((uint32_t)dst ^ (uint32_t)src) & ((uint32_t)dst ^ res)) & 0x8000) ? 1 : 0;
    FZ  = ((uint16_t)res == 0); FS = (res & 0x8000) ? 1 : 0;
    return (uint16_t)res;
}
static inline uint32_t sub_w(uint32_t dst, uint32_t src){
    uint64_t res = (uint64_t)dst - (uint64_t)src;
    FCY = (res & (((uint64_t)1)<<32)) ? 1 : 0;
    FOV = (((dst ^ src) & (dst ^ (uint32_t)res)) & 0x80000000u) ? 1 : 0;
    FZ  = ((uint32_t)res == 0); FS = (res & 0x80000000u) ? 1 : 0;
    return (uint32_t)res;
}
static inline uint32_t add_b(uint32_t dst, uint32_t src){
    unsigned res = (unsigned)(uint8_t)dst + (unsigned)(uint8_t)src;
    FCY = (res & 0x100) ? 1 : 0;
    FOV = (((res ^ src) & (res ^ dst)) & 0x80) ? 1 : 0;
    FZ  = ((uint8_t)res == 0); FS = (res & 0x80) ? 1 : 0;
    return (uint8_t)res;
}
static inline uint32_t add_h(uint32_t dst, uint32_t src){
    unsigned res = (unsigned)(uint16_t)dst + (unsigned)(uint16_t)src;
    FCY = (res & 0x10000) ? 1 : 0;
    FOV = (((res ^ src) & (res ^ dst)) & 0x8000) ? 1 : 0;
    FZ  = ((uint16_t)res == 0); FS = (res & 0x8000) ? 1 : 0;
    return (uint16_t)res;
}
static inline uint32_t add_w(uint32_t dst, uint32_t src){
    uint64_t res = (uint64_t)dst + (uint64_t)src;
    FCY = (res & (((uint64_t)1)<<32)) ? 1 : 0;
    FOV = ((((uint32_t)res ^ src) & ((uint32_t)res ^ dst)) & 0x80000000u) ? 1 : 0;
    FZ  = ((uint32_t)res == 0); FS = (res & 0x80000000u) ? 1 : 0;
    return (uint32_t)res;
}
static inline uint32_t and_b(uint32_t d,uint32_t s){ uint32_t r=(uint8_t)(d&s);  FOV=0; FZ=(r==0); FS=(r&0x80)?1:0;        return r; }
static inline uint32_t and_h(uint32_t d,uint32_t s){ uint32_t r=(uint16_t)(d&s); FOV=0; FZ=(r==0); FS=(r&0x8000)?1:0;      return r; }
static inline uint32_t and_w(uint32_t d,uint32_t s){ uint32_t r=d&s;             FOV=0; FZ=(r==0); FS=(r&0x80000000u)?1:0; return r; }


/* ---- instructions caracterisees a l oracle -------------------------- */
static inline void test_b(uint32_t v){ FOV=0; FCY=0; FZ=((uint8_t)v==0);  FS=(v&0x80)?1:0; }
static inline void test_h(uint32_t v){ FOV=0; FCY=0; FZ=((uint16_t)v==0); FS=(v&0x8000)?1:0; }
static inline void test_w(uint32_t v){ FOV=0; FCY=0; FZ=(v==0);           FS=(v&0x80000000u)?1:0; }
/* test1 bit, val : CY = bit teste, Z = son complement.
   S et OV sont PRESERVES -- mesure faite en prepositionnant les drapeaux a 1 :
   ils restent a 1. Un oracle lance avec les drapeaux a zero ne pouvait pas
   distinguer "efface" de "laisse tel quel". */
static inline void test1(uint32_t bit, uint32_t val){
    FCY = (val >> (bit & 31)) & 1; FZ = !FCY;
}
static inline uint32_t set1(uint32_t bit, uint32_t val){
    test1(bit, val); return val | (1u << (bit & 31));
}
static inline uint32_t clr1(uint32_t bit, uint32_t val){
    test1(bit, val); return val & ~(1u << (bit & 31));
}
/* dec = soustraction de 1, drapeaux compris (verifie a l oracle) */
static inline uint32_t dec_b(uint32_t v){ return sub_b(v,1); }
static inline uint32_t dec_h(uint32_t v){ return sub_h(v,1); }
static inline uint32_t dec_w(uint32_t v){ return sub_w(v,1); }
/* xor et or : OV efface, CY PRESERVE (mesure a l oracle avec drapeaux
   prepositionnes a 1 ; conforme aux macros XORx et ORx du coeur CPU). */
static inline uint32_t xor_b(uint32_t d,uint32_t s){ uint32_t r=(uint8_t)(d^s);  FOV=0; FZ=(r==0); FS=(r&0x80)?1:0;        return r; }
static inline uint32_t xor_h(uint32_t d,uint32_t s){ uint32_t r=(uint16_t)(d^s); FOV=0; FZ=(r==0); FS=(r&0x8000)?1:0;      return r; }
static inline uint32_t xor_w(uint32_t d,uint32_t s){ uint32_t r=d^s;             FOV=0; FZ=(r==0); FS=(r&0x80000000u)?1:0; return r; }
static inline uint32_t or_b(uint32_t d,uint32_t s){ uint32_t r=(uint8_t)(d|s);  FOV=0; FZ=(r==0); FS=(r&0x80)?1:0;        return r; }
static inline uint32_t or_h(uint32_t d,uint32_t s){ uint32_t r=(uint16_t)(d|s); FOV=0; FZ=(r==0); FS=(r&0x8000)?1:0;      return r; }
static inline uint32_t or_w(uint32_t d,uint32_t s){ uint32_t r=d|s;             FOV=0; FZ=(r==0); FS=(r&0x80000000u)?1:0; return r; }
/* inc : addition de 1, drapeaux complets (mesure : 0x7FFFFFFF+1 leve OV) */
static inline uint32_t inc_b(uint32_t v){ return add_b(v,1); }
static inline uint32_t inc_h(uint32_t v){ return add_h(v,1); }
static inline uint32_t inc_w(uint32_t v){ return add_w(v,1); }
/* mul / mulu : produit tronque ; OV leve quand les 32 bits hauts ne sont pas nuls */
static inline uint32_t mul_w(uint32_t d,uint32_t s){
    int64_t p=(int64_t)(int32_t)d*(int64_t)(int32_t)s;
    uint32_t r=(uint32_t)p; FOV=(((uint64_t)p>>32)!=0); FZ=(r==0); FS=(r&0x80000000u)?1:0; return r; }
static inline uint32_t mulu_w(uint32_t d,uint32_t s){
    uint64_t p=(uint64_t)d*(uint64_t)s;
    uint32_t r=(uint32_t)p; FOV=((p>>32)!=0); FZ=(r==0); FS=(r&0x80000000u)?1:0; return r; }
static inline uint32_t mulu_h(uint32_t d,uint32_t s){
    uint32_t p=(uint32_t)(uint16_t)d*(uint32_t)(uint16_t)s;
    uint32_t r=(uint16_t)p; FOV=((p>>16)!=0); FZ=(r==0); FS=(r&0x8000)?1:0; return r; }
static inline uint32_t mulu_b(uint32_t d,uint32_t s){
    uint32_t p=(uint32_t)(uint8_t)d*(uint32_t)(uint8_t)s;
    uint32_t r=(uint8_t)p; FOV=((p>>8)!=0); FZ=(r==0); FS=(r&0x80)?1:0; return r; }
static inline uint32_t mul_h(uint32_t d,uint32_t s){
    int32_t p=(int32_t)(int16_t)d*(int32_t)(int16_t)s;
    uint32_t r=(uint16_t)p; FOV=((((uint32_t)p)>>16)!=0); FZ=(r==0); FS=(r&0x8000)?1:0; return r; }
static inline uint32_t mul_b(uint32_t d,uint32_t s){
    int32_t p=(int32_t)(int8_t)d*(int32_t)(int8_t)s;
    uint32_t r=(uint8_t)p; FOV=((((uint32_t)p)>>8)!=0); FZ=(r==0); FS=(r&0x80)?1:0; return r; }
/* not src, dst : dst = ~src (c est la SOURCE qui est niee).
   CY est PRESERVE -- mesure avec les drapeaux prepositionnes a 1 : il ressort
   a 1 sur les trois vecteurs valides. Une premiere version l effacait.
   Les variantes .b et .h suivent le meme schema que and/or/xor (Z et S sur le
   resultat etroit, OV efface, CY preserve) : extrapolation d un motif confirme
   sur quatre familles d instructions, pas une mesure directe. */
static inline uint32_t not_w(uint32_t s){ uint32_t r=~s;             FOV=0; FZ=(r==0); FS=(r&0x80000000u)?1:0; return r; }
static inline uint32_t not_h(uint32_t s){ uint32_t r=(uint16_t)~s;   FOV=0; FZ=(r==0); FS=(r&0x8000)?1:0;      return r; }
static inline uint32_t not_b(uint32_t s){ uint32_t r=(uint8_t)~s;    FOV=0; FZ=(r==0); FS=(r&0x80)?1:0;        return r; }

/* cmpf.s src, dst : comparaison flottante simple precision.
   Mesure : Z=1 si egaux, S=1 si dst < src, OV et CY effaces. */
static inline void cmpf_s(uint32_t dstbits, uint32_t srcbits){
    float a, b; memcpy(&a,&dstbits,4); memcpy(&b,&srcbits,4);
    FOV=0; FCY=0; FZ=(a==b); FS=(a<b); }
/* movs.hw : extension de signe 16 -> 32, sans drapeaux */
static inline uint32_t movs_hw(uint32_t s){ return (uint32_t)(int32_t)(int16_t)s; }
static inline uint32_t movs_bw(uint32_t s){ return (uint32_t)(int32_t)(int8_t)s; }
static inline uint32_t movs_bh(uint32_t s){ return (uint32_t)(uint16_t)(int16_t)(int8_t)s; }

/* shl : le compte est un entier signe sur 8 bits. Positif -> decalage a gauche,
   negatif -> decalage a droite logique (mesure a l oracle : 0x7FFFFFFF avec un
   compte de -1 donne 0x3FFFFFFF, et 0x80000000 donne 0x40000000). CY recoit le
   dernier bit sorti. */
static inline uint32_t shl_w(uint32_t v, uint32_t cnt){
    /* Mesure : le compte est l octet bas lu en signe ; le SENS vient du signe et
       l AMPLITUDE est la valeur absolue prise modulo 32.
         cnt=0x20 (+32)  -> amplitude 0  -> valeur inchangee
         cnt=0x55 (+85)  -> amplitude 21 -> 0xAAAAAAAA devient 0x55400000
         cnt=0xFF (-1)   -> decalage a droite de 1                          */
    int n = (int8_t)(cnt & 0xFF);
    int m = (n < 0 ? -n : n) & 31;
    if (m == 0) { FCY = 0; }
    else if (n > 0) { FCY = (v >> (32 - m)) & 1; v <<= m; }
    else            { FCY = (v >> (m - 1)) & 1;  v >>= m; }
    FOV = 0; FZ = (v == 0); FS = (v & 0x80000000u) ? 1 : 0;
    return v;
}

/* neg src, dst : dst = 0 - src, drapeaux de soustraction (mesure a l oracle) */
static inline uint32_t neg_b(uint32_t s){ return sub_b(0,s); }
static inline uint32_t neg_h(uint32_t s){ return sub_h(0,s); }
static inline uint32_t neg_w(uint32_t s){ return sub_w(0,s); }
/* div / divu : quotient ; Z et S depuis le resultat */
static inline uint32_t divu_w(uint32_t d,uint32_t s){
    uint32_t r = s ? d/s : d; FOV=0; FZ=(r==0); FS=(r&0x80000000u)?1:0; return r; }
/* Division par zero : le materiel NE MODIFIE PAS la destination (mesure :
   div.h 1 / 0 laisse 1 et Z=0). L exception materielle, elle, n est pas
   reproduite -- limitation assumee du code recompile. */
static inline uint32_t div_h(uint32_t d,uint32_t s){
    uint32_t r = (uint16_t)s ? (uint32_t)(uint16_t)((int16_t)d/(int16_t)s) : (uint16_t)d;
    FOV=0; FZ=(r==0); FS=(r&0x8000)?1:0; return r; }
static inline uint32_t divu_h(uint32_t d,uint32_t s){
    uint32_t r = (uint16_t)s ? (uint32_t)(uint16_t)((uint16_t)d/(uint16_t)s) : (uint16_t)d;
    FOV=0; FZ=(r==0); FS=(r&0x8000)?1:0; return r; }
/* rem / remu : reste signe / non signe ; OV efface, CY preserve (mesure) */
static inline uint32_t rem_w(uint32_t d,uint32_t s){
    uint32_t r = s ? (uint32_t)((int32_t)d%(int32_t)s) : d;
    FOV=0; FZ=(r==0); FS=(r&0x80000000u)?1:0; return r; }
static inline uint32_t remu_w(uint32_t d,uint32_t s){
    uint32_t r = s ? d%s : d; FOV=0; FZ=(r==0); FS=(r&0x80000000u)?1:0; return r; }
static inline uint32_t div_w(uint32_t d,uint32_t s){
    uint32_t r = s ? (uint32_t)((int32_t)d/(int32_t)s) : d;
    FOV=0; FZ=(r==0); FS=(r&0x80000000u)?1:0; return r; }

/* shl en 8 et 16 bits : meme regle de compte que shl_w (mesure : shl.h #3 sur
   0xFFFF donne 0xFFF8 avec CY=1, bits hauts du registre preserves). */
static inline uint32_t shl_h(uint32_t v, uint32_t cnt){
    int n=(int8_t)(cnt&0xFF); int m=(n<0?-n:n)&31; uint32_t x=(uint16_t)v;
    if(m==0) FCY=0; else if(n>0){ FCY=(m<=16)?((x>>(16-m))&1):0; x=(uint16_t)(x<<m); }
    else { FCY=(m<=16)?((x>>(m-1))&1):0; x=(m<16)?(x>>m):0; }
    FOV=0; FZ=(x==0); FS=(x&0x8000)?1:0; return x; }
static inline uint32_t shl_b(uint32_t v, uint32_t cnt){
    int n=(int8_t)(cnt&0xFF); int m=(n<0?-n:n)&31; uint32_t x=(uint8_t)v;
    if(m==0) FCY=0; else if(n>0){ FCY=(m<=8)?((x>>(8-m))&1):0; x=(uint8_t)(x<<m); }
    else { FCY=(m<=8)?((x>>(m-1))&1):0; x=(m<8)?(x>>m):0; }
    FOV=0; FZ=(x==0); FS=(x&0x80)?1:0; return x; }
/* sha : decalage ARITHMETIQUE. Mesure sur sha.b #f9 (compte -7) : 0xFF reste
   0xFF -- le signe est propage, contrairement a shl. */
static inline uint32_t sha_w(uint32_t v, uint32_t cnt){
    int n=(int8_t)(cnt&0xFF); int m=(n<0?-n:n)&31; int32_t x=(int32_t)v;
    if(m==0) FCY=0; else if(n>0){ FCY=((uint32_t)x>>(32-m))&1; x=(int32_t)((uint32_t)x<<m); }
    else { FCY=((uint32_t)x>>(m-1))&1; x=x>>m; }
    FOV=0; FZ=(x==0); FS=(x<0); return (uint32_t)x; }
static inline uint32_t sha_h(uint32_t v, uint32_t cnt){
    int n=(int8_t)(cnt&0xFF); int m=(n<0?-n:n)&31; int32_t x=(int16_t)v;
    if(m==0) FCY=0; else if(n>0){ FCY=(m<=16)?(((uint32_t)x>>(16-m))&1):0; x=(int16_t)(x<<m); }
    else { FCY=((uint32_t)x>>(m-1))&1; x=(m<16)?(x>>m):(x<0?-1:0); }
    uint32_t r=(uint16_t)x; FOV=0; FZ=(r==0); FS=(r&0x8000)?1:0; return r; }
static inline uint32_t sha_b(uint32_t v, uint32_t cnt){
    int n=(int8_t)(cnt&0xFF); int m=(n<0?-n:n)&31; int32_t x=(int8_t)v;
    if(m==0) FCY=0; else if(n>0){ FCY=(m<=8)?(((uint32_t)x>>(8-m))&1):0; x=(int8_t)(x<<m); }
    else { FCY=((uint32_t)x>>(m-1))&1; x=(m<8)?(x>>m):(x<0?-1:0); }
    uint32_t r=(uint8_t)x; FOV=0; FZ=(r==0); FS=(r&0x80)?1:0; return r; }

/* pushm / popm : masque de registres. Mesure sur pushm #7fffffff -- SP recule
   de 124 octets (31 registres) et R0 se retrouve a l adresse la plus basse. */
static inline void pushm(uint32_t mask){
    int nb=0; for(int i=0;i<31;i++) if(mask>>i & 1) nb++;
    SPREG -= 4u*nb;
    uint32_t a=SPREG;
    for(int i=0;i<31;i++) if(mask>>i & 1){ W32(a, R[i]); a+=4; }
}
static inline void popm(uint32_t mask){
    uint32_t a=SPREG; int nb=0;
    for(int i=0;i<31;i++) if(mask>>i & 1){ R[i]=Rd32(a); a+=4; nb++; }
    SPREG += 4u*nb;
}

/* Conversions flottantes (mesure a l oracle).
   cvt.sw : flottant simple -> entier 32 bits, troncature vers zero
            (3.14159 -> 3, -2.0 -> -2, 65535.0 -> 0xFFFF)
   cvt.ws : entier 32 bits signe -> flottant simple
            (-1 -> 0xBF800000, 0x7FFFFFFF -> 0x4F000000)
   Dans les deux cas Z et S sont pris sur le resultat 32 bits, OV est efface,
   CY est preserve. Cas non couvert : arrondi d un negatif fractionnaire. */
/* cvt.sw : le MODE D ARRONDI vient du mot de controle de tache TKCW, il n est
   pas fixe. Transcrit de opCVTSW ; TKCW vaut 0 au demarrage, soit l arrondi au
   plus proche -- c est ce que fait le jeu (constate sur FEC7E9 : 37 en
   troncature, 38 sur le materiel). CY n est PAS ecrit. */
extern VR_IMPORT uint32_t TKCW;
static inline uint32_t cvt_sw(uint32_t bits){
    float val; memcpy(&val, &bits, 4);
    switch (TKCW & 7) {
    case 0: val = roundf(val); break;
    case 1: val = floorf(val); break;
    case 2: val = ceilf(val); break;
    default: val = truncf(val); break;
    }
    uint32_t u = (uint32_t)(int64_t)val;
    FS = ((u & 0x80000000u) != 0);
    FOV = (FS && val >= 0.0f) || (!FS && val <= -1.0f);
    FZ = (u == 0);
    return u; }
static inline uint32_t cvt_ws(uint32_t v){
    float f = (float)(int32_t)v; uint32_t u; memcpy(&u, &f, 4);
    FOV=0; FZ=(u==0); FS=(u&0x80000000u)?1:0;
    /* Mesure : contrairement a cvt.sw qui preserve CY, cvt.ws l ECRIT, et il
       vaut le signe du resultat sur les 8 vecteurs testes. */
    FCY=FS; return u; }

/* divx diviseur, rN : le dividende est la paire (R[N+1]:R[N]) ; le quotient va
   dans R[N] et le reste dans R[N+1]. Mesure : 4096 / 1152 -> q=3 r=640 ;
   1048575 / 1152 -> q=910 r=255. Z et S sur le quotient, OV et CY preserves. */
static inline void divx(uint32_t n, uint32_t divisor){
    /* SIGNEE (op12.hxx, opDIVX : dividende int64, diviseur int32,
       div_64x32_rem = division tronquee vers zero, reste du signe du
       dividende). La version non signee faussait tout dividende negatif :
       braquer a gauche faisait partir la voiture en toupie. */
    int64_t num = (int64_t)(((uint64_t)R[n+1] << 32) | R[n]);
    int32_t d = (int32_t)divisor;
    if (!d) { FZ = (R[n]==0); FS = (R[n]&0x80000000u)?1:0; return; }
    int64_t q = num / d, r = num % d;
    R[n] = (uint32_t)q; R[n+1] = (uint32_t)r;
    FZ = (R[n]==0); FS = (R[n]&0x80000000u)?1:0; }

/* divux : meme chose NON signee (op12.hxx, opDIVUX : divu_64x32_rem),
   S et Z sur le quotient. */
static inline void divux(uint32_t n, uint32_t divisor){
    uint64_t num = ((uint64_t)R[n+1] << 32) | R[n];
    if (!divisor) { FZ = (R[n]==0); FS = (R[n]&0x80000000u)?1:0; return; }
    uint64_t q = num / divisor, r = num % divisor;
    R[n] = (uint32_t)q; R[n+1] = (uint32_t)r;
    FZ = (R[n]==0); FS = (R[n]&0x80000000u)?1:0; }

/* Transferts de blocs : transcription de opMOVSTRUB / opMOVSTRUH (op7a.hxx).
   movcu  src, lsrc, dst, ldst : copie min(lsrc,ldst) elements ;
   movcfu src, lsrc, dst, ldst : copie, puis COMPLETE la destination avec le
     caractere contenu dans R26 (et non une constante).
   Ensuite R28 = adresse source atteinte, R27 = adresse destination atteinte.
   Aucun drapeau touche.

   HISTORIQUE -- une ancienne version remplissait avec la constante 0x20 et ne
   posait ni R27 ni R28. C etait une mesure juste mais incomplete : dans la
   fenetre de course R26 valait justement 0x20, et aucun site n y relisait R28.
   L amorcage, lui, efface la RAM par movcfu avec R26 = 0, et enchaine les
   copies de tables en repartant de R28 : c est la trace differentielle depuis
   la mise sous tension qui l a revele (divergence a l instruction 201 337,
   FFE5C8 : movea.h [R28], R21). */
static inline void movblk(uint32_t src, uint32_t lsrc, uint32_t dst,
                          uint32_t ldst, int esz, int fill){
    uint32_t n = lsrc < ldst ? lsrc : ldst, i;
    for (i = 0; i < n; i++){
        uint32_t v = (esz==1) ? Rd8(src+i) : (esz==2) ? Rd16(src+2*i) : Rd32(src+4*i);
        if (esz==1) W8(dst+i, v); else if (esz==2) W16(dst+2*i, v); else W32(dst+4*i, v);
    }
    R[28] = src + i * (uint32_t)esz;
    R[27] = dst + i * (uint32_t)esz;
    if (fill && lsrc < ldst){
        uint32_t c = R[26];
        for (; i < ldst; i++){
            if (esz==1) W8(dst+i, c & 0xFF); else if (esz==2) W16(dst+2*i, c & 0xFFFF); else W32(dst+4*i, c);
        }
        R[27] = dst + i * (uint32_t)esz;
    }
}

/* --- Trame d appel -------------------------------------------------------
   Mesure a l oracle sur `call fe0e62[pc], [sp]`, avec deux valeurs de SP :

     SP -= 8
     [SP+0] = adresse de retour   (l instruction suivant le call)
     [SP+4] = ancien AP
     AP     = adresse effective du deuxieme operande
     PC     = cible

   Et `ret #0` remonte SP de 8 en restaurant PC et AP -- les deux mesures se
   recoupent exactement.

   CHOIX D ARCHITECTURE : on reproduit la trame. Le code du jeu lit ses
   arguments via AP (`[ap]`, `8[ap]`, `3[ap]`... : 30 operandes sur du code
   reellement execute touchent sp/ap/fp), et AP n est pose que par `call`.
   S appuyer sur la seule pile C laisserait AP faux. Le flot de controle, lui,
   reste celui du C : chaque fonction V60 est une fonction C. L adresse de
   retour empilee est la vraie valeur, meme si le C ne s en sert pas -- si un
   jour du code l inspecte, il y trouvera ce que le materiel y aurait mis. */
static inline void v60_call_frame(uint32_t retaddr, uint32_t argptr){
    SPREG -= 8;
    W32(SPREG + 0, retaddr);
    W32(SPREG + 4, APREG);
    APREG = argptr;
}
static inline void v60_ret_frame(uint32_t pop){
    APREG = Rd32(SPREG + 4);
    SPREG += 8 + pop;
}

/* conditions, transcrites depuis opDBcc du coeur CPU */
static inline int C_E (void){ return  FZ; }
static inline int C_NE(void){ return !FZ; }
static inline int C_GE(void){ NORMFLAGS(); return !(FS ^ FOV); }
static inline int C_GT(void){ NORMFLAGS(); return !((FS ^ FOV) | FZ); }
static inline int C_LT(void){ NORMFLAGS(); return  (FS ^ FOV); }
static inline int C_LE(void){ NORMFLAGS(); return  ((FS ^ FOV) | FZ); }
static inline int C_H (void){ return !(FCY | FZ); }
static inline int C_NH(void){ return  (FCY | FZ); }
static inline int C_L (void){ return  FCY; }
static inline int C_NL(void){ return !FCY; }
static inline int C_V (void){ return  FOV; }
static inline int C_NV(void){ return !FOV; }
static inline int C_N (void){ return  FS; }
static inline int C_P (void){ return !FS; }
#endif

/* ---- instructions transcrites verbatim du coeur MAME (op12.hxx, op7a.hxx)
   ---------------------------------------------------------------------
   Chaque bloc ci-dessous reproduit la semantique du coeur, y compris les
   drapeaux qu il NE touche pas. */

/* movt : troncature avec detection de debordement. SEUL OV est ecrit. */
static inline uint32_t movt_wh(uint32_t src){
    uint16_t r = (uint16_t)(src & 0xFFFF);
    FOV = (((r & 0x8000) == 0x8000 && ((src & 0xFFFF0000u) == 0xFFFF0000u)) ||
           ((r & 0x8000) == 0      && ((src & 0xFFFF0000u) == 0))) ? 0 : 1;
    return r;
}
static inline uint32_t movt_wb(uint32_t src){
    uint8_t r = (uint8_t)(src & 0xFF);
    FOV = (((r & 0x80) == 0x80 && ((src & 0xFFFFFF00u) == 0xFFFFFF00u)) ||
           ((r & 0x80) == 0    && ((src & 0xFFFFFF00u) == 0))) ? 0 : 1;
    return r;
}
static inline uint32_t movt_hb(uint32_t src){
    uint8_t r = (uint8_t)(src & 0xFF);
    FOV = (((r & 0x80) == 0x80 && ((src & 0xFF00u) == 0xFF00u)) ||
           ((r & 0x80) == 0    && ((src & 0xFF00u) == 0))) ? 0 : 1;
    return r;
}

/* addc : addition avec retenue entrante (le CY courant). */
static inline uint32_t addc_b(uint32_t dst, uint32_t src){
    unsigned c = FCY ? 1u : 0u;
    unsigned res = (unsigned)(uint8_t)dst + (unsigned)(uint8_t)src + c;
    FCY = (res & 0x100) ? 1 : 0;
    FOV = (((res ^ src) & (res ^ dst)) & 0x80) ? 1 : 0;
    FZ = ((uint8_t)res == 0); FS = (res & 0x80) ? 1 : 0;
    return (uint8_t)res;
}
static inline uint32_t addc_h(uint32_t dst, uint32_t src){
    unsigned c = FCY ? 1u : 0u;
    unsigned res = (unsigned)(uint16_t)dst + (unsigned)(uint16_t)src + c;
    FCY = (res & 0x10000) ? 1 : 0;
    FOV = (((res ^ src) & (res ^ dst)) & 0x8000) ? 1 : 0;
    FZ = ((uint16_t)res == 0); FS = (res & 0x8000) ? 1 : 0;
    return (uint16_t)res;
}
static inline uint32_t addc_w(uint32_t dst, uint32_t src){
    uint64_t c = FCY ? 1u : 0u;
    uint64_t res = (uint64_t)dst + (uint64_t)src + c;
    FCY = (res & (((uint64_t)1) << 32)) ? 1 : 0;
    FOV = ((((uint32_t)res ^ src) & ((uint32_t)res ^ dst)) & 0x80000000u) ? 1 : 0;
    FZ = ((uint32_t)res == 0); FS = (res & 0x80000000u) ? 1 : 0;
    return (uint32_t)res;
}

/* divu.b et rem.h : OV force a zero, CY INCHANGE, division par zero sans effet */
static inline uint32_t divu_b(uint32_t dst, uint32_t src){
    uint8_t d = (uint8_t)dst;
    FOV = 0;
    if ((uint8_t)src) d = (uint8_t)(d / (uint8_t)src);
    FZ = (d == 0); FS = (d & 0x80) ? 1 : 0;
    return d;
}
static inline uint32_t rem_h(uint32_t dst, uint32_t src){
    uint16_t d = (uint16_t)dst;
    FOV = 0;
    if ((uint16_t)src) d = (uint16_t)((int16_t)d % (int16_t)(uint16_t)src);
    FZ = (d == 0); FS = (d & 0x8000) ? 1 : 0;
    return d;
}

static inline uint32_t rem_b(uint32_t dst, uint32_t src){
    uint8_t d = (uint8_t)dst; FOV = 0;
    if ((uint8_t)src) d = (uint8_t)((int8_t)d % (int8_t)(uint8_t)src);
    FZ = (d == 0); FS = (d & 0x80) ? 1 : 0; return d; }
static inline uint32_t remu_h(uint32_t dst, uint32_t src){
    uint16_t d = (uint16_t)dst; FOV = 0;
    if ((uint16_t)src) d = (uint16_t)(d % (uint16_t)src);
    FZ = (d == 0); FS = (d & 0x8000) ? 1 : 0; return d; }

/* not1 : bascule le bit, CY = ancienne valeur du bit, Z = !CY. S et OV intacts. */
static inline uint32_t not1(uint32_t bit, uint32_t val){
    FCY = ((val & (1u << (bit & 31))) != 0);
    FZ  = !FCY;
    if (FCY) val &= ~(1u << (bit & 31));
    else     val |=  (1u << (bit & 31));
    return val;
}

/* setf : ecrit 0 ou 1 selon la condition ; les drapeaux ne sont pas modifies. */
static inline uint32_t setf(uint32_t cond){
    NORMFLAGS();
    switch (cond & 0xF) {
    case 0:  return FOV;
    case 1:  return !FOV;
    case 2:  return FCY;
    case 3:  return !FCY;
    case 4:  return FZ;
    case 5:  return !FZ;
    case 6:  return (FCY | FZ);
    case 7:  return !(FCY | FZ);
    case 8:  return FS;
    case 9:  return !FS;
    case 10: return 1;
    case 11: return 0;
    case 12: return (FS ^ FOV);
    case 13: return !(FS ^ FOV);
    case 14: return ((FS ^ FOV) | FZ);
    default: return !((FS ^ FOV) | FZ);
    }
}

/* mulx : produit signe 64 bits ; le resultat occupe la paire de registres
   (R[n] bas, R[n+1] haut). Seuls S et Z sont ecrits. */
static inline void mulx_reg(uint32_t n, uint32_t src){
    int64_t res = (int64_t)(int32_t)R[n] * (int64_t)(int32_t)src;
    uint32_t lo = (uint32_t)(res & 0xFFFFFFFFu);
    uint32_t hi = (uint32_t)((uint64_t)res >> 32);
    FS = ((hi & 0x80000000u) != 0);
    FZ = (lo == 0 && hi == 0);
    R[n] = lo; R[n+1] = hi;
}

/* schcu.h : recherche d un demi-mot dans une chaine.
   R28 recoit l adresse atteinte, R27 le nombre d elements parcourus,
   Z vaut 1 quand la valeur n a PAS ete trouvee. */
static inline void schcu_h(uint32_t addr, uint32_t len, uint32_t val){
    uint32_t i;
    for (i = 0; i < len; i++)
        if (Rd16(addr + i * 2) == (uint16_t)val) break;
    R[28] = addr + i * 2;
    R[27] = i;
    FZ = (i == len);
}

/* subf.s / sclf.s : transcrits verbatim de op2.hxx (opSUBFS / opSCLFS).
   OV et CY sont forces a zero ; S et Z sont pris sur les BITS du resultat. */
static inline uint32_t subf_s(uint32_t dstbits, uint32_t srcbits){
    float a, b; memcpy(&a,&dstbits,4); memcpy(&b,&srcbits,4);
    a -= b;
    uint32_t r; memcpy(&r,&a,4);
    FOV = 0; FCY = 0;
    FS = ((r & 0x80000000u) != 0);
    FZ = (r == 0);
    return r;
}
/* le facteur d echelle est lu en DEMI-MOT signe : negatif => division. */
static inline uint32_t sclf_s(uint32_t dstbits, uint32_t srcbits){
    float a; memcpy(&a,&dstbits,4);
    int16_t n = (int16_t)(uint16_t)srcbits;
    if (n < 0) a /= (float)(1 << -n);
    else       a *= (float)(1 << n);
    uint32_t r; memcpy(&r,&a,4);
    FOV = 0; FCY = 0;
    FS = ((r & 0x80000000u) != 0);
    FZ = (r == 0);
    return r;
}

/* famille flottante restante (op2.hxx). movf.s ne touche AUCUN drapeau ;
   negf.s ecrit CY par une COMPARAISON flottante, pas par le bit de signe. */
static inline uint32_t addf_s(uint32_t d, uint32_t s){
    float a,b; memcpy(&a,&d,4); memcpy(&b,&s,4); a += b;
    uint32_t r; memcpy(&r,&a,4);
    FOV=0; FCY=0; FS=((r & 0x80000000u)!=0); FZ=(r==0); return r; }
static inline uint32_t mulf_s(uint32_t d, uint32_t s){
    float a,b; memcpy(&a,&d,4); memcpy(&b,&s,4); a *= b;
    uint32_t r; memcpy(&r,&a,4);
    FOV=0; FCY=0; FS=((r & 0x80000000u)!=0); FZ=(r==0); return r; }
static inline uint32_t divf_s(uint32_t d, uint32_t s){
    float a,b; memcpy(&a,&d,4); memcpy(&b,&s,4); a /= b;
    uint32_t r; memcpy(&r,&a,4);
    FOV=0; FCY=0; FS=((r & 0x80000000u)!=0); FZ=(r==0); return r; }
static inline uint32_t negf_s(uint32_t s){
    float a; memcpy(&a,&s,4); a = -a;
    uint32_t r; memcpy(&r,&a,4);
    FOV=0; FCY=(a < 0.0f); FS=((r & 0x80000000u)!=0); FZ=(a == 0.0f); return r; }
static inline uint32_t absf_s(uint32_t s){
    float a; memcpy(&a,&s,4); if (a < 0) a = -a;
    uint32_t r; memcpy(&r,&a,4);
    FOV=0; FCY=0; FS=((r & 0x80000000u)!=0); FZ=(a == 0.0f); return r; }

/* rot : rotation ; le compte est l octet bas lu en signe, negatif = a droite.
   CY recoit le dernier bit sorti, et vaut 0 quand le compte est nul. */
static inline uint32_t rot_b(uint32_t v, uint32_t cnt){
    uint8_t x = (uint8_t)v; int c = (int8_t)(cnt & 0xFF), i;
    if (c > 0){ for(i=0;i<c;i++) x = (uint8_t)((x << 1) | ((x & 0x80) >> 7));
                FCY = (x & 1) != 0; }
    else if (c < 0){ c = -c; for(i=0;i<c;i++) x = (uint8_t)((x >> 1) | ((x & 1) << 7));
                FCY = (x & 0x80) != 0; }
    else FCY = 0;
    FOV = 0; FS = (x & 0x80) != 0; FZ = (x == 0); return x; }
static inline uint32_t rot_h(uint32_t v, uint32_t cnt){
    uint16_t x = (uint16_t)v; int c = (int8_t)(cnt & 0xFF), i;
    if (c > 0){ for(i=0;i<c;i++) x = (uint16_t)((x << 1) | ((x & 0x8000) >> 15));
                FCY = (x & 1) != 0; }
    else if (c < 0){ c = -c; for(i=0;i<c;i++) x = (uint16_t)((x >> 1) | ((x & 1) << 15));
                FCY = (x & 0x8000) != 0; }
    else FCY = 0;
    FOV = 0; FS = (x & 0x8000) != 0; FZ = (x == 0); return x; }
static inline uint32_t rot_w(uint32_t v, uint32_t cnt){
    uint32_t x = v; int c = (int8_t)(cnt & 0xFF), i;
    if (c > 0){ for(i=0;i<c;i++) x = (x << 1) | ((x & 0x80000000u) >> 31);
                FCY = (x & 1) != 0; }
    else if (c < 0){ c = -c; for(i=0;i<c;i++) x = (x >> 1) | ((x & 1) << 31);
                FCY = (x & 0x80000000u) != 0; }
    else FCY = 0;
    FOV = 0; FS = (x & 0x80000000u) != 0; FZ = (x == 0); return x; }

/* subc : soustraction avec emprunt entrant (le CY courant) */
static inline uint32_t subc_w(uint32_t dst, uint32_t src){
    uint64_t c = FCY ? 1u : 0u;
    uint64_t res = (uint64_t)dst - (uint64_t)src - c;
    FCY = (res & (((uint64_t)1)<<32)) ? 1 : 0;
    FOV = (((dst ^ src) & (dst ^ (uint32_t)res)) & 0x80000000u) ? 1 : 0;
    FZ  = ((uint32_t)res == 0); FS = (res & 0x80000000u) ? 1 : 0;
    return (uint32_t)res; }

/* remu.b : reste non signe, OV force a 0, CY intact, division par zero sans effet */
static inline uint32_t remu_b(uint32_t dst, uint32_t src){
    uint8_t d = (uint8_t)dst; FOV = 0;
    if ((uint8_t)src) d = (uint8_t)(d % (uint8_t)src);
    FZ = (d == 0); FS = (d & 0x80) ? 1 : 0; return d; }

/* rvbyt : inversion de l ordre des octets, AUCUN drapeau */
static inline uint32_t rvbyt(uint32_t v){
    return ((v & 0xFF) << 24) | ((v & 0xFF00) << 8) |
           ((v >> 8) & 0xFF00) | ((v >> 24) & 0xFF); }

/* extbfz / extbfl : extraction de champ de bits (op7a.hxx).
   Le mot source est lu sur 32 bits a l adresse de base decalee de
   offset/8 octets ; le decalage restant est offset&7. AUCUN drapeau. */
static inline uint32_t extbfz(uint32_t word, uint32_t off, uint32_t len){
    uint32_t mask = (uint32_t)((1u << len) - 1u);
    return (word >> off) & mask;
}
static inline uint32_t extbfl(uint32_t word, uint32_t off, uint32_t len){
    uint32_t mask = (uint32_t)((1u << len) - 1u);
    return ((word >> off) & mask) << (32 - len);
}

/* schcu.b : recherche d un octet (opSEARCHUB avec bSearch=1). */
static inline void schcu_b(uint32_t addr, uint32_t len, uint32_t val){
    uint32_t i;
    for (i = 0; i < len; i++)
        if ((uint8_t)Rd8(addr + i) == (uint8_t)val) break;
    R[28] = addr + i;
    R[27] = i;
    FZ = (i == len);
}

/* movcd.h : copie de bloc DESCENDANTE de demi-mots (opMOVSTRDH, bFill=0,
   bStop=0). Aucun drapeau. R28 et R27 sont laisses tels que le coeur les
   calcule, debordement non signe compris. */
static inline void movcd_h(uint32_t src, uint32_t lsrc, uint32_t dst, uint32_t ldst){
    uint32_t dest = (lsrc < ldst) ? lsrc : ldst;
    uint32_t i;
    for (i = 0; i < dest; i++)
        W16(dst + (dest - i - 1) * 2, Rd16(src + (dest - i - 1) * 2));
    R[28] = src + (lsrc - i - 1) * 2;
    R[27] = dst + (ldst - i - 1) * 2;
}

/* updpsw : seuls les champs de controle sont modeles ; le traducteur refuse
   les masques qui touchent les bits de condition, dont la position n a pas
   ete mesuree. */
extern VR_IMPORT uint32_t PSWCTL;
static inline void updpsw_w(uint32_t v, uint32_t mask){
    mask &= 0xFFFFFFu; v &= 0xFFFFFFu;
    PSWCTL = (PSWCTL & ~mask) | (v & mask);
}

/* Exceptions logicielles du V60. Le code recompile ne reproduit pas le
   mecanisme d exception ; ces points d ancrage doivent etre implementes par
   l integrateur. Par defaut ils s arretent bruyamment plutot que de continuer. */
void v60_brk(void);
void v60_brkv(void);
void v60_halt(void);
/* Cible d appel ou de saut indirect inconnue du repartiteur : on s arrete
   bruyamment plutot que de poursuivre sur une adresse non traduite. */
void v60_unknown_target(uint32_t addr);
void v60_stub(uint32_t addr);   /* fonction non traduite atteinte (signalee une fois) */
/* Fonction non traduite atteinte par les DEUX conventions d appel : le bouchon
   ne peut pas savoir quel cadre defaire, on s arrete plutot que de deriver. */
void v60_mixed_convention(uint32_t addr);
void v60_call_indirect(uint32_t addr);
void v60_jump_indirect(uint32_t addr);
/* Registres privilegies : initialisation machine, a la charge de l integrateur. */
void v60_ldpr(uint32_t num, uint32_t val);
void v60_stpr(uint32_t num);

/* Port d'entree : lecture depuis la FIFO du coprocesseur TGP.
   Fourni par le harnais ; c'est la frontiere materielle du code recompile. */
uint32_t IOR8 (uint32_t addr);
uint32_t IOR16(uint32_t addr);
uint32_t IOR32(uint32_t addr);
void IOW8 (uint32_t addr, uint32_t val);
void IOW16(uint32_t addr, uint32_t val);
void IOW32(uint32_t addr, uint32_t val);
