/* Rasteriseur Model 1 en C -- transcription exacte de rast2.py.
 *
 * Un seul programme : display list -> image. Les regles sont celles mesurees
 * contre l oracle, documentees dans claude/phase1-pipeline-exact.md et
 * claude/etage-de-tuiles.md. Tout est en simple precision, comme le materiel.
 *
 *   rasterc <dl.bin> <tile_ram.bin> <palette.bin> <sortie.ppm> [echelle]
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdint.h>
#include <time.h>

/* ------------------------------------------------------------- donnees */
static uint32_t *ROM;   static size_t ROM_N;     /* rast_polygons.bin  */
static uint16_t *XLAT;                            /* rast_color_xlat.bin */
static uint16_t *TGP;   static size_t TGP_N;     /* tgpram16.bin        */
static uint16_t *PAL;                             /* palette de la trame */
static uint16_t *TILE;                            /* RAM de noms         */
static uint8_t  *CHAR;                            /* RAM de motifs       */

static void *lire(const char *nom, size_t *taille)
{
    FILE *f = fopen(nom, "rb");
    if (!f){ fprintf(stderr, "fichier absent : %s\n", nom); exit(1); }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    void *p = malloc(n);
    if (fread(p, 1, n, f) != (size_t)n){ fprintf(stderr, "lecture courte %s\n", nom); exit(1); }
    fclose(f);
    if (taille) *taille = n;
    return p;
}

static float f_de_u32(uint32_t u){ float x; memcpy(&x, &u, 4); return x; }

/* --------------------------------------------------------------- ecran */
static int LARG = 496, HAUT = 384, ECH = 1;
static uint8_t *IMG;                 /* LARG*HAUT*3 */

/* ----------------------------------------------------------------- vue */
typedef struct { float x, y, z; } vec3;
typedef struct { float x, y, z, l; } vec4;   /* position + luminance au sommet */
typedef struct { float x, y; } pt2;

typedef struct {
    float t[12];
    float vxx, vyy, vzz, ayyc, ayys;
    float xc, yc, x1, x2, y1, y2, zoomx, zoomy, viewx, viewy;
    float a_left, a_right, a_top, a_bottom;
    vec3  light;
    struct { float d, a, s; int p; } lp[32];
    int   spec;
} vue_t;
typedef struct { float d, a, s; int p; } lp_t;
static lp_t LP_PERSIST[32];

static void vue_identite(vue_t *v)
{
    memset(v->t, 0, sizeof v->t);
    v->t[0] = v->t[4] = v->t[8] = 1.0f;
}

static void frustum(vue_t *v)
{
    v->a_left   = (v->x1 - v->xc - v->viewx) / v->zoomx;
    v->a_right  = (v->x2 - v->xc - v->viewx) / v->zoomx;
    v->a_bottom = (-v->y1 + v->yc - v->viewy) / v->zoomy;
    v->a_top    = (-v->y2 + v->yc - v->viewy) / v->zoomy;
}

static vec3 transformer(const vue_t *v, float x, float y, float z)
{
    const float *t = v->t;
    float xx = t[0]*x + t[3]*y + t[6]*z + t[9]  + v->vxx;
    float yy = t[1]*x + t[4]*y + t[7]*z + t[10] + v->vyy;
    float zz = t[2]*x + t[5]*y + t[8]*z + t[11] + v->vzz;
    vec3 r = { v->ayyc*xx - v->ayys*zz, yy, v->ayys*xx + v->ayyc*zz };
    return r;
}

static vec3 tourner(const vue_t *v, float x, float y, float z)
{
    const float *t = v->t;
    vec3 r = { t[0]*x + t[3]*y + t[6]*z,
               t[1]*x + t[4]*y + t[7]*z,
               t[2]*x + t[5]*y + t[8]*z };
    return r;
}

static pt2 projeter(const vue_t *v, vec4 p)
{
    pt2 s = { v->xc + (p.x/p.z)*v->zoomx + v->viewx,
              v->yc - ((p.y/p.z)*v->zoomy + v->viewy) };
    return s;
}

static float determinant(vec3 p1, vec3 p2, vec3 p3)
{
    float x1 = p2.x-p1.x, y1 = p2.y-p1.y, z1 = p2.z-p1.z;
    float x2 = p3.x-p1.x, y2 = p3.y-p1.y, z2 = p3.z-p1.z;
    return p1.x*(y1*z2 - y2*z1) + p1.y*(z1*x2 - z2*x1) + p1.z*(x1*y2 - x2*y1);
}

/* ----------------------------------------------------------- decoupage */
/* garde les points tels que sens*(coord - z*a) >= 0 ; comp 0 = x, 1 = y */
static int couper(vec4 *in, int n, vec4 *out, float a, int comp, float sens)
{
    int m = 0;
    for (int i = 0; i < n; i++){
        vec4 p1 = in[i], p2 = in[(i+1) % n];
        float c1 = comp ? p1.y : p1.x, c2 = comp ? p2.y : p2.x;
        float d1 = sens*(c1 - p1.z*a), d2 = sens*(c2 - p2.z*a);
        if (d1 >= 0) out[m++] = p1;
        if ((d1 >= 0) != (d2 >= 0)){
            float den = (p2.z - p1.z)*a - (c2 - c1);
            if (den == 0) continue;
            float t = (p2.z*a - c2) / den;
            vec4 q = { p1.x*t + p2.x*(1-t), p1.y*t + p2.y*(1-t),
                       p1.z*t + p2.z*(1-t), p1.l*t + p2.l*(1-t) };
            out[m++] = q;
        }
    }
    return m;
}

static int decouper(const vue_t *v, vec4 *p, int n, vec4 *sortie)
{
    vec4 a[16], b[16];
    memcpy(a, p, n * sizeof(vec4));
    n = couper(a, n, b, v->a_left,   0, +1.0f);  if (!n) return 0;
    n = couper(b, n, a, v->a_right,  0, -1.0f);  if (!n) return 0;
    n = couper(a, n, b, v->a_top,    1, +1.0f);  if (!n) return 0;
    n = couper(b, n, a, v->a_bottom, 1, -1.0f);  if (!n) return 0;
    int m = 0;
    for (int i = 0; i < n; i++) if (a[i].z > 0) sortie[m++] = a[i];
    return m;
}

/* ------------------------------------------------------------- couleur */
static int pal5(int v){ return (v << 3) | (v >> 2); }

/* la teinte : trois composantes de 5 bits, plus le drapeau de pleine
   luminance. Ne depend que de l index, pas de l eclairage. */
static void teinte(uint32_t tex, int impaire, uint8_t *c5, int *plein)
{
    long i = (long)tex - 0x40000;
    int td = (i >= 0 && (size_t)i < TGP_N) ? TGP[i] : 0;
    int col = PAL[0x1000 | (td & 0x3FF)];
    int r = col & 0x1F, g = (col >> 5) & 0x1F, b = (col >> 10) & 0x1F;
    if (((td >> 10) & 3) == 1 && impaire){ int t = b; b = r; r = g; g = t; }
    c5[0] = r; c5[1] = g; c5[2] = b;
    *plein = (td & 0x400) != 0;
}
/* la rampe : la table de conversion du materiel, une par composante */
static void rampe(const uint8_t *c5, int plein, float lumval, uint8_t *c)
{
    int lum = plein ? 0x3F : ((int)lumval >> 2);
    if (lum > 0x3F) lum = 0x3F; else if (lum < 0) lum = 0;
    c[0] = pal5((XLAT[(c5[0] << 8) | lum]          >> 3) & 0x1F);
    c[1] = pal5((XLAT[(c5[1] << 8) | lum | 0x2000] >> 3) & 0x1F);
    c[2] = pal5((XLAT[(c5[2] << 8) | lum | 0x4000] >> 3) & 0x1F);
}
static void couleur(uint32_t tex, float lumval, int impaire, uint8_t *c)
{
    uint8_t c5[3]; int plein;
    teinte(tex, impaire, c5, &plein);
    rampe(c5, plein, lumval, c);
}

/* --------------------------------------------------------------- quads */
typedef struct {
    float   z;
    int     rang;
    int     n;
    pt2     p[10];
    float   lum[10];        /* luminance au sommet (pour le degrade lisse) */
    uint8_t col[3];         /* couleur plate : ce que fait le materiel */
    uint8_t c5[3];          /* teinte 5 bits, pour la rampe cote GPU */
    uint8_t plein;          /* pleine luminance forcee */
    int     moire;
    /* lancer de rayons : le quad entier, non decoupe, en espace camera */
    vec3    c[4];
    float   lv[4];
    float   amb;
    uint8_t cache;          /* face de dos : ombre seulement, jamais tramee */
    uint8_t sup;            /* clef z nulle : superposition */
    uint8_t zs;             /* mode de clef z (0 : reprend la precedente) */
    float   proj[6];        /* xc yc zoomx zoomy viewx viewy a la poussee */
    vec3    pc[10];         /* sommets decoupes, espace camera */
} quadr_t;

static quadr_t *QUADS; static int NQ, CAPQ;

static void pousser_quad(const quadr_t *q)
{
    if (NQ == CAPQ){ CAPQ = CAPQ ? CAPQ*2 : 4096; QUADS = realloc(QUADS, CAPQ*sizeof(quadr_t)); }
    QUADS[NQ++] = *q;
}

