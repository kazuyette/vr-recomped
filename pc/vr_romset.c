/* vr_romset.c - reads Virtua Racing's MAME ROM set (vr.zip) in place and serves the data files the port loads
 * (v60_code.bin, rom_banques.bin, ...) from memory, so no file is extracted (decomp kit rule 5).
 *
 * Chip layout, [verified] 2026-11-23 by rebuilding the donnees/ files (dumped from MAME) byte for byte:
 * - v60_code.bin   (0xFC0000-0xFFFFFF): epr-14878a.4 then epr-14879a.5, concatenated.
 * - rom_200000.bin (0x200000, 1 MB): epr-14882.14 / epr-14883.15 interleaved byte by byte (even / odd).
 * - rom_banques.bin (8 MB): pairs (14880,14881) (14884,14885) (14886,14887) (14888,14889), each pair interleaved
 *   byte by byte, pairs concatenated (4 MB); the upper 4 MB read 0xFF (nothing mapped).
 * - rast_polygons.bin (16 MB): pairs (14890,14891) .. (14896,14897), each pair interleaved every 2 bytes.
 * - copro_data.bin (2 MB): mpr-14898.39 .. mpr-14901.42 interleaved byte by byte, in that order.
 * - tgp_tables.bin (256 KB): opr14742 / opr14743 interleaved every 2 bytes.
 * - son_68k.bin (256 KB): epr-14870a.7 byte-swapped, then zeros. son_pcm1/2.bin (4 MB): mpr-14873.32 / mpr-14876.4,
 *   then zeros.
 * - eeprom_ref.bin: 93c45.bin (factory EEPROM, MAME). nvram_ref.bin: 64 KB of zeros (battery RAM of a new board,
 *   as MAME starts it); the game initialises it on the first boot.
 * Zip + inflate code: copied from Scud Race's romset.c (own code, no library). */
#include "vr_romset.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#ifndef _WIN32
#include <unistd.h>
#endif

/* ------------------------------------------------------------------ inflate */
typedef struct { const uint8_t *src; size_t slen, pos; uint32_t bitbuf; int bitcnt; uint8_t *dst; size_t dlen, dpos; int err; } inf_t;
typedef struct { short count[16], symbol[288]; } huff_t;

