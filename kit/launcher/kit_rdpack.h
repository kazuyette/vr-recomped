/* kit_rdpack.h - writes a RecompDroid game pack (.rdpack): the single file copied to the phone and opened in
 * RecompDroid ("Add a game"). Stored zip (no compression): manifest.ini + module + thumbnail + game image as is.
 * Portable C (testable on Linux); paths in UTF-8 on Windows (converted to wide), plain elsewhere. */
#ifndef KIT_RDPACK_H
#define KIT_RDPACK_H
typedef void (*krp_progress)(void *ud, unsigned long long done, unsigned long long total);
/* manifest: full text of manifest.ini. files[i] = path on disk, names[i] = name inside the pack (may contain '/' for folders).
 * Returns 0 = OK; otherwise a message in err. Files and the pack must stay under 4 GB (plain zip). */
int krp_write(const char *out, const char *manifest, const char *const *files, const char *const *names, int n,
              krp_progress cb, void *ud, char *err, int errn);
#endif
