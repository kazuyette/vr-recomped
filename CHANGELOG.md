# Changelog - Virtua Racing (native PC recompilation)

One entry per version: what was wrong or missing, how it was found, what changes.

## 1.4.4 - 2026-11-28

### The Android module without the game's code
- **Asked by kazuyette:** the Android version under the same rule as the PC releases: nothing of the game in what is
  published.
- **What was wrong.** `librd_virtuaracing.so` contained the translated V60 program and the TGP microprogram.
- **What changes.**
  - The module is built with `VR_JEU_EXTERNE` (`android/CMakeLists.txt`, the copy in RecompDroid's
    `modules/virtuaracing/` too): `pc/vr_jeu.c` and libtcc for Android arm64 (`tools/tcc_android.sh`, the same TinyCC
    commit, built with the NDK and `-fPIC`) instead of `gen_all_pc.c`. The headers are made by `tools/entetes.py`,
    now shared by `construire.sh` and CMake.
  - "Generate the Android version" (`vr_win32.c`) puts the translated program (`gen_all_pc.c`, `tgp_prog.h` from
    `donnees\`, generated again first if the version changed) in the `.rdpack`. RecompDroid unpacks every file of a
    pack next to the module, so no RecompDroid change is needed. A launcher built with the game's code has no such
    files: it says so.
  - `main_android.c`: finds the pack folder from the module's own path (`dladdr`), reads the two files there; a pack
    without them, or made by another version, gives a clear message in the log.
  - `vr_jeu.c`: libtcc compiles with `-fsigned-char` (arm64 chars are unsigned by default; the PC builds and the
    module's own C code use signed chars).
  - `package.sh` builds the module when the NDK is there and puts it in the Windows archive (`Android\`), with a
    thumbnail made from the project's own icon (the animated thumbnail of `release\Android` shows the game: it stays
    private). Windows programs of the archives are now built with llvm-mingw when it is in `~/mingw` (faster code).
  - `tools/sans_jeu.py`: also leaves out geometric progressions (a powers-of-ten table in `vrdasm.exe` matched).
- **Checked.**
  - arm64: a static aarch64 build of the test runner with libtcc arm64, under qemu-aarch64: reference race picture
    identical (MD5 55e5652d...), no missing helper symbol in the translated program.
  - The module's code path on Linux x86-64 (fake RecompDroid host, the module built with `VR_JEU_EXTERNE`, the two
    files next to it): attract mode runs with sound and GPU picture; without the files, the log names what to do.
  - Windows, on kazuyette's PC: the 1.4.4 archive unpacked in a new folder, silent pack test (`essai_rdpack.txt`):
    `Android\Virtua Racing.rdpack` holds manifest, module (1.7 MB), `gen_all_pc.c`, `tgp_prog.h`, thumbnail, vr.zip.
  - `sans_jeu.py` (32-byte blocks of the V60 and TGP programs) finds nothing in either archive, the module included.
- **Not checked.** On a phone. If Android refuses executable memory to the app (it allows it to JIT compilers, so it
  should not), the log says "translated program: ..." at start.

## 1.4.3 - 2026-11-28

### Publishable release: the program translates the player's ROM set at first start
- **Asked by kazuyette:** the launcher published like Senjin Aleste's, the player only gives their vr.zip.
- **What was missing.** 1.4.2 builds a program without the game's code, but it still needed `gen_all_pc.c` and
  `tgp_prog.h`, which only a developer could make (`gen.sh`).
- **What changes.**
  - `tools/genvr.py`: the whole generation in one script (ROM check, disassembly, translation, TGP decoding),
    used by `gen.sh` and by the program. Progress lines "@ percent message"; outputs with LF line ends on every
    system; the work folder (disassembly listings) is deleted afterwards.
  - `vrdasm v60runs`: the 1,684 disassembly passes in one process (on Windows, 1,684 process starts would cost
    more than the whole translation).
  - `pc/vr_gen.c` (with `JEU=tcc`): when `donnees/gen.stamp` is not this version, runs
    `gen/tools/genvr.py` on the chosen ROM set (Windows: `gen/python/python.exe`, the python.org embeddable
    package; Linux: `python3`), reading its progress through a pipe. Windows: a small progress window before
    the launcher or the game (`vr_win32.c`); Linux: a progress screen (`vr_sdl.c`). No ROM set yet: nothing
    happens and the launcher asks for one, as before.
  - `package.sh`: builds the release archives without any ROM set: TinyCC (pinned commit) for both systems,
    vrdasm, the embedded Python (SHA-256 checked, OpenSSL, sqlite and network modules left out), the programs
    with `JEU=tcc` (Linux: zig, glibc 2.31 target), `gen/` (`tools/paquet_gen.sh`), README, licences (TinyCC LGPL-2.1,
    Python PSF). `tools/sans_jeu.py` refuses ROM images, generated sources and listings, and with `VR_ZIP` searches
    every file for 32-byte blocks of the V60 and TGP programs (text, regular progressions and standard CRC tables
    left out: a hex digit table, a counter table in `unicodedata.pyd` and the CRC-16 table in `python312.dll` matched
    with 16-byte blocks).
- **Checked.**
  - Linux: generation in 2.8 s, `gen_all_pc.c` / `tgp_prog.h` byte-identical to `gen.sh`'s (MD5 6e586e1c...,
    5114a26a...), reference race picture identical (55e5652d...); the Linux archive, unpacked with vr.zip next to
    it, shows its progress screen then the attract mode (virtual display).
  - Windows, on kazuyette's PC: test program (`pc\essai_tcc\`): generation in 6.5 s with the embedded Python, same
    files, same race picture; the Windows archive unpacked in a new folder with only `romset` set: the launcher
    generated the program, compiled it and showed its settings pages.
  - Archives: Windows 9.8 MB, Linux 2.4 MB; `sans_jeu.py` finds no block of the game's programs in them.
- **Not yet.** The Android module still contains the game's code.

## 1.4.2 - 2026-11-28

### An executable without the game's code (build option `JEU=tcc`)
- **Asked by kazuyette:** publish the launcher like Senjin Aleste's tools, with nothing from SEGA in it.
- **What was wrong.** `vr.exe` (and `launcher.exe`, the same program) contains the V60 program translated to C
  (`gen_all_pc.c`) and the decoded TGP microprogram (`tgp_prog.h`): both are derived from SEGA's code, so no build
  could be published.
- **What changes.** `JEU=tcc TCC=<libtcc folder> sh construire.sh windows|linux|essai` builds an executable without
  them. `pc/vr_jeu.c` reads `gen_all_pc.c` and `tgp_prog.h` from `donnees/` (or the ROM set's memory hook) at start
  and compiles them in memory with libtcc (TinyCC, LGPL, linked statically; the whole source is public, so it can be
  relinked). The two sides meet through a fixed table: 28 runtime symbols given to libtcc (memory, flags, I/O,
  helpers, the hook pointer, memcpy/roundf...) and 5 entry points taken back (`fn_FE0000`, `fn_FF8450_orig`,
  `fn_FF84A2`, `v60_call_indirect`, and an accessor for the TGP microprogram, compiled in the same unit). The headers
  the translated C includes (`v60hal.h`, `pclog.h`, `tgp.h`) are built into the executable as text, and declare what
  they need themselves under `VR_JEU_TCC`: no header folder, no system header, no `libtcc1`. On Windows the
  executable's data is reached through `__declspec(dllimport)` (`VR_IMPORT`), as TinyCC's PE target requires.
  `pcgen.py`: under `VR_JEU_TCC` the hook pointer `v60_crochet_FF8450` is `extern` (owned by the runtime).
  Without `JEU=tcc` the build is unchanged.
- **Checked.** Reference race (`entrees_essai.txt`, 3200 frames, picture of frame 3100): the same picture (MD5
  55e5652d...) from the usual gcc build, the Linux `JEU=tcc` build and the Windows `JEU=tcc` test executable on
  kazuyette's PC. Compiling the 7 MB of C takes 0.3 s. Time per frame without rendering: 0.26 ms (gcc) / 0.33 ms (tcc) on
  Linux, 0.40 ms on Windows (budget 17.4 ms). Windows `vr.exe`: 2.8 MB (mingw-w64 gcc) instead of 6.9 MB for the release build; none of the
  program's 16-byte blocks are found in the executable. The first Windows run failed with "symbol 'MEM' is missing
  __declspec(dllimport)": fixed by `VR_IMPORT`.
- **Not yet.** The player still needs `gen_all_pc.c` and `tgp_prog.h` in `donnees/`: generating them on the player's
  machine from vr.zip at first start is the next step. The release builds stay as before until then.

## 1.4.1 - 2026-11-27

### Reproducible build from the ROM set; public repository
- **Asked by kazuyette:** prepare a GitHub publication on the model of Senjin Aleste (no game data, one-step build).
- **What was missing.** The recompiled program (`recomp/gen_all_pc.c`) and the TGP microprogram (`tgp/tgp_prog.h`)
  came out of research tools with hard-coded paths, MAME's `unidasm.exe` and listings made by hand over months.
- **What changes.** `tools/dasm/vrdasm`: MAME's V60 and MB86233 disassemblers (`v60d.cpp`, `mb86233d.cpp`, current
  MAME, unchanged) built standalone with a small stand-in for MAME's interfaces. `tools/romcheck.py` checks the ROM
  set (SHA-1 of epr-14878a, epr-14879a, 315-5573) and extracts the two programs. The public repository's `gen.sh`
  disassembles (one linear pass + 1,684 passes from the block starts found by the research, addresses and lengths
  only), runs the translator and the TGP decoder. `construire.sh`: `REL`, `O`, `WINCC` / `WINCXX` / `WINDRES` and a
  `kit/` folder next to `pc/` can be given (public repository, mingw-w64 gcc).
- **Checked.** From vr.zip alone, in a fresh copy of the repository: `gen_all_pc.c` and `tgp_prog.h` byte-identical to
  the project's (MD5 43d76e59..., 5114a26a...), in 6 seconds. Linux build runs; Windows build with mingw-w64 gcc
  (instead of llvm-mingw) runs on kazuyette's PC (test mode, RTX 3050).
- **Found on the way.** The `unidasm.exe` used for the research names four decrement-and-branch opcodes wrongly
  (dbne / dbge / dbgt / dbe instead of dbnv / dble / dblt / dbv, 111 sites; current MAME fixed its table, which
  matches its V60 core). None of them is in a translated function: the generated C is the same either way.

## 1.4.0 - 2026-11-27

### Native Linux version
- **Asked by kazuyette:** the launcher and the game on Linux, natively (not through Wine).
- **What changes.** New front end `pc/vr_sdl.c` (SDL2 + OpenGL ES 3), built by `construire.sh sdl` into
  `release/Linux/vr`. Same machine, sound board, link board and settings file as Windows; the picture is drawn by
  `vr_gles.c` (the Android renderer: anti-aliasing, smooth lighting, 60 fps in-between pictures, ray tracing with
  ES 3.1).
  - The launcher is an in-game settings menu (O key, controller Guide or Back + Start), with the Windows pages
    (game / cabinet, graphics, sound and controls, network) plus "System" (ROM set, restart, quit). Text is drawn
    with an embedded font (`pc/vr_police.h`, DejaVu Sans, made by `tools/make_font.py`); translations come from
    `launcher.ini` after the system language (`LANG`).
  - ROM set: MAME's vr.zip, given on the command line, dropped on the window, chosen in the menu (zenity or
    kdialog when installed) or next to the program. Data folder: `donnees/` next to the program, else
    `$XDG_DATA_HOME/virtuaracing`.
  - Controls: keyboard as on Windows; SDL game controllers (stick, triggers, A/B gears, X/Y/LB/RB views, Start,
    Back = coin) with rumble; other joysticks as a wheel (axis 0, pedal axes and gear buttons set in the menu,
    pedals measured from their rest position) with SDL haptic force feedback (spring, constant force, sine, the
    Windows mapping of the drive board orders).
  - Portable build: zig (`x86_64-linux-gnu.2.31`), needs glibc 2.29+ and the system's SDL2, libGLESv2 and libEGL
    (any desktop distribution, SteamOS).
- **Checked (cloud, Xvfb + Mesa llvmpipe):** boot from vr.zip, attract in 4:3 / 16:9, menu pages in French,
  settings saved, game resumes after the menu, "no ROM set" screen; the zig build runs the same.
  **Not checked:** a real Linux PC or Steam Deck, sound on a real device, controllers, wheels and force feedback.
  Not on Linux yet: joining a phone's Gameshare session (Windows launcher only), the desktop shortcuts button.

## 1.3.8 - 2026-11-27

### Ring mode (3 cabinets and more): frames in flight
- **What was wrong.** First race with three cabinets (two phones and a PC, kazuyette): jerky almost from the start.
- **Why.** In ring mode the master waited, every frame, for its sync (0xFC) to come back around the whole ring, and
  each cabinet drained every pending sync at once: a frame lasted at least one ring round trip, more than 16.7 ms
  over Wi-Fi with three hops.
- **What changes.** The master keeps up to max(link buffer, cabinets + 3) frames in flight, still reads (and passes
  on) what arrives every frame, and waits only beyond that; every cabinet takes one sync per frame (the next ones
  wait in the socket: a buffer against Wi-Fi hiccups). Same messages as before (MAME's ring).
- **Checked.** `vr_tete`, 3 cabinets, simulated delay per hop (`VRRETARD`): 10 +/- 4 ms: 32.6 -> 6.8 ms per frame
  (real time: 16.7); 15 +/- 40 ms: 22.7 ms with 5 frames in flight, 14.5 with 8. Linked all along, no frame missed.
  `VRAVANCE` sets the frames in flight of the runner.

## 1.3.7 - 2026-11-27

### Link play over Wi-Fi: a deeper buffer
- **What was wrong.** Phone + PC in simple mode (1.3.6): still jerky now and then (smooth ~10 s, then jerky; kazuyette).
- **Why (likely).** The master keeps 2 frames in flight (~35 ms): Wi-Fi latency spikes are often longer (power
  saving, background scans), and then both cabinets wait.
- **What changes.** `vr_reseau_avance`: master frames in flight in simple mode (2 = 1.2.x). Android: setting "Link
  buffer" (`net/buffer`, Network tab, 2 / 3 / 4 / 6 / 8, default 4 = ~70 ms), sent by a Gameshare host to its guests;
  only the master's value counts. The PC keeps 2 (it is the slave in a phone's session).

## 1.3.6 - 2026-11-27

### Gameshare with two cabinets: the simple mode again
- **What was wrong.** First race phone + PC through Gameshare (kazuyette): smooth for about 30 s, then jerky.
- **Why.** 1.3.4 put every Gameshare session in MAME's ring mode, which runs in strict lockstep (each cabinet waits
  for the ring's sync every frame), so any Wi-Fi hiccup stalls the game; the simple mode built for two cabinets
  (1.2.x) keeps two frames in flight and absorbs it.
- **What changes.** A two-cabinet session (`rd.link.count=2` on Android, `-gameshare <next> 2` on PC) uses the simple
  mode: the host phone is the master, the guest connects to it. Three cabinets and more still use the ring (strict
  lockstep: may stutter on Wi-Fi).

## 1.3.5 - 2026-11-27

### PC: join a link game hosted by a phone (RecompDroid Gameshare)
- **What was missing.** A PC could not take part in a phone's Gameshare session (phones, phones and a PC).
- **What changes.** Launcher: "Join a phone game (Gameshare)" lists the Virtua Racing sessions open on the local
  network (`pc/vr_gameshare.c`: the RecompDroid discovery and join protocol, winsock or BSD sockets), joins one
  (same version needed: the PC never takes the phone's pack), waits in the phone's lobby, then starts the game with
  `-gameshare <next cabinet>`: ring mode, port 15112, this PC a slave, for this game only (its own link role comes
  back when the game ends). The host's game settings sent with the start are not applied on PC yet. Windows may ask
  to let vr.exe accept connections (the ring's previous cabinet connects to it).
- **Checked.** Linux runner (`vr_tete`, `VRGS=1`, the same code) against a stand-in RecompDroid host (Python): joined
  as cabinet 2 of 3 and linked in a ring with two other runners ("borne 2 sur 3"). The Windows dialog: build only.
  Phones are at 1.3.5 too (module rebuilt, same code as 1.3.4).

## 1.3.4 - 2026-11-27

### Android: link play for up to 8 phones (RecompDroid Gameshare)
- **What was missing.** The Android module linked two cabinets only (simple mode, one connection), while the
  original links up to 8.
- **What changes.** With RecompDroid 0.13.0's ring settings (`rd.link.id`, `rd.link.next`) the module uses the
  board's ring mode (MAME's `m1comm` ring, `vr_reseau_mode = 1`): it listens on port 15112 and sends to the next
  cabinet; cabinet 1 is the master. It declares `RD_FLAG_LINK` and `#link|8`. Two phones paired with ⇄ only (no
  ring settings) keep the simple mode.
