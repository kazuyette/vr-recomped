# Android

The Android version is a module (`librd_virtuaracing.so`, arm64) for **RecompDroid**, the author's Android host for
native recompilations (one app, game modules installed from `.rdpack` files). The module source is
`src/port/main_android.c`; it uses the same machine and the OpenGL ES renderer (`pc/vr_gles.c`).

The module holds **no code of the game** (1.4.4). The Windows launcher's "Generate the Android version" writes a pack
(`.rdpack`, a plain stored zip with a `manifest.ini`, see `kit/launcher/kit_rdpack.h`) with the module, a thumbnail,
your `vr.zip` as is, and the program the launcher translated from it (`gen_all_pc.c`, `tgp_prog.h`). RecompDroid
unpacks it next to the module, which compiles that program in memory with libtcc (TinyCC, arm64) at every start, as
the PC programs do. The Windows release archive ships the module (`Android\librd_virtuaracing.so`).

Building the module needs the Android NDK and RecompDroid's sources (its `app/src/main/cpp/modules/virtuaracing/`
holds a copy of `android/CMakeLists.txt`) or just the module ABI header (`android/rd_module.h`):
```sh
sh tools/tcc_android.sh /path/to/ndk            # libtcc for Android arm64 -> android/tcc-arm64/
cd /path/to/recompdroid && ./gradlew assembleRelease -PvrDir=/path/to/vr-recomp
```
`package.sh` also builds it on its own (CMake + NDK, no RecompDroid needed) when it finds the NDK.
Checked: the program compiled by libtcc for arm64 gives the same pictures as the PC build (reference race, under
qemu-aarch64).

Features on Android: touch controls, gamepads, tilt steering, the PC's display options (60 fps, anti-aliasing,
ray tracing), the cabinet settings, link play over Wi-Fi (phone ↔ phone, phone ↔ PC), Wi-Fi Direct between two
phones, and RecompDroid's Gameshare (up to 8 cabinets).
