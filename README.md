# VR Recomp — Virtua Racing, native

**An unofficial native recompilation of *Virtua Racing* (SEGA Model 1 arcade, 1992) for Linux, Windows and Android.**

The arcade board's NEC V60 program is **statically recompiled into C** and runs as native code. The rest of the Model 1 board (TGP geometry processor, video, I/O board, EEPROM, sound board, link board) is reimplemented around it, and the 3D is drawn on the GPU at your screen's resolution, with modern options on top. No emulator core runs the game's main program: same logic, same timing (57.52 Hz), same sound.

> **Legal notice.** This repository and its release archives contain **no part of the game**: no ROM, no data, no disassembly, no generated code. You need your own copy of the arcade ROM set (MAME's `vr.zip`). The programs translate *your* ROMs on *your* machine.
> *Virtua Racing* and SEGA are trademarks of SEGA Corporation. This project is not affiliated with, endorsed by, or sponsored by SEGA. Do not open issues asking where to get the ROMs.

Version: see [`VERSION`](VERSION) and [`CHANGELOG.md`](CHANGELOG.md).

## Features

**The machine**
- **V60 CPU:** the whole main program translated to C (one C function per V60 function: 1,087 functions, every function the game was ever seen executing among them). Unreached code is kept as stubs and reported if it is ever hit.
- **TGP:** the Fujitsu MB86233 geometry coprocessor runs its own microprogram in an interpreter whose semantics were measured instruction by instruction against MAME.
- **Board model:** memory map, I/O board, interrupts, ROM banking, EEPROM settings (with the game's checksum) and battery-backed RAM, validated against MAME. The arcade test mode works, including the TGP test.
- **Sound board:** 68000 (Musashi), YM3438 (ymfm) and two MultiPCM chips. 48 kHz output; the sound clock drives the frame timing.
- **Link board:** up to 8 cabinets over TCP/IP (the board's ring, compatible with MAME's `-comm_*` options), and a zero-configuration two-cabinet mode on a LAN (the slave finds the master by itself).

**Graphics**
- GPU renderer (OpenGL 3.3 on Windows, OpenGL ES 3 on Linux and Android) at native resolution. It keeps the board's lighting ramps, so colours match the hardware.
- **60 frames per second:** the game draws its 3D at 30 Hz; in-between pictures are made by blending each object's matrix with the previous frame's (the display list is made of objects, so the scene is re-clipped, re-lit and re-sorted exactly). Whole frames stay bit-identical to the original renderer. Optional "screen refresh rate" mode for 120/144 Hz monitors.
- Multisample anti-aliasing, optional smooth shading, smoothed or original dithered transparency, 16:9 (follows the game's MONITOR setting), extended draw distance.
- Optional hybrid ray tracing (shadows, ambient occlusion, reflections) with compute shaders (OpenGL 4.3 / GLES 3.1), off by default.
- Software renderer that reproduces the original 496×384 picture.

**Controls**
- Keyboard and gamepads (XInput on Windows, SDL game controllers on Linux) with rumble driven by the game's drive-board commands.
- Force-feedback steering wheels (DirectInput on Windows, SDL haptic on Linux): spring, clutch, road shake and kicks from the original drive-board orders.

**Front ends**
- **Windows:** `vr.exe` and its launcher (the same program started as `launcher.exe`): cabinet settings (as in the test mode), graphics, sound and controls (keys, pad, wheel), network, ROM set, "Generate the Android version". The launcher follows the Windows language (English, French; translations in `launcher.ini`).
- **Linux:** `vr` with an in-game settings menu (the launcher: O key, or the controller's Guide button) with the same pages.
- **Android:** a module for RecompDroid, the author's Android host for native recompilations (see [docs/android.md](docs/android.md)).
- The game is deterministic: every session is recorded (start NVRAM + input log) and the headless runner `vr_tete` replays it exactly.

## Download (Windows, Linux)

The [Releases](../../releases) hold ready-made programs that contain **nothing of the game**:

- **Windows x64:** `VirtuaRacing-<version>-windows-x64.zip`. Extract it to a folder you can write to, put `vr.zip` next to `vr.exe` (or drop it on `launcher.exe`'s window), start `launcher.exe` or `vr.exe`.
- **Android:** the Windows archive holds the RecompDroid module (`Android\librd_virtuaracing.so`, no game code either). The launcher's "Generate the Android version" packs it with your `vr.zip` and the program translated from it (see [docs/android.md](docs/android.md)).
- **Linux x86-64:** `VirtuaRacing-<version>-linux-x86_64.tar.gz` (SDL2, OpenGL ES 3, glibc 2.31+, `python3`). Start `./vr`, give it `vr.zip` (next to it, on the command line, or dropped on the window).

**First start (and after each update):** the program translates your `vr.zip` into native code with the generator shipped in `gen/` (the same `tools/genvr.py` as the source build; on Windows with an embedded Python): a few seconds, with a progress window. The result stays in `donnees/` on your machine. At every start it is compiled in memory by [TinyCC](https://repo.or.cz/tinycc.git) (about half a second; the game code then needs well under a millisecond per frame, and gives the same pictures, frame for frame, as the full build).

Releases are made by [`package.sh`](package.sh) (no ROM set needed); `tools/sans_jeu.py` checks the archives hold no part of the game.

## Building

The build reads two programs from your ROM set: the V60 program (`epr-14878a`, `epr-14879a`) and the TGP microprogram (`315-5573`), checked by SHA-1 ([`tools/vr_sha1.txt`](tools/vr_sha1.txt)). Everything else is read by the game at run time, in place from `vr.zip`. The ROM set is the one of current MAME versions (`vr`, file names such as `epr-14878a.4`).

### Linux
Debian / Ubuntu:
```sh
sudo apt install build-essential python3 libsdl2-dev libgles-dev libegl-dev
./build.sh /path/to/vr.zip
out/linux/vr
```
`build.sh` runs [`gen.sh`](gen.sh) (ROM check, disassembly, translation to C: a few seconds), then compiles `out/linux/vr` (about a minute). Your `vr.zip` is linked next to the program; you can also give it on the command line (`vr /path/to/vr.zip`), drop it on the window or choose it in the menu.

Steam Deck: see [STEAMDECK.md](STEAMDECK.md).

### Windows
Cross-compiled from Linux or WSL2 with mingw-w64:
```sh
sudo apt install mingw-w64 python3
sh build_windows.sh /path/to/vr.zip
```
Copy `out/windows/` (vr.exe, launcher.exe, launcher.ini) to Windows and put `vr.zip` next to `vr.exe`, or choose it in the launcher (drag and drop works). [llvm-mingw](https://github.com/mstorsjo/llvm-mingw) in `~/mingw` is used instead when present (it gives faster code).

### Android
See [docs/android.md](docs/android.md).

### What `gen.sh` does
`gen.sh` builds `vrdasm` and runs [`tools/genvr.py`](tools/genvr.py):
```
vr.zip ──romcheck.py──▶ v60_code.bin, tgp_program.bin          (build/gen/, never commit)
         vrdasm (MAME's V60 / MB86233 disassemblers) ──▶ listings
         recomp/genall.py + recomp.py ──▶ recomp/gen_all_pc.c   (the program in C)
         tgp/tgpgen.py ──▶ tgp/tgp_prog.h                       (the decoded microprogram)
```
With `JEU=tcc TCC=<libtcc folder>`, `pc/construire.sh` builds the programs **without** these two files (that is how the releases are built): they run the same script at first start (`pc/vr_gen.c`) and compile its output with libtcc (`pc/vr_jeu.c`).
The disassembly follows the code by recursive descent. Where linear decoding drifts into data, it restarts at block starts found during the research (`recomp/addresses/`: addresses and lengths only, no code). Details: [docs/recompilation.md](docs/recompilation.md).

## Playing

| | Keyboard | Gamepad |
|---|---|---|
| Steering | Left / Right | left stick (wheel: axis 0) |
| Accelerator / brake | Up / Down | RT / LT |
| Shift up / down | A / Z | A / B |
| Views (red, blue, yellow, green) | F1 F2 F3 F4 | X, Y, LB, RB |
| Start / coin | 1 / 5 | Start / Back |
| Service / test (arcade test mode) | F9 / F10 | — |
| Settings | O | Guide (Linux) |
| Full screen | F11 or Alt+Enter | — |
| Sound on/off · picture format · draw distance | M · W · D | — |
| Renderer · lighting · anti-aliasing · transparency | F5 · F6 · F7 · F8 | — |
| Ray tracing · infinite time (cheat) | R · T | — |
| Quit | Esc | — |

Letter keys follow the keyboard layout (on AZERTY: A and Z are where they are printed). Windows: keys, pad buttons and wheel controls are remappable in the launcher.

Settings are saved in `donnees/` next to the program (Linux: `~/.local/share/virtuaracing` when that folder is read-only): `reglages_pc.txt` (PC settings), `eeprom.bin` (cabinet settings), `nvram.bin` (battery RAM: records, last game).

### Link play
- **Two PCs (or a PC and a phone) on a LAN:** set "Role of this cabinet" to Cabinet 1 on one and Cabinet 2 on the other (Network page). Same port on both (15112); nothing else to enter.
- **Over the Internet:** the slave enters the master's address; the master forwards TCP port 15112.
- **Ring mode (3 to 8 cabinets):** "MAME-compatible ring", each cabinet sends to the next one's address and port, like MAME's `-comm_localport / -comm_remotehost / -comm_remoteport`.

## Layout
| Path | Content |
|---|---|
| `pc/` | machine model, renderers, front ends (Windows `vr_win32.c`, Linux `vr_sdl.c`), headless runner `vr_tete.c`, build script `construire.sh` |
| `pc/son/` | sound board: Musashi (68000), ymfm (YM3438), MultiPCM, glue |
| `recomp/` | V60 → C translator (Python), its runtime (`v60hal.*`, `machine.c`, `pont.c`), `addresses/` |
| `tgp/` | MB86233 interpreter and microprogram decoder |
| `tools/` | `romcheck.py`, `vrdasm` (MAME's disassemblers built standalone), font generator |
| `src/port/`, `android/` | Android module (RecompDroid) |
| `kit/` | parts of the author's common decomp kit: version stamping, RecompDroid pack writer and sender |

Comments and identifiers are mostly in French (the project's working language); documentation is in English.

## Status and known limits
- Windows and Linux: complete game, settings, link play, force feedback. The Linux version is new: tested in a virtual display, feedback welcome (sound devices, pads, wheels).
- Android: playable through RecompDroid; link play over Wi-Fi, Wi-Fi Direct and RecompDroid's Gameshare.
- Wheels: written and tuned without a wide range of wheels; feedback welcome.

## Credits
- [MAME](https://www.mamedev.org/): the reference every part of the machine was validated against; the V60 and MB86233 disassemblers come from it, the link board, MultiPCM and TGP knowledge from its source code.
- [Musashi](https://github.com/kstenerud/Musashi) by Karl Stenerud: 68000 core. [ymfm](https://github.com/aaronsgiles/ymfm) by Aaron Giles: Yamaha FM core.
- DejaVu Sans (Bitstream Vera licence): the Linux menu font.
- See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for the licences.

## License
The original code of this project is released under the [MIT License](LICENSE). Third-party components keep their own licences. The licence does not cover SEGA's software or data, and grants no rights to it.
