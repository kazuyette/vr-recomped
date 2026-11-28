/*
 * rd_module.h - RecompDroid module ABI.
 *
 * Every recompiled game is built as an Android shared library named
 * librd_<id>.so and exports a single symbol, rd_get_module(). The host app
 * (librecompdroid_host.so) scans its native library directory for librd_*.so,
 * probes each module for its info, and loads the one the user picks.
 *
 * Threads:
 *   - init / frame / pause / shutdown run on the host render thread, with an
 *     OpenGL ES 3 context current (draw directly if RD_FLAG_GL is set, or hand
 *     a software framebuffer to host->present_rgba otherwise).
 *   - audio runs on the AAudio callback thread. Keep it lock-free and fast.
 *
 * Bump RD_ABI_VERSION on any incompatible change to the structs below.
 */
#ifndef RD_MODULE_H
#define RD_MODULE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RD_ABI_VERSION 2u   /* 2: settings (module spec + host values) */

#if defined(__GNUC__)
#define RD_EXPORT __attribute__((visibility("default")))
#else
#define RD_EXPORT
#endif

/* Log levels for rd_host_api.log */
enum { RD_LOG_DEBUG = 3, RD_LOG_INFO = 4, RD_LOG_WARN = 5, RD_LOG_ERROR = 6 };

/* Digital inputs (bitmask in rd_input.buttons) */
enum {
    RD_BTN_UP      = 1u << 0,
    RD_BTN_DOWN    = 1u << 1,
    RD_BTN_LEFT    = 1u << 2,
    RD_BTN_RIGHT   = 1u << 3,
    RD_BTN_A       = 1u << 4,
    RD_BTN_B       = 1u << 5,
    RD_BTN_X       = 1u << 6,
    RD_BTN_Y       = 1u << 7,
    RD_BTN_L       = 1u << 8,
    RD_BTN_R       = 1u << 9,
    RD_BTN_START   = 1u << 10,
    RD_BTN_COIN    = 1u << 11,
    RD_BTN_SERVICE = 1u << 12,
    RD_BTN_TEST    = 1u << 13
};

/* Analog inputs (rd_input.axis[]) */
enum {
    RD_AXIS_STEER = 0, /* -1 (left) .. +1 (right) */
    RD_AXIS_ACCEL = 1, /*  0 .. 1 */
    RD_AXIS_BRAKE = 2, /*  0 .. 1 */
    RD_AXIS_AUX   = 3, /* -1 .. +1, module-defined */
    RD_AXIS_COUNT = 4
};

typedef struct rd_input {
    uint32_t buttons;
    float    axis[RD_AXIS_COUNT];
} rd_input;

/* rd_module_info.flags */
enum {
    RD_FLAG_GL   = 1u << 0, /* module draws with GLES itself; host only sets the viewport */
    RD_FLAG_DPAD = 1u << 1, /* digital-stick game (shoot'em up...): the touch controls show an 8-way pad, not steering.
                                Additive: hosts that do not know it ignore it, so the ABI stays 2. */
    RD_FLAG_ROTATE = 1u << 2, /* the game follows the phone's orientation (portrait too, e.g. a vertical shoot'em up);
                                 the touch controls keep one layout per orientation. Additive like RD_FLAG_DPAD. */
    RD_FLAG_FILL = 1u << 3, /* RD_FLAG_GL module that lays its picture out on the whole surface itself (frame() gets
                               a viewport covering the surface instead of a letterbox at the module's aspect). */
    RD_FLAG_POINTER = 1u << 5, /* light-gun / pointer game: the host passes touches to the optional rd_pointer export
                                  below (a finger on the picture aims and fires). Additive, ABI 2. */
    RD_FLAG_LINK = 1u << 4  /* link play driven by the host settings rd.link* below: RecompDroid offers the game for
                               Gameshare (0.12.0: phone A hosts, phone B joins and gets the pack). Modules that only
                               declare a "net/..." setting are taken as link-capable too. Additive, ABI 2. */
};

typedef struct rd_module_info {
    uint32_t    abi;          /* must be RD_ABI_VERSION */
    const char *id;           /* short stable id, e.g. "scudrace" (save dir name) */
    const char *name;         /* display name, e.g. "Scud Race" */
    const char *system;       /* original hardware, e.g. "Sega Model 3" */
    const char *version;      /* module version, MAJ.MIN.PAT */
    const char *image_hint;   /* expected game image, e.g. "scud.zip"; NULL if none needed */
    int         native_w;     /* native framebuffer size */
    int         native_h;
    float       aspect;       /* display aspect ratio (e.g. 4.0f/3.0f) */
    float       refresh_hz;   /* emulated frame rate, e.g. 57.524f */
    int         audio_rate;   /* stereo s16 sample rate, 0 = no audio */
    uint32_t    flags;        /* RD_FLAG_* */
    /* Settings shown by the app for this game, one per line (NULL = none):
     *   key|default|English label|French label|English choices|French choices
     * choices: "Label=value,Label=value". Example:
     *   "video/crt|1|CRT filter|Filtre CRT|Off=0,Light=1,Medium=2,Strong=3|Aucun=0,Léger=1,Moyen=2,Fort=3\n"
     * Tabs: "#tab|prefix|English|French" groups the keys "prefix/..." (e.g. "#tab|game|Game|Jeu"). */
    const char *settings;
} rd_module_info;