static int cmp_quads(const void *A, const void *B)
{
    const quadr_t *a = A, *b = B;
    if (a->z > b->z) return -1;
    if (a->z < b->z) return  1;
    return a->rang - b->rang;
}

static void remplir(const quadr_t *q)
{
    float xs[10], ys[10];
    for (int i = 0; i < q->n; i++){ xs[i] = q->p[i].x; ys[i] = q->p[i].y; }
    float mnx = xs[0], mxx = xs[0], mny = ys[0], mxy = ys[0];
    for (int i = 1; i < q->n; i++){
        if (xs[i] < mnx) mnx = xs[i]; if (xs[i] > mxx) mxx = xs[i];
        if (ys[i] < mny) mny = ys[i]; if (ys[i] > mxy) mxy = ys[i];
    }
    int x0 = (int)floorf(mnx), x1 = (int)ceilf(mxx);
    int y0 = (int)floorf(mny), y1 = (int)ceilf(mxy);
    if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0;
    if (x1 > LARG-1) x1 = LARG-1; if (y1 > HAUT-1) y1 = HAUT-1;
    if (x0 > x1 || y0 > y1) return;
    double aire = 0;
    for (int i = 0; i < q->n; i++){ int j = (i+1) % q->n; aire += xs[i]*ys[j] - xs[j]*ys[i]; }
    float sgn = aire >= 0 ? 1.0f : -1.0f;
    /* le polygone est convexe : sur chaque ligne, l ensemble des X qui
       satisfont toutes les demi-droites est un intervalle. On le calcule au
       lieu de tester chaque pixel -- meme resultat, dix fois plus vite. */
    for (int y = y0; y <= y1; y++){
        float Y = y + 0.5f;
        float lo = x0 + 0.5f, hi = x1 + 0.5f;
        int vide = 0;
        for (int i = 0; i < q->n; i++){
            int j = (i+1) % q->n;
            float D = sgn*(ys[j] - ys[i]);
            float C = sgn*((xs[j]-xs[i])*(Y-ys[i])) + D*xs[i];
            if (D > 0){ float m = C/D; if (m < hi) hi = m; }
            else if (D < 0){ float m = C/D; if (m > lo) lo = m; }
            else if (C < 0){ vide = 1; break; }
        }
        if (vide) continue;
        int xa = (int)ceilf(lo - 0.5f), xb = (int)floorf(hi - 0.5f);
        if (xa < x0) xa = x0; if (xb > x1) xb = x1;
        if (xa > xb) continue;
        uint8_t *d = IMG + ((size_t)y*LARG + xa)*3;
        if (q->moire){
            for (int x = xa; x <= xb; x++, d += 3)
                if ((((x/ECH) + (y/ECH)) & 1) != 0){ d[0]=q->col[0]; d[1]=q->col[1]; d[2]=q->col[2]; }
        } else {
            for (int x = xa; x <= xb; x++, d += 3){ d[0]=q->col[0]; d[1]=q->col[1]; d[2]=q->col[2]; }
        }
    }
}

static int RT_ACTIF = 0;      /* exporter aussi la scene pour le traceur */
static int SANS_DESSIN = 0;   /* pour l export : on accumule sans remplir */
static void gpu_ajouter_lot(void);
static int MODE_GPU = 0;      /* les lots sont tries par vue puis exportes */
static void dessiner(void)
{
    if (MODE_GPU){ qsort(QUADS, NQ, sizeof(quadr_t), cmp_quads); gpu_ajouter_lot(); NQ = 0; return; }
    if (SANS_DESSIN) return;
    qsort(QUADS, NQ, sizeof(quadr_t), cmp_quads);
    for (int i = 0; i < NQ; i++) remplir(&QUADS[i]);
    NQ = 0;
}

/* ---------------------------------------------------- normales lissees */
/* Le materiel ne connait qu une normale PAR POLYGONE : l eclairage est plat,
   et c est ce que le rastériseur de reference reproduit. Pour le GPU on
   calcule en plus, quand LISSAGE > 0, une normale par SOMMET : moyenne des
   normales des faces qui partagent ce sommet ET dont l angle avec la face
   courante reste sous le seuil. Les aretes vives (carrosserie, batiments)
   sont donc preservees, les surfaces courbes (pneus, casques) s adoucissent.
   C est un ecart delibere au materiel, pas une correction. */
static float LISSAGE = 0.0f;        /* cosinus du seuil ; 0 = pas de lissage */

#define LIS_MAXF 2048
#define LIS_MAXV 8192
static struct {
    int    nf;
    vec3   n[LIS_MAXF];             /* normale de face, espace objet */
    int    s[LIS_MAXF][4];          /* sommets de la face (indices) */
    int    ns[LIS_MAXF];
    int    nv;
    float  v[LIS_MAXV][3];          /* positions des sommets */
    int    tete[LIS_MAXV];          /* premiere face incidente */
    int    suiv[LIS_MAXF*4];        /* liste chainee face/sommet */
    int    face[LIS_MAXF*4];
    int    nlien;
} LIS;

static int lis_sommet(float x, float y, float z)
{
    for (int i = 0; i < LIS.nv; i++){
        float dx = LIS.v[i][0]-x, dy = LIS.v[i][1]-y, dz = LIS.v[i][2]-z;
        if (dx*dx + dy*dy + dz*dz < 1e-8f) return i;
    }
    if (LIS.nv >= LIS_MAXV) return -1;
    LIS.v[LIS.nv][0] = x; LIS.v[LIS.nv][1] = y; LIS.v[LIS.nv][2] = z;
    LIS.tete[LIS.nv] = -1;
    return LIS.nv++;
}
static void lis_ajouter(int f, int s)
{
    if (s < 0 || LIS.nlien >= LIS_MAXF*4) return;
    LIS.suiv[LIS.nlien] = LIS.tete[s]; LIS.face[LIS.nlien] = f;
    LIS.tete[s] = LIS.nlien++;
}
/* pre-passe : collecte les faces d un objet en espace objet */
static void lis_collecter(size_t o, uint32_t taille)
{
    float *R = (float *)ROM;
    LIS.nf = LIS.nv = LIS.nlien = 0;
    if (o + 6 > ROM_N) return;
    float o0[3] = { R[o+0], R[o+1], R[o+2] }, o1[3] = { R[o+3], R[o+4], R[o+5] };
    o += 6;
    for (uint32_t i = 0; i < taille && o + 10 <= ROM_N && LIS.nf < LIS_MAXF; i++, o += 10){
        uint32_t flags = ROM[o];
        int typ = flags & 3;
        if (!typ) break;
        float p0[3] = { R[o+4], R[o+5], R[o+6] };
        float p1[3];
        if (typ == 2){ p1[0]=p0[0]; p1[1]=p0[1]; p1[2]=p0[2]; }
        else { p1[0]=R[o+7]; p1[1]=R[o+8]; p1[2]=R[o+9]; }
        int lien = (flags >> 8) & 3;
        if (lien){
            int f = LIS.nf++;
            float nx = R[o+1], ny = R[o+2], nz = R[o+3];
            float nn = sqrtf(nx*nx + ny*ny + nz*nz);
            if (nn > 0){ nx /= nn; ny /= nn; nz /= nn; }
            LIS.n[f].x = nx; LIS.n[f].y = ny; LIS.n[f].z = nz;
            float *q[4] = { o1, o0, p0, p1 };
            LIS.ns[f] = 4;
            for (int k = 0; k < 4; k++){
                int s = lis_sommet(q[k][0], q[k][1], q[k][2]);
                LIS.s[f][k] = s; lis_ajouter(f, s);
            }
        }
        if (lien == 0 || lien == 2){ memcpy(o0, p0, 12); memcpy(o1, p1, 12); }
        else if (lien == 1) memcpy(o1, p0, 12);
        else if (lien == 3) memcpy(o0, p1, 12);
    }
}
/* normale lissee du sommet k de la face f */
static vec3 lis_normale(int f, int k)
{
    vec3 acc = LIS.n[f];
    int s = LIS.s[f][k];
    if (s < 0 || LISSAGE <= 0) return acc;
    float ax = acc.x, ay = acc.y, az = acc.z;
    for (int l = LIS.tete[s]; l >= 0; l = LIS.suiv[l]){
        int g = LIS.face[l];
        if (g == f) continue;
        float d = LIS.n[f].x*LIS.n[g].x + LIS.n[f].y*LIS.n[g].y + LIS.n[f].z*LIS.n[g].z;
        if (d < LISSAGE) continue;
        ax += LIS.n[g].x; ay += LIS.n[g].y; az += LIS.n[g].z;
    }
    float nn = sqrtf(ax*ax + ay*ay + az*az);
    if (nn > 0){ ax /= nn; ay /= nn; az /= nn; }
    vec3 r = { ax, ay, az };
    return r;
}

/* --------------------------------------------------------------- objet */
static float OLDZ;

