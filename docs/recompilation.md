# How the recompilation works

## The board
SEGA Model 1 (1992): a NEC V60 runs the game (16 MHz), a Fujitsu MB86233 "TGP" transforms and lights the polygons,
a Z80 I/O board reads the controls, a 68000 sound board drives a YM3438 and two MultiPCM chips, and an optional link
board joins up to 8 cabinets. The V60 writes display lists of objects (a matrix, then a model in the polygon ROM);
the video hardware draws them over two tile layers (sky, HUD) of a SEGA System 24 tile generator.

## From the ROM to C (`gen.sh`)
1. **ROM check** (`tools/romcheck.py`): SHA-1 of the V60 program halves and of the TGP program.
2. **Disassembly** (`tools/dasm/vrdasm`): MAME's own V60 and MB86233 disassemblers (`v60d.cpp`, `mb86233d.cpp`,
   unchanged, BSD-3-Clause) built standalone with a small stand-in for MAME's interfaces (`emu.h`). The V60 program is
   decoded once linearly, then again from every block start in `recomp/addresses/dasm_runs.json` (start address and
   number of instructions): a linear decode drifts as soon as it crosses data, so the research re-synchronised it there.
3. **Map** (`recomp/rd.py`, `round.py`): recursive descent from the reset vector, the interrupt handlers, every
   word of the ROM that points into the program (tables of code addresses) and the lists in `recomp/addresses/`:
   `pcs_all.txt` (every PC MAME was seen executing, from debugger traces), `extra_entries.txt`, `auto_entries.txt`,
   `once_entries.txt`, `*_seeds.json` (targets of indirect calls found while playing).
4. **Translation** (`recomp/recomp.py`, `genall.py`): each function becomes a C function. Registers and flags are
   C variables (`v60hal.h`), memory accesses go through the machine model, condition codes are computed only where
   a later instruction reads them. Functions using instructions never translated (privileged or task
   instructions the game does not run) become stubs that stop with their address.
   `pcgen.py` adds a `PCL(address)` marker per instruction (empty in normal builds, a PC trace in test builds).
5. **TGP**: `tgp/tgpgen.py` turns the 2048-word microprogram listing into a table of decoded instructions
   (`tgp_prog.h`) for the interpreter in `tgp/tgp.c`.

The result is deterministic: the same ROM set gives byte-identical `gen_all_pc.c` and `tgp_prog.h`.

## How it was checked
- The translated code was compared with MAME function by function (inputs and memory state replayed, outputs
  compared), then frame by frame (display lists, RAM: zero bytes of difference over the compared windows, from
  power-on to a race), and run for tens of thousands of frames on all three courses without error.
- The TGP interpreter was fitted on full traces of the real microprogram in MAME (every register at every step):
  0 differences over the captured frames.
- Renderer: the software rasteriser was fitted on MAME's picture; with flat lighting and anti-aliasing off the GPU
  renderer gives the same pixels as the software one except a few hundred on polygon edges.

## The machine around it (`pc/`)
`vr_machine.c` (memory map, I/O, interrupts at the measured cadence, EEPROM and NVRAM), `recomp/machine.c` and
`pont.c` (the V60/TGP bridge: FIFO, shared RAM), `vr_rendu.c` (display list walker, software rasteriser, GPU export,
in-between pictures), `vr_reseau.c` (link board, from MAME's m1comm), `vr_romset.c` (reads vr.zip in place),
`son/` (sound board).