- **Found on the way.** `vr_tete`'s `VRLIEN` wrote the link ID into an empty settings image (it did not read the
  EEPROM copy first), so the game reset its settings and never enabled the board: the runner now reads it first,
  as the Android module does.
- **Checked.** `vr_tete` on Linux, ring mode: 3 cabinets ("borne 1/2/3 sur 3") and 8 cabinets ("borne 1..8 sur 8")
  linked for the whole 2500-frame runs, no frame missed. Phones: not yet.

## 1.3.3 - 2026-11-26

### Android: link play between two phones without a Wi-Fi network
- **What was missing.** Link play on Android needed both devices on the same
  Wi-Fi network (box or hotspot).
- **What changes.** RecompDroid 0.10.0 makes a Wi-Fi Direct group between two
  phones (gallery, ⇄ button) and passes `rd.link=direct`, `rd.link.owner` and
  `rd.link.peer` to the game. The module (`src/port/main_android.c`) then
  ignores its "Link play" setting: the hosting phone is cabinet 1 (master), the
  other one cabinet 2 (slave) and connects to the host's address directly
  instead of looking for it by broadcast.
- **Checked.** Two module instances on Linux with these settings (127.0.0.1):
  linked at frame ~235, cabinet 1/2 and 2/2. Wi-Fi Direct on real phones: not
  yet.