/* luminance d une normale d espace objet, formule du materiel */
static float luminance(const vue_t *v, vec3 no, int lm, uint32_t flags)
{
    vec3 vn = tourner(v, no.x, no.y, no.z);
    float nn = sqrtf(vn.x*vn.x + vn.y*vn.y + vn.z*vn.z);
    vec3 n = vn;
    if (nn > 0){ n.x /= nn; n.y /= nn; n.z /= nn; }
    float dif = n.x*v->light.x + n.y*v->light.y + n.z*v->light.z;
    float d = v->lp[lm & 31].d, a = v->lp[lm & 31].a, sp = v->lp[lm & 31].s;
    int pw = v->lp[lm & 31].p;
    float spec = 0.0f;
    if (v->spec && pw && sp > 0 && (flags & 0x400000u)){
        float t = 2.0f*dif*n.z - v->light.z;
        if (t > 0){
            if (pw >= 2) t *= t;
            if (pw >= 4) t *= t;
            if (pw >= 7) t *= t;
            spec = t*sp; if (spec > 1.0f) spec = 1.0f;
        }
    }
    float ln = a + d*(dif > 0 ? dif : 0.0f) + spec;
    if (ln > 1.0f) ln = 1.0f;
    return 255.0f*ln;
}

static void pousser_objet(vue_t *v, uint32_t tex, uint32_t poly, uint32_t taille, int impaire)
{
    if (tex == 0xFFFFFFFFu || taille >= 0x1000000u) return;
    if (poly & 0x800000u) return;
    size_t o = poly & 0x7FFFFFu;
    if (o + 6 > ROM_N) return;
    float *R = (float *)ROM;
    if (!taille) taille = 0xFFFFFFFFu;
    if (LISSAGE > 0) lis_collecter(o, taille);
    vec3 old0 = transformer(v, R[o+0], R[o+1], R[o+2]);
    vec3 old1 = transformer(v, R[o+3], R[o+4], R[o+5]);
    o += 6;
    int f = 0;
    for (uint32_t i = 0; i < taille && o + 10 <= ROM_N; i++, o += 10){
        uint32_t flags = ROM[o];
        int typ = flags & 3;
        if (!typ) break;
        if (flags & 0x1000u) tex++;
        int lm = ((flags >> 17) & 15) | ((flags & 0x400000u) ? 0x80 : 0);
        vec3 nobj = { R[o+1], R[o+2], R[o+3] };
        vec3 p0 = transformer(v, R[o+4], R[o+5], R[o+6]);
        vec3 p1 = (typ == 2) ? p0 : transformer(v, R[o+7], R[o+8], R[o+9]);
        int lien = (flags >> 8) & 3;
        int fc = -1;
        if (lien) fc = f++;
        int garde = lien != 0, dos = 0;
        if (garde && !(flags & 0x4000u) && determinant(old1, old0, p0) > 0){ garde = 0; dos = 1; }
        if (dos && RT_ACTIF && MODE_GPU){
            /* face de dos : le materiel l ecarte, le traceur la garde pour
               les ombres (un objet ferme projette aussi par ses dos) */
            quadr_t q; memset(&q, 0, sizeof q);
            q.rang = NQ; q.n = 0; q.cache = 1;
            q.proj[0] = v->xc; q.proj[1] = v->yc; q.proj[2] = v->zoomx;
            q.proj[3] = v->zoomy; q.proj[4] = v->viewx; q.proj[5] = v->viewy;
            q.c[0] = old1; q.c[1] = old0; q.c[2] = p0; q.c[3] = p1;
            pousser_quad(&q);
        }
        if (garde){
            int zs = (flags >> 10) & 3;
            float z;
            if (zs == 0) z = OLDZ;
            else if (zs == 1){
                z = old1.z; if (old0.z < z) z = old0.z; if (p0.z < z) z = p0.z; if (p1.z < z) z = p1.z;
                OLDZ = z;
            } else if (zs == 2){
                z = old1.z; if (old0.z > z) z = old0.z; if (p0.z > z) z = p0.z; if (p1.z > z) z = p1.z;
                OLDZ = z;
            } else z = 0.0f;
            /* luminance plate : celle du materiel */
            float lumplat = luminance(v, nobj, lm, flags);
            /* luminance au sommet : identique a la plate sans lissage */
            float lv[4] = { lumplat, lumplat, lumplat, lumplat };
            if (LISSAGE > 0 && fc >= 0 && fc < LIS.nf)
                for (int k = 0; k < 4; k++)
                    lv[k] = luminance(v, lis_normale(fc, k), lm, flags);

            vec4 brut[4] = {
                { old1.x, old1.y, old1.z, lv[0] },
                { old0.x, old0.y, old0.z, lv[1] },
                { p0.x,   p0.y,   p0.z,   lv[2] },
                { p1.x,   p1.y,   p1.z,   lv[3] } };
            vec4 dec[16];
            int m = decouper(v, brut, 4, dec);
            if (m >= 3 || (RT_ACTIF && MODE_GPU)){
                quadr_t q; q.z = z; q.rang = NQ; q.n = m < 3 ? 0 : (m > 10 ? 10 : m);
                q.cache = 0; q.sup = (zs == 3); q.zs = (uint8_t)zs;
                q.c[0] = old1; q.c[1] = old0; q.c[2] = p0; q.c[3] = p1;
                for (int k = 0; k < 4; k++) q.lv[k] = lv[k];
                q.amb = 255.0f*v->lp[lm & 31].a;
                q.proj[0] = v->xc; q.proj[1] = v->yc; q.proj[2] = v->zoomx;
                q.proj[3] = v->zoomy; q.proj[4] = v->viewx; q.proj[5] = v->viewy;
                for (int k = 0; k < q.n; k++){
                    pt2 sp2 = projeter(v, dec[k]);
                    q.p[k].x = sp2.x*ECH; q.p[k].y = sp2.y*ECH;
                    q.pc[k].x = dec[k].x; q.pc[k].y = dec[k].y; q.pc[k].z = dec[k].z;
                    q.lum[k] = dec[k].l;
                }
                int plein;
                teinte(tex, impaire, q.c5, &plein);
                q.plein = (uint8_t)plein;
                rampe(q.c5, plein, lumplat, q.col);
                q.moire = (flags & 0x2000u) != 0;
                pousser_quad(&q);
            }
        }
        if (lien == 0 || lien == 2){ old0 = p0; old1 = p1; }
        else if (lien == 1) old1 = p0;
        else if (lien == 3) old0 = p1;
    }
}

/* ------------------------------------------------------------ tuiles */
/* motif : 32 octets par tuile 8x8, octets echanges dans le mot, pixel pair
   = quartet haut. Masque d index = 0x3FFF. */
static int motif_px(int tuile, int y, int x)
{
    size_t o = (size_t)tuile*32 + (size_t)y*4 + (x >> 1);
    o ^= 1;                                  /* echange des octets du mot */
    if (o >= 524288) return 0;
    int b = CHAR[o];
    return (x & 1) ? (b & 0x0F) : (b >> 4);
}

static uint8_t PENS[8192][3];
static void pens_calculer(void)
{
    for (int i = 0; i < 8192; i++){
        int v = PAL[i];
        int r = pal5(v & 0x1F), g = pal5((v >> 5) & 0x1F), b = pal5((v >> 10) & 0x1F);
        if (!(v & 0x8000)){ r >>= 1; g >>= 1; b >>= 1; }
        PENS[i][0] = r; PENS[i][1] = g; PENS[i][2] = b;
    }
}
static void pen(int idx, uint8_t *c){ c[0]=PENS[idx][0]; c[1]=PENS[idx][1]; c[2]=PENS[idx][2]; }

static uint8_t *MASQ;      /* si non nul : 1 la ou une couche de tuiles a ecrit */
/* Tuiles : transcription de segas24_tile_device::draw_common (MAME,
   segaic24.cpp). 4 plans de 64x64 tuiles (512x512 px). Registres en RAM de
   tuiles : 5000+t defilement X, 5004+t defilement Y (bit 15 = plan coupe),
   5004/5006 controle (bits 13-14 : modes fenetre), 4000+0x200*t defilement
   par ligne, 6000 (plans 0-1) / 6800 (plans 2-3) masque par ligne (4 mots de
   16 bits, 1 bit par colonne de 8 px : 1 = l autre plan). */