static int getbits(inf_t *s, int need)
{
    uint32_t v = s->bitbuf;
    while (s->bitcnt < need) {
        if (s->pos >= s->slen) { s->err = 1; return 0; }
        v |= (uint32_t)s->src[s->pos++] << s->bitcnt; s->bitcnt += 8;
    }
    s->bitbuf = v >> need; s->bitcnt -= need;
    return (int)(v & ((1u << need) - 1));
}
static int decode(inf_t *s, const huff_t *h)
{
    int code = 0, first = 0, index = 0;
    for (int len = 1; len < 16; len++) {
        code |= getbits(s, 1);
        int count = h->count[len];
        if (code - first < count) return h->symbol[index + (code - first)];
        index += count; first += count; first <<= 1; code <<= 1;
    }
    s->err = 1; return 0;
}
static void build(huff_t *h, const short *len, int n)
{
    short offs[16]; memset(h->count, 0, sizeof h->count);
    for (int i = 0; i < n; i++) h->count[len[i]]++;
    h->count[0] = 0; offs[1] = 0;
    for (int i = 1; i < 15; i++) offs[i + 1] = offs[i] + h->count[i];
    for (int i = 0; i < n; i++) if (len[i]) h->symbol[offs[len[i]]++] = (short)i;
}
static void put(inf_t *s, uint8_t b) { if (s->dpos < s->dlen) s->dst[s->dpos++] = b; else s->err = 1; }
static void codes(inf_t *s, const huff_t *lc, const huff_t *dc)
{
    static const short lbase[29] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258};
    static const short lext[29] = {0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0};
    static const int dbase[30] = {1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
    static const short dext[30] = {0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13};
    for (;;) {
        int sym = decode(s, lc); if (s->err) return;
        if (sym < 256) { put(s, (uint8_t)sym); continue; }
        if (sym == 256) return;
        sym -= 257; if (sym >= 29) { s->err = 1; return; }
        int len = lbase[sym] + getbits(s, lext[sym]);
        int ds = decode(s, dc); if (s->err || ds >= 30) { s->err = 1; return; }
        size_t dist = (size_t)dbase[ds] + (size_t)getbits(s, dext[ds]);
        if (dist > s->dpos) { s->err = 1; return; }
        while (len--) put(s, s->dst[s->dpos - dist]);
        if (s->err) return;
    }
}
static int inflate_raw(const uint8_t *src, size_t slen, uint8_t *dst, size_t dlen)
{
    inf_t s; memset(&s, 0, sizeof s); s.src = src; s.slen = slen; s.dst = dst; s.dlen = dlen;
    int last;
    do {
        last = getbits(&s, 1); int type = getbits(&s, 2);
        if (s.err) return 0;
        if (type == 0) {                                            /* stored */
            s.bitbuf = 0; s.bitcnt = 0;
            if (s.pos + 4 > s.slen) return 0;
            unsigned n = s.src[s.pos] | s.src[s.pos + 1] << 8; s.pos += 4;
            if (s.pos + n > s.slen || s.dpos + n > s.dlen) return 0;
            memcpy(s.dst + s.dpos, s.src + s.pos, n); s.pos += n; s.dpos += n;
        } else if (type == 1) {                                     /* fixed Huffman */
            static huff_t lf, df; static int init;
            if (!init) {
                short l[288]; int i;
                for (i = 0; i < 144; i++) l[i] = 8; for (; i < 256; i++) l[i] = 9; for (; i < 280; i++) l[i] = 7; for (; i < 288; i++) l[i] = 8;
                build(&lf, l, 288); for (i = 0; i < 30; i++) l[i] = 5; build(&df, l, 30); init = 1;
            }
            codes(&s, &lf, &df);
        } else if (type == 2) {                                     /* dynamic Huffman */
            static const short order[19] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
            short l[320]; huff_t lc, dc;
            int nlen = getbits(&s, 5) + 257, ndist = getbits(&s, 5) + 1, ncode = getbits(&s, 4) + 4, i;
            if (nlen > 286 || ndist > 30) return 0;
            memset(l, 0, sizeof l);
            for (i = 0; i < ncode; i++) l[order[i]] = (short)getbits(&s, 3);
            build(&lc, l, 19);
            for (i = 0; i < nlen + ndist; ) {
                int sym = decode(&s, &lc), rep = 0, v = 0; if (s.err) return 0;
                if (sym < 16) { l[i++] = (short)sym; continue; }
                if (sym == 16) { if (!i) return 0; v = l[i - 1]; rep = 3 + getbits(&s, 2); }
                else if (sym == 17) rep = 3 + getbits(&s, 3); else rep = 11 + getbits(&s, 7);
                if (i + rep > nlen + ndist) return 0;
                while (rep--) l[i++] = (short)v;
            }
            build(&lc, l, nlen); build(&dc, l + nlen, ndist);
            codes(&s, &lc, &dc);
        } else return 0;
        if (s.err) return 0;
    } while (!last);
    return s.dpos == dlen;
}

/* ------------------------------------------------------------------ zip */
static uint32_t crc32_of(const uint8_t *p, size_t n)
{
    static uint32_t t[256]; static int init;
    if (!init) { for (uint32_t i = 0; i < 256; i++) { uint32_t c = i; for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1; t[i] = c; } init = 1; }
    uint32_t c = 0xFFFFFFFFu; while (n--) c = t[(c ^ *p++) & 255] ^ (c >> 8); return ~c;
}
static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

typedef struct { uint8_t *data; size_t size; uint8_t *cd; size_t cdsize; unsigned entries; } zip_t;

