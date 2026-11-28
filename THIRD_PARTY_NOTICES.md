# Third-party notices

This project includes or derives from the following components. Each one keeps its own license.

| Component | Where | License |
|---|---|---|
| **Musashi** 68000 emulator, by Karl Stenerud | `pc/son/musashi/` | MIT-style (see `pc/son/musashi/readme.txt`) |
| **SoftFloat**, by John R. Hauser (bundled with Musashi) | `pc/son/musashi/softfloat/` | SoftFloat license (see the file headers) |
| **ymfm**, by Aaron Giles | `pc/son/ymfm/` | BSD 3-Clause (see `pc/son/ymfm/LICENSE`) |
| **MultiPCM**, C transcription of MAME's `gew.cpp` / `multipcm.cpp` (Miguel Angel Horna "ElSemi", R. Belmont) | `pc/son/vr_mpcm.c` | BSD 3-Clause |
| **Model 1 link board**, C transcription of MAME's `sega/m1comm.cpp` simulation mode (Ariane Fugmann) | `pc/vr_reseau.c` | BSD 3-Clause |

## MAME

Large parts of the machine model were validated against [MAME](https://github.com/mamedev/mame) and informed by its source code. Most of MAME is available under BSD 3-Clause, the project as a whole under GPL-2.0+. The files transcribed from MAME (listed above) come from BSD-3-Clause-licensed sources. Their license text:

```
Copyright (c) the MAME authors (see the original files for individual copyright holders)

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:

1. Redistributions of source code must retain the above copyright notice,
   this list of conditions and the following disclaimer.
2. Redistributions in binary form must reproduce the above copyright notice,
   this list of conditions and the following disclaimer in the documentation
   and/or other materials provided with the distribution.
3. Neither the name of the copyright holder nor the names of its contributors
   may be used to endorse or promote products derived from this software
   without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE
FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```

## Added since the first notices

| Component | Where | License |
|---|---|---|
| **MAME's V60 and MB86233 disassemblers** (`v60d.cpp` by Farfetch'd and R. Belmont, `mb86233d.cpp` by Ernesto Corvi / Olivier Galibert), unchanged | `tools/dasm/` | BSD 3-Clause (text above) |
| **DejaVu Sans** glyphs, rendered into a bitmap atlas by `tools/make_font.py` | `pc/vr_police.h` | Bitstream Vera Fonts licence (free to embed and redistribute; the font name may not be used for modified versions of the font itself) |
| **RecompDroid module ABI header** and the decomp kit parts (version stamping, `.rdpack` writer and sender), by the author of this project | `android/rd_module.h`, `kit/` | MIT, as this project |

The Linux build links the system's SDL2 (zlib licence), OpenGL ES and EGL libraries; none of them is included here.

## Release archives (programs built without the game's code)

The archives made by `package.sh` also contain:

| Component | Where | License |
|---|---|---|
| **TinyCC** (libtcc), by Fabrice Bellard and contributors, commit `aade7baf` of https://repo.or.cz/tinycc.git | linked into `vr` / `vr.exe` / `launcher.exe` and the Android module | LGPL-2.1 (`licenses/TinyCC-LGPL-2.1.txt`). The complete source of this project and of TinyCC is public and `package.sh` rebuilds the programs, so they can be relinked with a modified libtcc. |
| **Python** embeddable package 3.12.8 (Windows only) | `gen/python/` | PSF License (`licenses/Python-PSF.txt`) |
| **vrdasm**: MAME's V60 and MB86233 disassemblers | `gen/vrdasm` | BSD 3-Clause (above) |