static void ecrire_px(int x, int y, int idx)
{
    uint8_t c[3]; pen(idx, c);
    for (int a = 0; a < ECH; a++)
        for (int b = 0; b < ECH; b++){
            size_t k = (size_t)(y*ECH+a)*LARG + (x*ECH+b);
            uint8_t *d = IMG + k*3;
            d[0]=c[0]; d[1]=c[1]; d[2]=c[2];
            if (MASQ) MASQ[k] = 1;
        }
}
/* pixel (sx, sy) du plan t, dessine en (x, y) si la categorie convient */
static void px_plan(int t, int sx, int sy, int x, int y, int tpri, int opaque)
{
    sx &= 511; sy &= 511;
    int m = TILE[t*0x1000 + (sy >> 3)*64 + (sx >> 3)];
    int p = motif_px(m & 0x3FFF, sy & 7, sx & 7);
    if (!opaque && (!p || ((m >> 15) & 1) != tpri)) return;
    ecrire_px(x, y, ((m >> 7) & 0xFF)*16 + p);
}
static void plan(int couche, int tpri, int opaque)
{
    int layer = couche;                               /* plan 0-3 */
    uint16_t hscr = TILE[0x5000 + layer];
    uint16_t vscr = TILE[0x5004 + layer];
    uint16_t ctrl = TILE[0x5004 + (layer & 2)];
    const uint16_t *mask = TILE + ((layer & 2) ? 0x6800 : 0x6000);
    if (vscr & 0x8000) return;                        /* plan coupe */
    if (ctrl & 0x6000){
        /* modes fenetre : le plan pair decide pour la paire */
        if (layer & 1) return;
        int vy = vscr & 0x1ff;
        const uint16_t *tb = TILE + 0x4000 + 0x200*layer;
        int mode = (ctrl & 0x6000) >> 13;
        for (int y = 0; y < 384; y++){
            int h, lg, ld, coupe;           /* x < coupe : plan lg ; sinon ld */
            if (hscr & 0x8000){
                uint16_t hs = tb[y];
                h = hs & 0x1ff;
                if (mode == 1){
                    int v = (-vscr) & 0x1ff, l = layer;
                    if (!((-vscr) & 0x200)) l ^= 1;
                    if (y >= v) l ^= 1;
                    lg = ld = l; coupe = 0;
                } else {
                    lg = layer; if (!(hs & 0x200)) lg ^= 1;
                    ld = lg ^ 1; coupe = h;
                }
            } else {
                h = hscr & 0x1ff;
                if (mode == 1){
                    int v = (-vscr) & 0x1ff, l = layer;
                    if (!((-vscr) & 0x200)) l ^= 1;
                    if (y >= v) l ^= 1;
                    lg = ld = l; coupe = 0;
                } else {
                    lg = layer; if (!(hscr & 0x200)) lg ^= 1;
                    ld = lg ^ 1; coupe = h;
                }
            }
            /* set_scrollx(-h) : l ecran en x montre le plan en x - h */
            for (int x = 0; x < 496; x++)
                px_plan(x < coupe ? lg : ld, x - h, y + vy, x, y, tpri, opaque);
        }
        return;
    }
    int win = layer & 1;
    int vy = vscr & 0x1ff;
    for (int y = 0; y < 384; y++){
        int hx = (hscr & 0x8000) ? ((-TILE[0x4000 + 0x200*layer + y]) & 0x1ff) : ((-hscr) & 0x1ff);
        int sy = (hscr & 0x8000) ? vy + y : vy + y;
        for (int x = 0; x < 496; x++){
            uint16_t m = mask[y*4 + (x >> 7)];
            if (win) m = ~m;
            if (m & (0x8000 >> ((x & 127) >> 3))) continue;      /* colonne de l autre plan */
            px_plan(layer, hx + x, sy, x, y, tpri, opaque);
        }
    }
}

/* ----------------------------------------------------------- marcheur */
static uint16_t *DL;
/* bibliotheque : les envois de la liste (couleurs, eclairage) sont appliques
   et persistent d une trame a l autre, comme dans la carte */
static int APPLIQUER_ENVOIS = 0;
static int SEULEMENT_ENVOIS = 0;   /* balayage sans dessin (tgp_scan) */
static int rd(int a){ return DL[a & 0x7FFF]; }
static uint32_t readi(int a){ return (uint32_t)rd(a) | ((uint32_t)rd(a+1) << 16); }
static int readi16(int a){ return (int16_t)rd(a); }
static float readf(int a){ return f_de_u32(readi(a)); }

static const vue_t *VUE_LOT;   /* la vue du lot en cours (pour l export RT) */
/* images intermediaires : crochets appeles par marcher() (definis plus bas) */
static int INTERP;            /* 1 : la liste parcourue est melangee avec la precedente */
static void interp_matrice(float *t, int o);
static void interp_lumiere(vec3 *l);
static void interp_zoom(float *zx, float *zy);
static void interp_decalage(float *x, float *y);
static void interp_depart(void);
static void marcher(vue_t *v, int impaire)
{
    int o = 0;
    VUE_LOT = v;
    if (INTERP) interp_depart();
    OLDZ = 0.0f;
    for (;;){
        uint32_t typ = readi(o);
        if (typ == 0) o += 2;
        else if (typ == 1 || typ == 0x41){
            if (!SEULEMENT_ENVOIS) pousser_objet(v, readi(o+2), readi(o+4), readi(o+6), impaire);
            o += 8;
        }
        else if (typ == 2){
            o += 18;
            for (;;){ uint32_t fl = readi(o+2); if (!(fl & 3)) break;
                      o += ((fl & 3) == 2) ? 12 : 20; if (o > 0x8000) break; }
            o += 4;
        }
        else if (typ == 3){
            if (!SEULEMENT_ENVOIS) dessiner();
            v->xc = readi16(o+4);  v->yc = 383 - (readi16(o+6) - 39);
            v->x1 = readi16(o+8);  v->y2 = 383 - (readi16(o+10) - 39);
            v->x2 = readi16(o+12); v->y1 = 383 - (readi16(o+14) - 39);
            frustum(v); o += 16;
        }
        else if (typ == 4){
            /* ecriture de couleurs dans la RAM du TGP video (m_tgp_ram) */
            uint32_t adr = readi(o+2); int len = (int)readi(o+4) + 1;
            if (APPLIQUER_ENVOIS)
                for (int i = 0; i < len; i++){
                    long k = (long)adr - 0x40000 + i;
                    if (k >= 0 && (size_t)k < TGP_N) TGP[k] = (uint16_t)rd(o+6+2*i);
                }
            o += 6 + len*2;
        }
        else if (typ == 5) o += 6 + readi(o+4)*2;   /* RAM de polygones : non utilisee par VR */
        else if (typ == 6){
            /* parametres d eclairage (set_lightparam) */
            uint32_t adr = readi(o+2); int len = (int)readi(o+4);
            if (APPLIQUER_ENVOIS)
                for (int i = 0; i < len; i++){
                    uint32_t u = readi(o+6+2*i); int j = (int)adr + i;
                    if (j < 0 || j >= 32) continue;
                    v->lp[j].d = (u & 0xFF)/255.0f;         v->lp[j].a = ((u >> 8) & 0xFF)/255.0f;
                    v->lp[j].s = ((u >> 16) & 0xFF)/255.0f; v->lp[j].p = (u >> 24) & 0xFF;
                    LP_PERSIST[j].d = v->lp[j].d; LP_PERSIST[j].a = v->lp[j].a;
                    LP_PERSIST[j].s = v->lp[j].s; LP_PERSIST[j].p = v->lp[j].p;
                }
            o += 6 + len*2;
        }
        else if (typ == 7){ v->spec = readi(o+2) & 1; o += 4; }
        else if (typ == 8) o += 4;
        else if (typ == 9){ v->zoomx = readf(o+2)*4; v->zoomy = readf(o+4)*4; if (INTERP) interp_zoom(&v->zoomx, &v->zoomy); frustum(v); o += 6; }
        else if (typ == 0xa){
            float x = readf(o+2), y = readf(o+4), z = readf(o+6);
            float n = sqrtf(x*x + y*y + z*z);
            if (n > 0){ x /= n; y /= n; z /= n; }
            v->light.x = x; v->light.y = y; v->light.z = z;
            if (INTERP) interp_lumiere(&v->light);
            o += 8;
        }
        else if (typ == 0xb){ for (int i = 0; i < 12; i++) v->t[i] = readf(o+2+2*i); if (INTERP) interp_matrice(v->t, o); o += 26; }
        else if (typ == 0xc){ v->viewx = readf(o+2); v->viewy = readf(o+4); if (INTERP) interp_decalage(&v->viewx, &v->viewy); frustum(v); o += 6; }
        else break;
        if (o >= 0x8000) break;
    }
    if (!SEULEMENT_ENVOIS) dessiner();
}

/* ------------------------------------------------- export pour le GPU */
/* On exporte la scene APRES decoupage et projection : chaque quad est une
   liste de sommets en coordonnees ecran (flottants, resolution 496x384) plus
   sa couleur. Le GPU n a plus qu a remplir -- a la resolution qu il veut, avec
   l anticrenelage qu il veut. L ordre du tableau est l ordre du peintre. */
static FILE *EXPORT;

static void exporter_quads(const char *nom)
{
    qsort(QUADS, NQ, sizeof(quadr_t), cmp_quads);
    FILE *f = fopen(nom, "wb");
    fwrite("VRQ2", 1, 4, f);
    uint32_t n = NQ; fwrite(&n, 4, 1, f);
    float dims[2] = { 496.0f, 384.0f }; fwrite(dims, 4, 2, f);
    for (int i = 0; i < NQ; i++){
        quadr_t *q = &QUADS[i];
        uint8_t e[6] = { (uint8_t)q->n, (uint8_t)q->moire,
                         q->c5[0], q->c5[1], q->c5[2], q->plein };
        fwrite(e, 1, 6, f);
        fwrite(&q->z, 4, 1, f);
        for (int k = 0; k < q->n; k++){
            float s3[3] = { q->p[k].x / ECH, q->p[k].y / ECH, q->lum[k] };
            fwrite(s3, 4, 3, f);
        }
    }
    fclose(f);
    printf("%s : %d quads\n", nom, NQ);
}

/* La table de conversion du materiel, en image : 64 luminances de large,
   32 teintes de haut. Le canal rouge porte la rampe du banc 0, le vert celle
   du banc 0x2000, le bleu celle du banc 0x4000. Le nuanceur y lit trois fois,
   une par composante -- c est exactement le chemin de la carte. */