typedef struct rd_host_api {
    uint32_t    abi;
    /* Logging (goes to logcat, tag "RecompDroid/<id>") */
    void      (*log)(int level, const char *fmt, ...);
    /* Software path: upload an RGBA8888 frame; shown until the next call. */
    void      (*present_rgba)(const void *pixels, int w, int h, int stride_bytes);
    const char *data_dir;     /* private writable dir for this module (saves, NVRAM, EEPROM) */
    const char *game_path;    /* user-picked image as "/proc/self/fd/N", or NULL. Files outside the app cannot be
                                 reopened by that name (scoped storage): if fopen fails, dup(N) and read the
                                 descriptor from offset 0 (it may not be seekable for cloud files). */
    const char *host_version; /* RecompDroid version string */
    const char *settings;     /* values chosen in the app, "key=value" lines (keys of rd_module_info.settings),
                                 plus the host settings below */
} rd_host_api;

/* Host settings (in host->settings, not declared by the module; additive, the ABI stays 2):
 *   rd.link=direct     the phone is in a Wi-Fi Direct group with another phone (RecompDroid 0.10.0, "link play
 *                      without a network"); absent otherwise
 *   rd.link.owner=1|0  1: this phone hosts the group (cabinet 1 / master); 0: it joined (cabinet 2 / slave)
 *   rd.link.peer=IP    the group owner's address (Android: 192.168.49.1): the slave connects there directly, LAN
 *                      broadcasts do not reliably leave by the Wi-Fi Direct interface
 *   rd.link.id=N       Gameshare (0.13.0): this cabinet's number in the ring, 1 = master (the host phone), 2.. = guests
 *   rd.link.count=N    Gameshare: cabinets in the ring
 *   rd.link.next=IP    Gameshare: the next cabinet of the ring (the last guest's next is the master)
 * A module with link play should take its role and address from these keys when rd.link is present (rd.link.id /
 * next when given, else owner / peer: two phones), set RD_FLAG_LINK, and put "#link|<max cabinets>" in its spec.
 * Model 3 ports: decomp\_kit\model3\port\m3_android_link.h does it. */

#include <stdlib.h>
#include <string.h>
/* Value of a setting from host->settings, or def when not set. */
static inline int rd_setting_int(const rd_host_api *h, const char *key, int def)
{
    size_t n = strlen(key);
    for (const char *p = h && h->settings ? h->settings : ""; *p; ) {
        if (strncmp(p, key, n) == 0 && p[n] == '=') return atoi(p + n + 1);
        p = strchr(p, '\n'); if (!p) break; p++;
    }
    return def;
}

/* Text value of a setting (copied into buf, at most n-1 chars), or def when not set. */
static inline const char *rd_setting_str(const rd_host_api *h, const char *key, const char *def, char *buf, size_t n)
{
    size_t k = strlen(key);
    for (const char *p = h && h->settings ? h->settings : ""; *p; ) {
        if (strncmp(p, key, k) == 0 && p[k] == '=') {
            const char *v = p + k + 1, *e = strchr(v, '\n'); size_t l = e ? (size_t)(e - v) : strlen(v);
            if (l >= n) l = n - 1;
            memcpy(buf, v, l); buf[l] = 0; return buf;
        }
        p = strchr(p, '\n'); if (!p) break; p++;
    }
    return def;
}

typedef struct rd_module {
    const rd_module_info *info;
    int  (*init)(const rd_host_api *host);      /* return 0 on success */
    void (*frame)(const rd_input *in);          /* one emulated frame */
    void (*audio)(int16_t *out, int frames);    /* fill frames*2 interleaved samples; may be NULL */
    void (*pause)(int paused);                  /* may be NULL */
    void (*shutdown)(void);
} rd_module;

typedef const rd_module *(*rd_get_module_fn)(void);
#define RD_ENTRY_SYMBOL "rd_get_module"

/* Optional export (no ABI change: looked up with dlsym): a setting changed from the in-game menu while the game runs.
 *   RD_EXPORT int rd_setting_changed(const char *key, const char *value);
 * Called on the app's UI thread: store the value and apply it on the render thread. Return 1 if it takes effect now,
 * 0 if it needs the next launch (the app then says so). Missing export = every change waits for the next launch. */
typedef int (*rd_setting_changed_fn)(const char *key, const char *value);
#define RD_SETTING_SYMBOL "rd_setting_changed"

/* Optional export (no ABI change: looked up with dlsym, RecompDroid 0.14.0+): touch as a pointer / light gun.
 *   RD_EXPORT void rd_pointer(int id, float x, float y, int down);
 * id = finger (0 = first), x / y = position on the game surface, 0..1 from the top-left corner (the module maps it
 * to its own picture: outside the picture = off screen), down = 1 while the finger touches. Called on the app's UI
 * thread for every move: store the values (atomics) and read them in the game. Touches on the on-screen controls are
 * not passed. Hosts call it only for modules with RD_FLAG_POINTER. */
typedef void (*rd_pointer_fn)(int id, float x, float y, int down);
#define RD_POINTER_SYMBOL "rd_pointer"

#ifdef __cplusplus
}
#endif

#endif /* RD_MODULE_H */
