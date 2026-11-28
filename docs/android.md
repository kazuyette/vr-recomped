# Android

The Android version is a module (`librd_virtuaracing.so`, arm64) for **RecompDroid**, the author's Android host for
native recompilations (one app, game modules installed from `.rdpack` files). The module source is
`src/port/main_android.c`; it uses the same machine and the OpenGL ES renderer (`pc/vr_gles.c`).

Building it needs RecompDroid's sources (its `app/src/main/cpp/modules/virtuaracing/` holds a copy of
`android/CMakeLists.txt`) and the module ABI header (`android/rd_module.h`):
```sh
sh gen.sh /path/to/vr.zip                       # generated sources, as for the PC builds
cd /path/to/recompdroid && ./gradlew assembleRelease -PvrDir=/path/to/vr-recomp
```
The module lands in RecompDroid's native build output (`librd_virtuaracing.so`). A pack (`.rdpack`: module +
thumbnail + vr.zip as is) is made by the Windows launcher ("Generate the Android version"); it is a plain stored zip
with a `manifest.ini` (see `kit/launcher/kit_rdpack.h`).

Features on Android: touch controls, gamepads, tilt steering, the PC's display options (60 fps, anti-aliasing,
ray tracing), the cabinet settings, link play over Wi-Fi (phone ↔ phone, phone ↔ PC), Wi-Fi Direct between two
phones, and RecompDroid's Gameshare (up to 8 cabinets).