static void exporter_rampe(const char *nom)
{
    FILE *o = fopen(nom, "wb");
    fprintf(o, "P6\n64 32\n255\n");
    for (int c = 0; c < 32; c++)
        for (int l = 0; l < 64; l++){
            uint8_t px[3] = {
                (uint8_t)pal5((XLAT[(c << 8) | l]          >> 3) & 0x1F),
                (uint8_t)pal5((XLAT[(c << 8) | l | 0x2000] >> 3) & 0x1F),
                (uint8_t)pal5((XLAT[(c << 8) | l | 0x4000] >> 3) & 0x1F) };
            fwrite(px, 1, 3, o);
        }
    fclose(o);
}

static void ecrire_ppm(const char *nom)
{
    FILE *o = fopen(nom, "wb");
    fprintf(o, "P6\n%d %d\n255\n", LARG, HAUT);
    fwrite(IMG, 1, (size_t)LARG*HAUT*3, o);
    fclose(o);
}

/* -------------------------------------------------------------- main */
static vue_t VUE0;

static void rendre_une(const char *dl, const char *tile, const char *pal, const char *sortie)
{
    free(DL); free(TILE); free(PAL);
    DL   = lire(dl, NULL);
    TILE = lire(tile, NULL);
    PAL  = lire(pal, NULL);
    pens_calculer();
    vue_t v = VUE0;
    { uint8_t c[3]; pen(0, c);
      for (size_t i = 0; i < (size_t)LARG*HAUT; i++) memcpy(IMG + i*3, c, 3); }
    plan(3, 0, 1); plan(2, 0, 1); plan(1, 0, 0); plan(0, 0, 0);
    marcher(&v, 0);
    plan(3, 1, 0); plan(2, 1, 0); plan(1, 1, 0); plan(0, 1, 0);
    if (sortie){
        FILE *out = fopen(sortie, "wb");
        fprintf(out, "P6\n%d %d\n255\n", LARG, HAUT);
        fwrite(IMG, 1, (size_t)LARG*HAUT*3, out);
        fclose(out);
    }
}

#ifndef VR_BIBLIO
int main(int argc, char **argv)
{
    int serie = 0, N = 0, exporte = 0;
    if (argc >= 5 && !strcmp(argv[1], "--exporter")){
        exporte = 1;
        if (argc > 5){ float deg = atof(argv[5]); LISSAGE = deg > 0 ? cosf(deg*3.14159265f/180.0f) : 0.0f; }
    }
    else if (argc >= 3 && !strcmp(argv[1], "--serie")){ serie = 1; N = atoi(argv[2]); if (argc > 3) ECH = atoi(argv[3]); }
    else if (argc < 5){
        fprintf(stderr, "usage: %s <dl.bin> <tile.bin> <palette.bin> <sortie.ppm> [echelle]\n"
                        "       %s --serie <N> [echelle]\n", argv[0], argv[0]);
        return 1;
    }
    else if (argc > 5) ECH = atoi(argv[5]);
    LARG = 496*ECH; HAUT = 384*ECH;

    size_t n;
    ROM  = lire("rast_polygons.bin", &n);   ROM_N = n/4;
    XLAT = lire("rast_color_xlat.bin", NULL);
    TGP  = lire("tgpram16.bin", &n);        TGP_N = n/2;
    CHAR = lire("char_ram.bin", NULL);
    IMG  = calloc((size_t)LARG*HAUT, 3);

    memset(&VUE0, 0, sizeof VUE0);
    vue_identite(&VUE0);
    VUE0.ayyc = 1.0f; VUE0.zoomx = VUE0.zoomy = 1.0f; VUE0.light.z = 1.0f;
    { FILE *g = fopen("lightparams.txt", "r");
      if (g){ unsigned u; int i = 0;
        while (i < 32 && fscanf(g, "%x", &u) == 1){
            VUE0.lp[i].d = (u & 0xFF)/255.0f;
            VUE0.lp[i].a = ((u >> 8) & 0xFF)/255.0f;
            VUE0.lp[i].s = ((u >> 16) & 0xFF)/255.0f;
            VUE0.lp[i].p = (u >> 24) & 0xFF; i++;
        }
        fclose(g);
      } }

    if (exporte){
        DL   = lire(argv[2], NULL);
        TILE = lire(argv[3], NULL);
        PAL  = lire(argv[4], NULL);
        pens_calculer();
        /* 1. le fond : stylo 0 + plans de categorie 0 */
        { uint8_t c[3]; pen(0, c);
          for (size_t i = 0; i < (size_t)LARG*HAUT; i++) memcpy(IMG + i*3, c, 3); }
        plan(3, 0, 1); plan(2, 0, 1); plan(1, 0, 0); plan(0, 0, 0);
        ecrire_ppm("export_fond.ppm");
        /* 2. l affichage de tete, sur fond magenta pour servir de masque */
        for (size_t i = 0; i < (size_t)LARG*HAUT; i++){
            IMG[i*3+0] = 255; IMG[i*3+1] = 0; IMG[i*3+2] = 255; }
        plan(3, 1, 0); plan(2, 1, 0); plan(1, 1, 0); plan(0, 1, 0);
        ecrire_ppm("export_hud.ppm");
        /* 3. les quads, dans l ordre du peintre */
        { vue_t v = VUE0;
          NQ = 0; OLDZ = 0.0f;
          SANS_DESSIN = 1;
          marcher(&v, 0);
          SANS_DESSIN = 0;
          exporter_quads(LISSAGE > 0 ? "export_quads_lisse.bin" : "export_quads.bin"); }
        exporter_rampe("export_rampe.ppm");
        return 0;
    }
    if (!serie){ rendre_une(argv[1], argv[2], argv[3], argv[4]); return 0; }

    char a[64], b[64], c[64], d[64];
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (int k = 1; k <= N; k++){
        snprintf(a, sizeof a, "gen_dl_%d.bin",   k);
        snprintf(b, sizeof b, "gen_tile_%d.bin", k);
        snprintf(c, sizeof c, "gen_pal_%d.bin",  k);
        snprintf(d, sizeof d, "filmn/f%03d.ppm", k);
        rendre_une(a, b, c, d);
    }
    clock_gettime(CLOCK_MONOTONIC, &t1);
    double ms = (t1.tv_sec - t0.tv_sec)*1000.0 + (t1.tv_nsec - t0.tv_nsec)/1e6;
    printf("%d trames en %.0f ms, soit %.1f ms par trame (%.0f images par seconde)\n",
           N, ms, ms/N, 1000.0*N/ms);
    return 0;
}
#endif

#ifdef VR_BIBLIO
/* ------------------------------------------------ interface de bibliotheque */
#include "vr.h"
int vr_rendu_init(const char *dossier)
{
    extern void *(*vr_fichier_memoire)(const char *nom, size_t *taille);   /* vr_machine.c */
    size_t nm = 0;
    if (vr_fichier_memoire && (ROM = vr_fichier_memoire("rast_polygons.bin", &nm))) ROM_N = nm / 4;
    else {
    char chemin[1200]; snprintf(chemin, sizeof chemin, "%s/rast_polygons.bin", dossier);
    FILE *f = fopen(chemin, "rb"); if (!f) return -1;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    ROM = malloc((size_t)n);
    if (!ROM || fread(ROM, 1, (size_t)n, f) != (size_t)n){ fclose(f); return -1; }
    fclose(f); ROM_N = (size_t)n / 4;
    }
    TGP_N = 0x100000 - 0x40000; TGP = calloc(TGP_N, 2);
    ECH = 1; LARG = 496; HAUT = 384;
    IMG = calloc((size_t)LARG*HAUT, 3);
    memset(&VUE0, 0, sizeof VUE0);
    vue_identite(&VUE0);
    VUE0.ayyc = 1.0f; VUE0.zoomx = VUE0.zoomy = 1.0f; VUE0.light.z = 1.0f;
    APPLIQUER_ENVOIS = 1;
    return (TGP && IMG) ? 0 : -1;
}
void vr_rendu(const uint8_t *mem, int liste, int rendu3d, uint8_t *rgb)
{
    DL   = (uint16_t *)(mem + (liste ? 0x610000 : 0x600000));
    TILE = (uint16_t *)(mem + 0x700000);
    PAL  = (uint16_t *)(mem + 0x900000);
    XLAT = (uint16_t *)(mem + 0x910000);
    CHAR = (uint8_t  *)(mem + 0x780000);
    pens_calculer();
    vue_t v = VUE0;
    for (int j = 0; j < 32; j++){
        v.lp[j].d = LP_PERSIST[j].d; v.lp[j].a = LP_PERSIST[j].a;
        v.lp[j].s = LP_PERSIST[j].s; v.lp[j].p = LP_PERSIST[j].p;
    }
    { uint8_t c[3]; pen(0, c);
      for (size_t i = 0; i < (size_t)LARG*HAUT; i++) memcpy(IMG + i*3, c, 3); }
    plan(3, 0, 1); plan(2, 0, 1); plan(1, 0, 0); plan(0, 0, 0);
    if (rendu3d){ NQ = 0; OLDZ = 0.0f; marcher(&v, 0); }
    plan(3, 1, 0); plan(2, 1, 0); plan(1, 1, 0); plan(0, 1, 0);
    memcpy(rgb, IMG, (size_t)LARG*HAUT*3);
}
/* tgp_scan : une trame non dessinee applique quand meme les envois */
void vr_rendu_envois(const uint8_t *mem, int liste)
{
    DL = (uint16_t *)(mem + (liste ? 0x610000 : 0x600000));
    vue_t v = VUE0;
    SEULEMENT_ENVOIS = 1; marcher(&v, 0); SEULEMENT_ENVOIS = 0;
}