## 1.3.2 - 2026-11-25

### TGP TEST: "UNABLE TO STOP !!"
- **What was wrong.** The TGP TEST of the test mode always printed "UNABLE TO
  STOP !!" above the four "GOOD GOOD" lines. MAME prints the same.
- **How it was found.** The test (FC6F90) writes 0 to 680002 (display list
  processing off), then waits up to 150 frames for 0xF in both 680004 and
  680006; otherwise it prints the message. It then writes 1F to 680002 and
  prints GOOD for each of bits 0-3 of 680004 / 680006 that is 0 (IC 57, 58,
  60, 66 of the video board). Neither MAME nor our model answered at 680004 /
  680006 (always 0). Base register r20 = 0x600000, measured in MAME with a
  memory tap at that PC.
- **What changes.** `vr_machine.c` answers 680004 / 680006: 0xF while the
  low 5 bits of 680002 are 0 (stopped), 0 otherwise (running). The test now
  passes without the message; leaving it restarts the game normally. Only the
  test reads these registers: the race of the reference script gives the same
  pictures, bit for bit. The meaning of the bits is taken from what the test
  code expects, not from a hardware document.

## 1.3.1 - 2026-11-25

### Send the Android version to the phone
- **What was missing.** After "Generate the Android version" the .rdpack still had to be copied to the phone by hand.
- **What changes.** The launcher now offers to send it at once over the local network: RecompDroid 0.9.0 "Add a game >
  Receive from the PC", accepted on the phone, installed as it arrives. The kit's `kit_rdsend.c`
  (`krs_send_dialog`: progress window with Cancel, English / French after the system language) does the work; "No"
  keeps the old behaviour (Explorer opens on the file).