/* Android (RecompDroid): the picked file arrives as /proc/self/fd/N. Reopening that link by name is refused for files
 * outside the app (scoped storage), so the descriptor itself is used (dup'ed, read from offset 0). */
static FILE *open_rb(const char *path)
{
    FILE *f = fopen(path, "rb");
#ifndef _WIN32
    if (!f && strncmp(path, "/proc/self/fd/", 14) == 0) {
        int fd = dup(atoi(path + 14));
        if (fd >= 0) { lseek(fd, 0, SEEK_SET); f = fdopen(fd, "rb"); if (!f) close(fd); }
    }
#endif
    return f;
}

static int zip_open(const char *path, zip_t *z, char *why, size_t whylen)
{
    memset(z, 0, sizeof *z);
    FILE *f = open_rb(path); if (!f) { snprintf(why, whylen, "cannot open: %s", strerror(errno)); return 0; }
    long n = -1;
    if (fseek(f, 0, SEEK_END) == 0) { n = ftell(f); fseek(f, 0, SEEK_SET); }
    if (n >= 0) {
        z->data = (uint8_t *)malloc(n ? (size_t)n : 1); z->size = (size_t)n;
        if (!z->data || fread(z->data, 1, (size_t)n, f) != (size_t)n) { snprintf(why, whylen, "read error"); fclose(f); free(z->data); z->data = NULL; return 0; }
    } else {                                                        /* not seekable (a pipe from a cloud provider) */
        size_t cap = 64u << 20, len = 0, got; z->data = (uint8_t *)malloc(cap);
        while (z->data && (got = fread(z->data + len, 1, cap - len, f)) > 0) {
            len += got;
            if (len == cap) { uint8_t *nd = (uint8_t *)realloc(z->data, cap * 2); if (!nd) { free(z->data); z->data = NULL; break; } z->data = nd; cap *= 2; }
        }
        z->size = len;
        if (!z->data) { snprintf(why, whylen, "out of memory"); fclose(f); return 0; }
    }
    fclose(f);
    if (z->size < 22) { snprintf(why, whylen, "file too small (%lu bytes)", (unsigned long)z->size); return 0; }
    snprintf(why, whylen, "no zip directory (%lu bytes read)", (unsigned long)z->size);
    for (size_t i = z->size - 22; ; i--) {                         /* end of central directory */
        if (le32(z->data + i) == 0x06054B50u) {
            z->entries = le16(z->data + i + 10); z->cdsize = le32(z->data + i + 12);
            size_t off = le32(z->data + i + 16); if (off + z->cdsize > z->size) return 0;
            z->cd = z->data + off; return 1;
        }
        if (i == 0 || z->size - i > 0x10000 + 22) break;
    }
    return 0;
}
/* file named `name` at the root of the zip -> malloc'd buffer of `want` bytes (CRC checked) */
static uint8_t *zip_read(zip_t *z, const char *name, size_t want, char *err, size_t errlen)
{
    const uint8_t *p = z->cd, *end = z->cd + z->cdsize; size_t nl = strlen(name);
    for (unsigned e = 0; e < z->entries && p + 46 <= end; e++) {
        if (le32(p) != 0x02014B50u) break;
        unsigned method = le16(p + 10), fnl = le16(p + 28), xl = le16(p + 30), cl = le16(p + 32);
        uint32_t crc = le32(p + 16), csize = le32(p + 20), usize = le32(p + 24), lho = le32(p + 42);
        if (fnl == nl && !memcmp(p + 46, name, nl)) {
            if (usize != want) { snprintf(err, errlen, "%s: size %u, expected %u", name, (unsigned)usize, (unsigned)want); return NULL; }
            if (lho + 30 > z->size || le32(z->data + lho) != 0x04034B50u) break;
            size_t doff = lho + 30 + le16(z->data + lho + 26) + le16(z->data + lho + 28);
            if (doff + csize > z->size) break;
            uint8_t *out = (uint8_t *)malloc(want); if (!out) { snprintf(err, errlen, "out of memory"); return NULL; }
            int ok = method == 0 ? (memcpy(out, z->data + doff, want), csize == want) : method == 8 ? inflate_raw(z->data + doff, csize, out, want) : 0;
            if (!ok) { free(out); snprintf(err, errlen, "%s: cannot decompress (method %u)", name, method); return NULL; }
            if (crc32_of(out, want) != crc) { free(out); snprintf(err, errlen, "%s: bad CRC (damaged ROM set)", name); return NULL; }
            return out;
        }
        p += 46 + fnl + xl + cl;
    }
    snprintf(err, errlen, "%s missing from the ROM set", name);
    return NULL;
}