/* ------------------------------------------------------- sortie GPU
   Le decor de tuiles est rendu en logiciel (fond opaque, tete avec masque),
   la 3D est exportee en triangles APRES decoupage et projection, dans
   l ordre du peintre de la carte (tri par vue). */
static vr_sommet *GS; static int GN, GCAP;
static vr_rt_tri *RTT; static int RTN, RTCAP;
static vr_rt_lot RTL[256]; static int RTLN, RT_TRACE = -1, RT_RANG;
static void rt_tri(const quadr_t *q, int a, int b, int c)
{
    const vec3 *P[3] = { &q->c[a], &q->c[b], &q->c[c] };
    float e1x = P[1]->x-P[0]->x, e1y = P[1]->y-P[0]->y, e1z = P[1]->z-P[0]->z;
    float e2x = P[2]->x-P[0]->x, e2y = P[2]->y-P[0]->y, e2z = P[2]->z-P[0]->z;
    float nx = e1y*e2z - e1z*e2y, ny = e1z*e2x - e1x*e2z, nz = e1x*e2y - e1y*e2x;
    float l1 = e1x*e1x + e1y*e1y + e1z*e1z, l2 = e2x*e2x + e2y*e2y + e2z*e2z;
    if (l1 <= 0 || l2 <= 0 || nx*nx + ny*ny + nz*nz <= 1e-12f*l1*l2) return;   /* degenere */
    if (RTN == RTCAP){ RTCAP = RTCAP ? RTCAP*2 : 16384; RTT = realloc(RTT, (size_t)RTCAP*sizeof *RTT); }
    vr_rt_tri *t = &RTT[RTN++];
    int id[3] = { a, b, c };
    for (int j = 0; j < 3; j++){
        t->p[j][0] = P[j]->x; t->p[j][1] = P[j]->y; t->p[j][2] = P[j]->z;
        t->lum[j] = q->lv[id[j]];
    }
    t->amb = q->amb;
    t->r5 = q->c5[0]; t->g5 = q->c5[1]; t->b5 = q->c5[2];
    t->drap = (uint8_t)((q->plein ? VR_RT_PLEIN : 0) | (q->cache ? VR_RT_CACHE : 0) | (q->zs << 2));
    t->rang = RT_RANG;
}
/* Le jeu change parfois de projection AU MILIEU d un lot (zoom, decalage :
   commandes 9 et 0xC, sans nouvelle fenetre) -- la carte du circuit en haut
   a gauche est dessinee ainsi. Ces polygones n ont pas d espace camera
   commun avec la scene : le traceur prend la projection majoritaire du lot,
   les autres restent tramees par-dessus, comme des superpositions. */
static int meme_proj(const float *a, const float *b){ return !memcmp(a, b, 6*sizeof(float)); }
static void gpu_ajouter_lot(void)
{
    vr_rt_lot *L = RTLN < 256 ? &RTL[RTLN] : 0;
    if (L){ L->t0 = RTN; L->s0 = GN; }
    const float *maj = 0;
    if (RT_ACTIF && NQ){
        /* projection majoritaire (vote de Boyer-Moore puis verification) */
        int c = 0;
        for (int i = 0; i < NQ; i++){
            if (!c){ maj = QUADS[i].proj; c = 1; }
            else c += meme_proj(maj, QUADS[i].proj) ? 1 : -1;
        }
    }
    for (int i = 0; i < NQ; i++){
        quadr_t *q = &QUADS[i];
        RT_RANG++;
        if (maj && !meme_proj(maj, q->proj)) q->sup = 1;
        for (int k = 1; k + 1 < q->n; k++){
            if (GN + 3 > GCAP){ GCAP = GCAP ? GCAP*2 : 16384; GS = realloc(GS, (size_t)GCAP*sizeof *GS); }
            int idx[3] = { 0, k, k+1 };
            /* plan du triangle, espace camera, tourne vers la camera */
            float pl[4] = { 0, 0, 0, 0 };
            if (RT_ACTIF){
                vec3 a = q->pc[0], b = q->pc[k], c = q->pc[k+1];
                float e1x = b.x-a.x, e1y = b.y-a.y, e1z = b.z-a.z, e2x = c.x-a.x, e2y = c.y-a.y, e2z = c.z-a.z;
                float nx = e1y*e2z - e1z*e2y, ny = e1z*e2x - e1x*e2z, nz = e1x*e2y - e1y*e2x;
                float nl = sqrtf(nx*nx + ny*ny + nz*nz);
                if (nl > 0){
                    nx /= nl; ny /= nl; nz /= nl;
                    float dd = nx*a.x + ny*a.y + nz*a.z;
                    if (dd > 0){ nx = -nx; ny = -ny; nz = -nz; dd = -dd; }
                    pl[0] = nx; pl[1] = ny; pl[2] = nz; pl[3] = dd;
                }
            }
            for (int j = 0; j < 3; j++){
                vr_sommet *s = &GS[GN++];
                s->x = q->p[idx[j]].x; s->y = q->p[idx[j]].y; s->lum = q->lum[idx[j]];
                s->r5 = q->c5[0]; s->g5 = q->c5[1]; s->b5 = q->c5[2];
                s->drap = (uint8_t)((q->moire ? 1 : 0) | (q->plein ? 2 : 0) | (q->sup ? 8 : 0));
                s->pl[0] = pl[0]; s->pl[1] = pl[1]; s->pl[2] = pl[2]; s->pl[3] = pl[3]; s->amb = q->amb;
            }
        }
        /* le traceur : ni les ombres tramees (il fait les vraies), ni les
           superpositions (tramees par-dessus, comme le materiel) */
        if (RT_ACTIF && L && !q->moire && !q->sup){ rt_tri(q, 0, 1, 2); rt_tri(q, 0, 2, 3); }
    }
    if (!L) return;
    const vue_t *v = VUE_LOT;
    L->tn = RTN - L->t0; L->sn = GN - L->s0;
    if (L->tn == 0 && L->sn == 0) return;          /* lot vide : on ne le garde pas */
    if (maj){ L->xc = maj[0]; L->yc = maj[1]; L->zoomx = maj[2]; L->zoomy = maj[3];
              L->viewx = maj[4]; L->viewy = maj[5]; }
    else { L->xc = v->xc; L->yc = v->yc; L->zoomx = v->zoomx; L->zoomy = v->zoomy;
           L->viewx = v->viewx; L->viewy = v->viewy; }
    L->x1 = v->x1; L->x2 = v->x2; L->y1 = v->y1; L->y2 = v->y2;
    L->lx = v->light.x; L->ly = v->light.y; L->lz = v->light.z;
    RTLN++;
}
void vr_rendu_rt_actif(int oui){ RT_ACTIF = oui != 0; }
int vr_rendu_rt_scene(const vr_rt_tri **tri, const vr_rt_lot **lots, int *nlots, int *trace)
{
    *tri = RTT; *lots = RTL; *nlots = RTLN; *trace = RT_TRACE;
    return RTN;
}
static void vers_rgba(uint32_t *d, const uint8_t *msk){
    for (size_t i = 0; i < (size_t)LARG*HAUT; i++)
        d[i] = (uint32_t)IMG[i*3] | ((uint32_t)IMG[i*3+1] << 8) | ((uint32_t)IMG[i*3+2] << 16)
             | ((msk ? (msk[i] ? 0xFFu : 0u) : 0xFFu) << 24);
}
void vr_rendu_lissage(float degres){ LISSAGE = degres > 0 ? cosf(degres*3.14159265f/180.0f) : 0.0f; }
/* Les couches de tuiles (fond, tete) et la 3D sont independantes : sous
   Windows, les tuiles partent sur un fil pendant que la 3D est parcourue,
   et l appelant peut encore glisser du travail (le BVH du traceur) avant
   de les attendre (vr_rendu_gpu_fin). */