## 1.3.0 - 2026-11-25

### In-between pictures (60 frames per second)
- **What was missing.** The game builds a display list every other frame:
  the 3D moves at 30 frames per second on a 57.5 Hz screen (measured long
  ago, see the project doc `trois-secondes`), while the tiles (sky, HUD) move
  at 57.5 Hz.
- **How it was found.** The display list does not hold polygons but objects:
  a matrix (command 0xB, camera space) followed by a model of the polygon ROM.
  Measured on 100 consecutive lists of a race: 33 to 48 matrices per list,
  always the same order, and matching each matrix to the closest one of the
  same model in the previous list never disagrees with that order
  (3,301 matches, 0 differences).
- **What changes.** `vr_rendu.c` keeps the last lists and the tiles of the
  last frames (`vr_interp_noter`). `vr_rendu_gpu_interp(T)` draws the scene
  at time T: each matrix is blended with its match in the previous list
  (linear, then re-orthonormalised; rotations over ~50 degrees, such as
  fast-spinning wheels, keep the newest one). Light direction, zoom and
  viewport offsets are blended too. Clipping, culling, lighting and sorting
  are redone on the blended scene, so the picture stays right. The tiles are
  served with the same delay, so sky, HUD and 3D stay aligned.
  - Checked: at whole frames the picture is bit-identical to the original
    renderer; between them the difference to both neighbours varies
    monotonically; the camera change (view buttons) is a smooth slide.
  - New "Smoothness" setting (Graphics tab), on by default:
    original (30 fps), interpolated (60 fps, one frame of delay, 17 ms), or
    screen refresh rate (vsync, two frames of delay; for 120/144 Hz screens).
  - Android module: "Smoothness" setting (original / 60 fps).