/* ------------------------------------------------------------------ Virtua Racing */
static zip_t Z; static int Z_OK;
static char ERR[256];

const char *vr_romset_erreur(void){ return ERR; }

/* byte interleave of n chips every w bytes */
static uint8_t *entrelacer(const char *const *noms, int n, size_t taille, int w, char *err, size_t el)
{
    uint8_t *c[8] = {0}; uint8_t *o = (uint8_t *)malloc(taille * (size_t)n);
    if (!o){ snprintf(err, el, "out of memory"); return NULL; }
    for (int k = 0; k < n; k++) if (!(c[k] = zip_read(&Z, noms[k], taille, err, el))){ for (int j = 0; j < k; j++) free(c[j]); free(o); return NULL; }
    for (size_t i = 0; i < taille / (size_t)w; i++)
        for (int k = 0; k < n; k++) memcpy(o + (i * (size_t)n + (size_t)k) * (size_t)w, c[k] + i * (size_t)w, (size_t)w);
    for (int k = 0; k < n; k++) free(c[k]);
    return o;
}
/* pairs of chips interleaved, concatenated, padded with `bourrage` up to `total` */
static uint8_t *paires(const char *const *noms, int npaires, size_t taille, int w, size_t total, int bourrage, char *err, size_t el)
{
    uint8_t *o = (uint8_t *)malloc(total); if (!o){ snprintf(err, el, "out of memory"); return NULL; }
    memset(o, bourrage, total);
    for (int p = 0; p < npaires; p++){
        uint8_t *x = entrelacer(noms + 2 * p, 2, taille, w, err, el);
        if (!x){ free(o); return NULL; }
        memcpy(o + (size_t)p * 2 * taille, x, 2 * taille); free(x);
    }
    return o;
}
static uint8_t *simple(const char *nom, size_t taille, size_t total, int permuter, char *err, size_t el)
{
    uint8_t *c = zip_read(&Z, nom, taille, err, el); if (!c) return NULL;
    uint8_t *o = (uint8_t *)calloc(1, total); if (!o){ free(c); snprintf(err, el, "out of memory"); return NULL; }
    for (size_t i = 0; i < taille; i++) o[i] = c[permuter ? i ^ 1 : i];
    free(c); return o;
}

int vr_romset_ouvrir(const char *chemin)
{
    char why[160];
    ERR[0] = 0;
    if (Z_OK){ free(Z.data); Z_OK = 0; }
    if (!zip_open(chemin, &Z, why, sizeof why)){ snprintf(ERR, sizeof ERR, "cannot open %s as a zip file (%s)", chemin, why); free(Z.data); Z.data = NULL; return 0; }
    Z_OK = 1;
    /* everything the port needs must be there (checked now, read later) */
    static const char *const requis[] = { "epr-14878a.4", "epr-14879a.5", "epr-14882.14", "epr-14883.15", "epr-14870a.7",
        "mpr-14873.32", "mpr-14876.4", "opr14742.bin", "opr14743.bin", "93c45.bin", 0 };
    for (int i = 0; requis[i]; i++){
        const uint8_t *p = Z.cd; size_t nl = strlen(requis[i]); int vu = 0;
        for (unsigned e = 0; e < Z.entries && p + 46 <= Z.cd + Z.cdsize && le32(p) == 0x02014B50u; e++){
            unsigned fnl = le16(p + 28);
            if (fnl == nl && !memcmp(p + 46, requis[i], nl)) vu = 1;
            p += 46 + fnl + le16(p + 30) + le16(p + 32);
        }
        if (!vu){ snprintf(ERR, sizeof ERR, "%s missing from the ROM set (is it vr.zip?)", requis[i]); return 0; }
    }
    return 1;
}