static uint32_t *T_FOND, *T_TETE;
static void tuiles_gpu(void)
{
    static uint8_t *msk;
    if (!msk) msk = malloc((size_t)LARG*HAUT);
    uint32_t *fond = T_FOND, *tete = T_TETE;
    pens_calculer();
    /* fond : stylo 0 puis les couches de categorie 0 */
    { uint8_t c[3]; pen(0, c);
      for (size_t i = 0; i < (size_t)LARG*HAUT; i++) memcpy(IMG + i*3, c, 3); }
    plan(3, 0, 1); plan(2, 0, 1); plan(1, 0, 0); plan(0, 0, 0);
    vers_rgba(fond, 0);
    /* tete (categorie 1) : seulement ce que les couches ecrivent */
    memset(msk, 0, (size_t)LARG*HAUT); MASQ = msk;
    plan(3, 1, 0); plan(2, 1, 0); plan(1, 1, 0); plan(0, 1, 0);
    MASQ = 0;
    vers_rgba(tete, msk);
}
#ifdef _WIN32
/* (pas de windows.h ici : il definit CHAR, nom deja pris dans ce fichier) */
__declspec(dllimport) void *__stdcall CreateThread(void *, size_t, unsigned long (__stdcall *)(void *), void *, unsigned long, unsigned long *);
__declspec(dllimport) unsigned long __stdcall WaitForSingleObject(void *, unsigned long);
__declspec(dllimport) int __stdcall CloseHandle(void *);
static void *FIL_TUILES;
static unsigned long __stdcall fil_tuiles(void *p){ (void)p; tuiles_gpu(); return 0; }
#elif defined(__ANDROID__) || defined(VR_FILS_POSIX)
#include <pthread.h>
static pthread_t FIL_TUILES; static int FIL_VIVANT;
static void *fil_tuiles(void *p){ (void)p; tuiles_gpu(); return 0; }
#endif
static void tuiles_attendre(void)
{
#ifdef _WIN32
    if (FIL_TUILES){ WaitForSingleObject(FIL_TUILES, 0xFFFFFFFFu); CloseHandle(FIL_TUILES); FIL_TUILES = 0; }
#elif defined(__ANDROID__) || defined(VR_FILS_POSIX)
    if (FIL_VIVANT){ pthread_join(FIL_TUILES, 0); FIL_VIVANT = 0; }
#endif
}
static void tuiles_lancer(void)
{
#ifdef _WIN32
    FIL_TUILES = CreateThread(0, 0, fil_tuiles, 0, 0, 0);
    if (!FIL_TUILES) tuiles_gpu();
#elif defined(__ANDROID__) || defined(VR_FILS_POSIX)
    FIL_VIVANT = pthread_create(&FIL_TUILES, 0, fil_tuiles, 0) == 0;
    if (!FIL_VIVANT) tuiles_gpu();
#else
    tuiles_gpu();
#endif
}
static const uint32_t *COPIE_FOND, *COPIE_TETE;   /* images intermediaires : tuiles retardees */
static uint32_t *DEST_FOND, *DEST_TETE;
void vr_rendu_gpu_fin(void)
{
    tuiles_attendre();
    if (COPIE_FOND){
        memcpy(DEST_FOND, COPIE_FOND, (size_t)VR_LARG*VR_HAUT*4);
        memcpy(DEST_TETE, COPIE_TETE, (size_t)VR_LARG*VR_HAUT*4);
        COPIE_FOND = COPIE_TETE = 0;
    }
}
static int gpu_3d(int rendu3d, const vr_sommet **tri);
int vr_rendu_gpu_debut(const uint8_t *mem, int liste, int rendu3d,
                       uint32_t *fond, uint32_t *tete, const vr_sommet **tri)
{
    vr_rendu_gpu_fin();
    DL   = (uint16_t *)(mem + (liste ? 0x610000 : 0x600000));
    TILE = (uint16_t *)(mem + 0x700000);
    PAL  = (uint16_t *)(mem + 0x900000);
    XLAT = (uint16_t *)(mem + 0x910000);
    CHAR = (uint8_t  *)(mem + 0x780000);
    T_FOND = fond; T_TETE = tete;
    tuiles_lancer();
    return gpu_3d(rendu3d, tri);
}
static int gpu_3d(int rendu3d, const vr_sommet **tri)
{
    GN = 0; RTN = 0; RTLN = 0; RT_TRACE = -1; RT_RANG = 0;
    if (rendu3d){
        vue_t v = VUE0;
        for (int j = 0; j < 32; j++){
            v.lp[j].d = LP_PERSIST[j].d; v.lp[j].a = LP_PERSIST[j].a;
            v.lp[j].s = LP_PERSIST[j].s; v.lp[j].p = LP_PERSIST[j].p;
        }
        NQ = 0; OLDZ = 0.0f; MODE_GPU = 1; marcher(&v, 0); MODE_GPU = 0;
    }
    if (RT_ACTIF){
        /* on trace le lot le plus peuple (la vue 3D principale) ; ses
           triangles tramables sont marques, hors superpositions */
        int best = -1, nb = 0;
        for (int l = 0; l < RTLN; l++) if (RTL[l].tn > nb){ nb = RTL[l].tn; best = l; }
        RT_TRACE = best;
        if (best >= 0)
            for (int i = RTL[best].s0; i < RTL[best].s0 + RTL[best].sn; i++)
                if (!(GS[i].drap & 8)) GS[i].drap |= 4;
    }
    *tri = GS;
    return GN;
}

/* ------------------------------------------------ images intermediaires
   Le jeu construit une liste d affichage toutes les deux trames (30 Hz sur
   un ecran a 57,5 Hz). La liste ne contient pas de polygones mais des
   OBJETS : une matrice (commande 0xB, espace camera) puis un modele de la
   ROM. Entre deux listes, on retrouve chaque matrice dans la precedente
   (meme modele, meme couleur, la plus proche) et on la melange : le
   decoupage, l eclairage et le tri sont refaits sur la scene intermediaire,
   donc l image reste juste. Les tuiles (ciel, tete) sont gardees par trame
   et servies avec le meme retard que la 3D, pour que tout reste aligne. */
#define HN 6          /* listes gardees */
#define TN 4          /* trames de tuiles gardees */
typedef struct { uint16_t dl[0x8000]; unsigned debut; } inst_t;
static inst_t *HIST; static int HIST_N;                    /* anneau, HIST_N listes vues */
static struct { unsigned trame; int r3d; uint32_t *fond, *tete; } TT[TN]; static int TT_N;
#define IA_MAX 512
static struct { float t[12]; uint32_t poly, tex; uint8_t pris; } IA[IA_MAX]; static int IA_N;
static vec3 IA_LUM[64]; static int IA_NLUM, IB_NLUM;
static float IA_ZOOM[64][2]; static int IA_NZOOM, IB_NZOOM;
static float IA_DEC[64][2]; static int IA_NDEC, IB_NDEC;
static float ALPHA = 1.0f;
unsigned vr_interp_melanges, vr_interp_refus;               /* statistiques (essais) */