### Kit conventions
- Version from `VERSION` through `_kit/version/gen_version.py`
  (`version.h`, `version.rc`); the exe no longer says "1.0".
- `project.ini`, `CHANGELOG.md`, `CLAUDE.md`, `projet\` (Ghidra) and
  `release\` (vr.exe, launcher.exe, launcher.ini, Android\).
- The launcher (vr.exe started as `launcher.exe`) is titled
  "Virtua Racing - Launcher - version X.Y.Z+bN" and follows the Windows UI
  language: the interface is written in English, `launcher.ini` holds the
  French translation (`[lang.fr]`).
- The ROM set is read in place: MAME's `vr.zip`, chosen in the launcher
  (Browse, or drag and drop on its window) or put next to vr.exe. The files
  extracted in `donnees\` still work.
- "Generate the Android version" button: writes `release\Android\Virtua
  Racing.rdpack` (module + thumbnail + vr.zip as is), the one file to copy to
  the phone (`launcher.ini` `[android]`).

## 1.2.0 - 2026-11-24
- Android (RecompDroid module): link play over Wi-Fi, phone to phone or phone
  to PC (Network tab of the game's settings), link state in the performance
  line.
- PC: the window title showed garbled characters while linking (UTF-8 text in
  a Latin-1 source).

## 1.1.0 - 2026-11-23
- Android version as a RecompDroid module (`librd_virtuaracing.so`, GLES 3
  renderer, settings tabs, the ROM set read in place).

## 1.0 - 2026-09-27
- First native PC version: V60 code recompiled, TGP, sound board, GPU
  renderer, launcher, force feedback wheel, link play (two PCs).