void *vr_romset_fichier(const char *nom, size_t *taille)
{
    static const char *const v60[] = { "epr-14878a.4", "epr-14879a.5" };
    static const char *const r2[] = { "epr-14882.14", "epr-14883.15" };
    static const char *const bq[] = { "mpr-14880.6", "mpr-14881.7", "mpr-14884.8", "mpr-14885.9", "mpr-14886.10",
                                      "mpr-14887.11", "mpr-14888.12", "mpr-14889.13" };
    static const char *const pol[] = { "mpr-14890.26", "mpr-14891.27", "mpr-14892.28", "mpr-14893.29", "mpr-14894.30",
                                       "mpr-14895.31", "mpr-14896.32", "mpr-14897.33" };
    static const char *const cd[] = { "mpr-14898.39", "mpr-14899.40", "mpr-14900.41", "mpr-14901.42" };
    static const char *const tb[] = { "opr14742.bin", "opr14743.bin" };
    if (!Z_OK) return NULL;
    uint8_t *o = NULL; size_t n = 0; char *e = ERR; size_t el = sizeof ERR;
    if (!strcmp(nom, "v60_code.bin")){
        uint8_t *a = zip_read(&Z, v60[0], 0x20000, e, el), *b = a ? zip_read(&Z, v60[1], 0x20000, e, el) : NULL;
        if (a && b && (o = (uint8_t *)malloc(0x40000))){ memcpy(o, a, 0x20000); memcpy(o + 0x20000, b, 0x20000); n = 0x40000; }
        free(a); free(b);
    }
    else if (!strcmp(nom, "rom_200000.bin")){ if ((o = entrelacer(r2, 2, 0x80000, 1, e, el))) n = 0x100000; }
    else if (!strcmp(nom, "rom_banques.bin")){ if ((o = paires(bq, 4, 0x80000, 1, 0x800000, 0xFF, e, el))) n = 0x800000; }
    else if (!strcmp(nom, "rast_polygons.bin")){ if ((o = paires(pol, 4, 0x200000, 2, 0x1000000, 0, e, el))) n = 0x1000000; }
    else if (!strcmp(nom, "copro_data.bin")){ if ((o = entrelacer(cd, 4, 0x80000, 1, e, el))) n = 0x200000; }
    else if (!strcmp(nom, "tgp_tables.bin")){ if ((o = entrelacer(tb, 2, 0x20000, 2, e, el))) n = 0x40000; }
    else if (!strcmp(nom, "son_68k.bin")){ if ((o = simple("epr-14870a.7", 0x20000, 0x40000, 1, e, el))) n = 0x40000; }
    else if (!strcmp(nom, "son_pcm1.bin")){ if ((o = simple("mpr-14873.32", 0x200000, 0x400000, 0, e, el))) n = 0x400000; }
    else if (!strcmp(nom, "son_pcm2.bin")){ if ((o = simple("mpr-14876.4", 0x200000, 0x400000, 0, e, el))) n = 0x400000; }
    else if (!strcmp(nom, "eeprom_ref.bin")){ if ((o = zip_read(&Z, "93c45.bin", 128, e, el))) n = 128; }
    else if (!strcmp(nom, "nvram_ref.bin")){ if ((o = (uint8_t *)calloc(1, 0x10000))) n = 0x10000; }
    else return NULL;                                  /* not a ROM file: the caller reads it from its folder */
    if (o && taille) *taille = n;
    return o;
}

void vr_romset_fermer(void){ if (Z_OK){ free(Z.data); Z.data = NULL; Z_OK = 0; } }
