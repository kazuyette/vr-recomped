/* kit_rdpack.c - see kit_rdpack.h. Stored zip writer: each entry's local header is written with zero CRC / sizes,
 * the data copied while its CRC-32 is computed, then the header patched in place (RecompDroid reads packs with
 * java.util.zip.ZipInputStream, which needs the sizes in the local header of stored entries). */
#include "kit_rdpack.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#ifdef _WIN32
#include <windows.h>
static FILE *u8open(const char *p, const char *m)
{
    wchar_t wp[1100], wm[8]; MultiByteToWideChar(CP_UTF8, 0, p, -1, wp, 1100); MultiByteToWideChar(CP_UTF8, 0, m, -1, wm, 8);
    return _wfopen(wp, wm);
}
#define fseek64 _fseeki64
#define ftell64 _ftelli64
#else
static FILE *u8open(const char *p, const char *m) { return fopen(p, m); }
#define fseek64 fseeko
#define ftell64 ftello
#endif

static uint32_t crc_tab[256];
static uint32_t crc_upd(uint32_t c, const uint8_t *p, size_t n)
{
    if (!crc_tab[1]) for (uint32_t i = 0; i < 256; i++) { uint32_t v = i; for (int k = 0; k < 8; k++) v = v & 1 ? 0xEDB88320u ^ (v >> 1) : v >> 1; crc_tab[i] = v; }
    while (n--) c = crc_tab[(c ^ *p++) & 255] ^ (c >> 8);
    return c;
}
static void le16(uint8_t *p, unsigned v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void le32(uint8_t *p, uint32_t v) { le16(p, v & 0xFFFF); le16(p + 2, v >> 16); }

typedef struct { char name[300]; uint32_t crc, size, off; } Ent;

int krp_write(const char *out, const char *manifest, const char *const *files, const char *const *names, int n,
              krp_progress cb, void *ud, char *err, int errn)
{
    int ne = 0; unsigned long long total = strlen(manifest), done = 0;
    if (n < 0 || n > 65000) { snprintf(err, errn, "too many files"); return 1; }
    Ent *e = (Ent *)calloc((size_t)n + 1, sizeof *e); if (!e) { snprintf(err, errn, "out of memory"); return 1; }
    for (int i = 0; i < n; i++) {                                   /* sizes first, for the progress bar */
        FILE *f = u8open(files[i], "rb"); if (!f) { snprintf(err, errn, "cannot open %s", files[i]); free(e); return 1; }
        fseek64(f, 0, SEEK_END); long long s = ftell64(f); fclose(f);
        if (s < 0 || s >= 0xFFFFFFFFLL) { snprintf(err, errn, "%s: too large for a pack", files[i]); free(e); return 1; }
        total += (unsigned long long)s;
    }
    char tmp[1100]; snprintf(tmp, sizeof tmp, "%s.part", out);
    FILE *z = u8open(tmp, "wb"); if (!z) { snprintf(err, errn, "cannot write %s", tmp); free(e); return 1; }
    uint8_t *buf = (uint8_t *)malloc(1 << 20); int rc = 1;
    if (!buf) { snprintf(err, errn, "out of memory"); goto end; }
    for (int i = -1; i < n; i++) {                                  /* -1 = manifest.ini */
        Ent *t = &e[ne++]; memset(t, 0, sizeof *t);
        snprintf(t->name, sizeof t->name, "%s", i < 0 ? "manifest.ini" : names[i]);
        long long off = ftell64(z); if (off >= 0xFFFFFFFFLL) { snprintf(err, errn, "pack too large"); goto end; }
        t->off = (uint32_t)off;
        size_t nl = strlen(t->name); uint8_t h[30]; memset(h, 0, sizeof h);
        le32(h, 0x04034B50u); le16(h + 4, 10); le16(h + 26, (unsigned)nl);
        fwrite(h, 1, 30, z); fwrite(t->name, 1, nl, z);
        uint32_t c = 0xFFFFFFFFu; unsigned long long sz = 0;
        if (i < 0) { size_t m = strlen(manifest); fwrite(manifest, 1, m, z); c = crc_upd(c, (const uint8_t *)manifest, m); sz = m; done += m; }
        else {
            FILE *f = u8open(files[i], "rb"); if (!f) { snprintf(err, errn, "cannot open %s", files[i]); goto end; }
            size_t r;
            while ((r = fread(buf, 1, 1 << 20, f)) > 0) {
                if (fwrite(buf, 1, r, z) != r) { fclose(f); snprintf(err, errn, "write error (disk full?)"); goto end; }
                c = crc_upd(c, buf, r); sz += r; done += r; if (cb) cb(ud, done, total);
            }
            fclose(f);
        }
        t->crc = ~c; t->size = (uint32_t)sz;
        long long end_ = ftell64(z);                                /* patch CRC and sizes into the local header */
        uint8_t p[12]; le32(p, t->crc); le32(p + 4, t->size); le32(p + 8, t->size);
        fseek64(z, (long long)t->off + 14, SEEK_SET); fwrite(p, 1, 12, z); fseek64(z, end_, SEEK_SET);
    }
    long long cd = ftell64(z); uint32_t cdsize = 0;
    for (int i = 0; i < ne; i++) {                                  /* central directory */
        size_t nl = strlen(e[i].name); uint8_t h[46]; memset(h, 0, sizeof h);
        le32(h, 0x02014B50u); le16(h + 4, 20); le16(h + 6, 10);
        le32(h + 16, e[i].crc); le32(h + 20, e[i].size); le32(h + 24, e[i].size); le16(h + 28, (unsigned)nl);
        le32(h + 42, e[i].off);
        fwrite(h, 1, 46, z); fwrite(e[i].name, 1, nl, z); cdsize += 46 + (uint32_t)nl;
    }
    { uint8_t h[22]; memset(h, 0, sizeof h);
      le32(h, 0x06054B50u); le16(h + 8, (unsigned)ne); le16(h + 10, (unsigned)ne); le32(h + 12, cdsize); le32(h + 16, (uint32_t)cd);
      fwrite(h, 1, 22, z); }
    rc = ferror(z) ? (snprintf(err, errn, "write error"), 1) : 0;
end:
    free(buf); free(e);
    if (fclose(z) != 0 && !rc) { snprintf(err, errn, "write error"); rc = 1; }
    if (rc) { remove(tmp); return rc; }
#ifdef _WIN32
    { wchar_t a[1100], b[1100]; MultiByteToWideChar(CP_UTF8, 0, tmp, -1, a, 1100); MultiByteToWideChar(CP_UTF8, 0, out, -1, b, 1100);
      if (!MoveFileExW(a, b, MOVEFILE_REPLACE_EXISTING)) { snprintf(err, errn, "cannot rename to %s", out); return 1; } }
#else
    if (rename(tmp, out)) { snprintf(err, errn, "cannot rename to %s", out); return 1; }
#endif
    return 0;
}