/* taille d une commande de la liste en o, 0 = fin */
static int taille_cmd(int o)
{
    uint32_t typ = readi(o);
    switch (typ){
    case 0: return 2;
    case 1: case 0x41: return 8;
    case 2: { int p = o + 18;
              for (;;){ uint32_t fl = readi(p+2); if (!(fl & 3)) break; p += ((fl & 3) == 2) ? 12 : 20; if (p > 0x8000) break; }
              return p + 4 - o; }
    case 3: return 16;
    case 4: return 6 + ((int)readi(o+4) + 1)*2;
    case 5: case 6: return 6 + (int)readi(o+4)*2;
    case 7: case 8: return 4;
    case 9: case 0xc: return 6;
    case 0xa: return 8;
    case 0xb: return 26;
    }
    return 0;
}
/* le premier objet dessine sous la matrice en o (sa clef d appariement) */
static int clef_matrice(int o, uint32_t *poly, uint32_t *tex)
{
    o += 26;
    while (o < 0x8000){
        uint32_t typ = readi(o);
        if (typ == 1 || typ == 0x41){ *tex = readi(o+2); *poly = readi(o+4); return 1; }
        if (typ == 0xb) return 0;
        int n = taille_cmd(o); if (!n) return 0;
        o += n;
    }
    return 0;
}
/* releve de la liste precedente (DL pointe dessus) */
static void interp_relever(void)
{
    IA_N = IA_NLUM = IA_NZOOM = IA_NDEC = 0;
    for (int o = 0; o < 0x8000; ){
        uint32_t typ = readi(o);
        if (typ == 0xb && IA_N < IA_MAX){
            for (int i = 0; i < 12; i++) IA[IA_N].t[i] = readf(o+2+2*i);
            IA[IA_N].pris = 0;
            if (clef_matrice(o, &IA[IA_N].poly, &IA[IA_N].tex)) IA_N++;
        } else if (typ == 0xa && IA_NLUM < 64){
            float x = readf(o+2), y = readf(o+4), z = readf(o+6), n = sqrtf(x*x + y*y + z*z);
            if (n > 0){ x /= n; y /= n; z /= n; }
            IA_LUM[IA_NLUM].x = x; IA_LUM[IA_NLUM].y = y; IA_LUM[IA_NLUM].z = z; IA_NLUM++;
        } else if (typ == 9 && IA_NZOOM < 64){
            IA_ZOOM[IA_NZOOM][0] = readf(o+2)*4; IA_ZOOM[IA_NZOOM][1] = readf(o+4)*4; IA_NZOOM++;
        } else if (typ == 0xc && IA_NDEC < 64){
            IA_DEC[IA_NDEC][0] = readf(o+2); IA_DEC[IA_NDEC][1] = readf(o+4); IA_NDEC++;
        }
        int n = taille_cmd(o); if (!n) break;
        o += n;
    }
}
static void interp_depart(void){ IB_NLUM = IB_NZOOM = IB_NDEC = 0; for (int i = 0; i < IA_N; i++) IA[i].pris = 0; }
static float lerp(float a, float b, float t){ return a + (b - a)*t; }
static void interp_matrice(float *t, int o)
{
    uint32_t poly, tex;
    if (!clef_matrice(o, &poly, &tex)) return;
    int best = -1; float bd = 0;
    for (int i = 0; i < IA_N; i++){
        if (IA[i].pris || IA[i].poly != poly || IA[i].tex != tex) continue;
        float dx = t[9]-IA[i].t[9], dy = t[10]-IA[i].t[10], dz = t[11]-IA[i].t[11];
        float d = dx*dx + dy*dy + dz*dz;
        if (best < 0 || d < bd){ best = i; bd = d; }
    }
    /* un objet trop loin de son homologue : changement de camera, ou un
       autre objet du meme modele. On le laisse tel quel. */
    if (best < 0 || bd > 40.0f*40.0f){ vr_interp_refus++; return; }
    IA[best].pris = 1;
    const float *a = IA[best].t;
    float r[12];
    for (int i = 0; i < 12; i++) r[i] = lerp(a[i], t[i], ALPHA);
    /* rotation : melange lineaire puis reorthonormalisation (colonnes,
       normes conservees). Au-dela de ~50 degres (roues qui tournent vite),
       la rotation de la liste la plus recente est gardee. */
    float dmax = 0;
    for (int i = 0; i < 9; i++){ float d = fabsf(a[i] - t[i]); if (d > dmax) dmax = d; }
    float na[3], nb[3];
    for (int c = 0; c < 3; c++){
        na[c] = sqrtf(a[3*c]*a[3*c] + a[3*c+1]*a[3*c+1] + a[3*c+2]*a[3*c+2]);
        nb[c] = sqrtf(t[3*c]*t[3*c] + t[3*c+1]*t[3*c+1] + t[3*c+2]*t[3*c+2]);
    }
    float nm = nb[0] > nb[1] ? nb[0] : nb[1]; if (nb[2] > nm) nm = nb[2];
    if (dmax > 0.8f*nm) for (int i = 0; i < 9; i++) r[i] = t[i];
    else if (dmax > 1e-6f*nm && na[0] > 0 && na[1] > 0 && na[2] > 0 && nb[0] > 0 && nb[1] > 0 && nb[2] > 0){
        float *c0 = r, *c1 = r + 3, *c2 = r + 6;
        float l0 = sqrtf(c0[0]*c0[0] + c0[1]*c0[1] + c0[2]*c0[2]);
        if (l0 > 0){
            float u0[3] = { c0[0]/l0, c0[1]/l0, c0[2]/l0 };
            float p = c1[0]*u0[0] + c1[1]*u0[1] + c1[2]*u0[2];
            float v1[3] = { c1[0]-p*u0[0], c1[1]-p*u0[1], c1[2]-p*u0[2] };
            float l1 = sqrtf(v1[0]*v1[0] + v1[1]*v1[1] + v1[2]*v1[2]);
            if (l1 > 0){
                float u1[3] = { v1[0]/l1, v1[1]/l1, v1[2]/l1 };
                float u2[3] = { u0[1]*u1[2]-u0[2]*u1[1], u0[2]*u1[0]-u0[0]*u1[2], u0[0]*u1[1]-u0[1]*u1[0] };
                if (u2[0]*c2[0] + u2[1]*c2[1] + u2[2]*c2[2] < 0){ u2[0] = -u2[0]; u2[1] = -u2[1]; u2[2] = -u2[2]; }
                float s0 = lerp(na[0], nb[0], ALPHA), s1 = lerp(na[1], nb[1], ALPHA), s2 = lerp(na[2], nb[2], ALPHA);
                for (int k = 0; k < 3; k++){ c0[k] = u0[k]*s0; c1[k] = u1[k]*s1; c2[k] = u2[k]*s2; }
            }
        }
    }
    for (int i = 0; i < 12; i++) t[i] = r[i];
    vr_interp_melanges++;
}
static void interp_lumiere(vec3 *l)
{
    int k = IB_NLUM++;
    if (k >= IA_NLUM) return;
    vec3 a = IA_LUM[k];
    float x = lerp(a.x, l->x, ALPHA), y = lerp(a.y, l->y, ALPHA), z = lerp(a.z, l->z, ALPHA);
    float n = sqrtf(x*x + y*y + z*z);
    if (n > 0.5f){ l->x = x/n; l->y = y/n; l->z = z/n; }
}
static void interp_paire(float (*A)[2], int na, int *k, float *x, float *y)
{
    int i = (*k)++;
    if (i >= na) return;
    /* un saut franc (autre camera) n est pas melange */
    if (fabsf(A[i][0] - *x) > 0.2f*fabsf(*x) + 1.0f || fabsf(A[i][1] - *y) > 0.2f*fabsf(*y) + 1.0f) return;
    *x = lerp(A[i][0], *x, ALPHA); *y = lerp(A[i][1], *y, ALPHA);
}
static void interp_zoom(float *zx, float *zy){ interp_paire(IA_ZOOM, IA_NZOOM, &IB_NZOOM, zx, zy); }
static void interp_decalage(float *x, float *y){ interp_paire(IA_DEC, IA_NDEC, &IB_NDEC, x, y); }

/* a chaque trame d ecran : garde la liste affichee si elle est nouvelle,
   et calcule les tuiles de la trame (sur un fil) */
void vr_interp_noter(const uint8_t *mem, int liste, int rendu3d, unsigned trame)
{
    if (!HIST){
        HIST = calloc(HN, sizeof *HIST);
        for (int i = 0; i < TN; i++){ TT[i].fond = malloc((size_t)VR_LARG*VR_HAUT*4); TT[i].tete = malloc((size_t)VR_LARG*VR_HAUT*4); }
        if (!HIST) return;
    }
    static unsigned der_trame;
    if (TT_N && trame != der_trame + 1){ tuiles_attendre(); HIST_N = TT_N = 0; }   /* trou : on repart de zero */
    der_trame = trame;
    const uint16_t *dl = (const uint16_t *)(mem + (liste ? 0x610000 : 0x600000));
    inst_t *der = HIST_N ? &HIST[(HIST_N - 1) % HN] : 0;
    if (!der || memcmp(der->dl, dl, sizeof der->dl)){
        inst_t *h = &HIST[HIST_N % HN];
        memcpy(h->dl, dl, sizeof h->dl); h->debut = trame; HIST_N++;
    }
    tuiles_attendre();
    int k = TT_N % TN; TT_N++;
    TT[k].trame = trame; TT[k].r3d = rendu3d;
    TILE = (uint16_t *)(mem + 0x700000);
    PAL  = (uint16_t *)(mem + 0x900000);
    XLAT = (uint16_t *)(mem + 0x910000);
    CHAR = (uint8_t  *)(mem + 0x780000);
    T_FOND = TT[k].fond; T_TETE = TT[k].tete;
    tuiles_lancer();
}
/* la scene a l instant T (en trames d ecran, T <= derniere trame notee) */
int vr_rendu_gpu_interp(const uint8_t *mem, double T, uint32_t *fond, uint32_t *tete, const vr_sommet **tri)
{
    (void)mem;
    if (!HIST || !HIST_N || !TT_N){ *tri = GS; return 0; }
    /* tuiles : la trame floor(T), sinon la plus proche avant */
    unsigned tf = T < 0 ? 0 : (unsigned)T;
    int kt = -1;
    for (int i = (TT_N > TN ? TT_N - TN : 0); i < TT_N; i++){
        int k = i % TN;
        if (TT[k].trame <= tf && (kt < 0 || TT[k].trame >= TT[kt].trame)) kt = k;
    }
    if (kt < 0) kt = (TT_N - (TT_N > TN ? TN : TT_N)) % TN;          /* la plus ancienne */
    COPIE_FOND = TT[kt].fond; COPIE_TETE = TT[kt].tete; DEST_FOND = fond; DEST_TETE = tete;
    /* listes : A = la derniere commencee a T, B = la suivante */
    int i0 = HIST_N > HN ? HIST_N - HN : 0, ia = -1;
    for (int i = i0; i < HIST_N; i++) if ((double)HIST[i % HN].debut <= T) ia = i;
    if (ia < 0) ia = i0;
    const inst_t *A = &HIST[ia % HN], *B = ia + 1 < HIST_N ? &HIST[(ia + 1) % HN] : 0;
    double ecart = B ? (double)B->debut - (double)A->debut : 0;
    double al = B ? (T - (double)A->debut) / ecart : 0;
    if (B && ecart <= 4 && al > 0.001 && al < 0.999){
        DL = (uint16_t *)A->dl; interp_relever();
        DL = (uint16_t *)B->dl; ALPHA = (float)al; INTERP = 1;
    } else DL = (uint16_t *)(B && al >= 0.999 ? B->dl : A->dl);
    int n = gpu_3d(TT[kt].r3d, tri);
    INTERP = 0; ALPHA = 1.0f;
    return n;
}
int vr_rendu_gpu(const uint8_t *mem, int liste, int rendu3d,
                 uint32_t *fond, uint32_t *tete, const vr_sommet **tri)
{
    int n = vr_rendu_gpu_debut(mem, liste, rendu3d, fond, tete, tri);
    vr_rendu_gpu_fin();
    return n;
}
/* la table de conversion du materiel, en image 64 x 32 : rouge = banc 0,
   vert = banc 0x2000, bleu = banc 0x4000 (une rampe de 64 luminances par
   teinte 5 bits) */
void vr_rendu_rampe(const uint8_t *mem, uint32_t *rgba64x32)
{
    const uint16_t *X = (const uint16_t *)(mem + 0x910000);
    for (int c = 0; c < 32; c++)
        for (int l = 0; l < 64; l++)
            rgba64x32[c*64 + l] = (uint32_t)pal5((X[(c << 8) | l] >> 3) & 0x1F)
                                | ((uint32_t)pal5((X[(c << 8) | l | 0x2000] >> 3) & 0x1F) << 8)
                                | ((uint32_t)pal5((X[(c << 8) | l | 0x4000] >> 3) & 0x1F) << 16)
                                | 0xFF000000u;
}
#endif
