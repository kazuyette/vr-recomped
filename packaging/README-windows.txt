Virtua Racing - native Windows version (x64)
============================================

This archive holds no part of the game. You need your own copy of the arcade ROM set: MAME's vr.zip
(current MAME versions, file names such as epr-14878a.4).

1. Extract the folder anywhere you can write (not in Program Files).
2. Put vr.zip next to vr.exe, or start launcher.exe and drop vr.zip on its window (or use Browse).
3. First start: the program translates YOUR vr.zip into native code with the generator in gen\ (a few
   seconds, again after each update). The result stays in donnees\ on your machine. It is then compiled
   in memory at every start (TinyCC, about half a second).
4. launcher.exe: cabinet settings (as the arcade's test mode), graphics, sound and controls, network,
   "Generate the Android version". vr.exe: the game. In game, O opens the settings.

Keys: arrows = steering / accelerator / brake, A shift up, Z shift down, F1-F4 views, 1 start, 5 coin,
F9 service, F10 test, Esc quit, F11 or Alt+Enter full screen. Gamepads (XInput) and force-feedback wheels
(DirectInput) are set in the launcher.

Settings are saved in donnees\ next to the program: reglages_pc.txt, eeprom.bin (cabinet settings),
nvram.bin (records).

Virtua Racing (c) SEGA. This archive contains no SEGA code or data.
Source code and licences: https://github.com/kazuyette/vr-recomped (MIT; TinyCC: LGPL-2.1, Python: PSF
licence, see licenses\).
