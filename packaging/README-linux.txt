Virtua Racing - native Linux version (x86-64)
=============================================

Needs: SDL2 (libSDL2-2.0.so.0), OpenGL ES 3 drivers (libGLESv2, libEGL: Mesa or the GPU vendor's driver),
glibc 2.31 or newer, and Python 3 (python3) for the first start. Installed on almost every desktop distribution
and on SteamOS. Debian / Ubuntu: sudo apt install libsdl2-2.0-0 libgles2 libegl1 python3.

This program holds no part of the game. At first start (and after an update) it translates YOUR vr.zip into
native code with the generator in gen/ (a few seconds; the result is kept in donnees/ and never leaves your
machine), then compiles it in memory at every start with TinyCC.

The game image is MAME's vr.zip, read as is (no extraction). Any of these:
  - put vr.zip in this folder;
  - start the game with it:            ./vr /path/to/vr.zip
  - drop vr.zip on the game's window, or choose it in the settings (System page; needs zenity or kdialog).

Start:  ./vr        Applications menu entry:  ./install-shortcut.sh
Steam Deck: add "vr" as a non-Steam game (Game Mode works, the controller is a standard SDL controller).

Settings (the launcher): O key in game, or the controller's Guide button (or Back + Start).
Pages: Game (cabinet settings, as the arcade's test mode), Graphics, Sound and controls, Network, System.
Saved in donnees/ next to the program (or ~/.local/share/virtuaracing when this folder is read-only); the
settings file is the same as on Windows.

Keys: arrows = steering / accelerator / brake, A shift up, Z shift down, F1-F4 views, 1 start, 5 coin,
F9 service, F10 test, Esc quit, F11 or Alt+Enter full screen, M sound, W picture format, D draw distance,
T infinite time, R ray tracing, F5-F8 renderer / lighting / anti-aliasing / transparency.
Controller: left stick, RT accelerator, LT brake, A / B gears, X / Y / LB / RB views, Start, Back = coin.
Wheel: axis 0 steers; set the pedal axes and gear buttons in Sound and controls; force feedback through SDL.

Link play: Network page (same protocol as the Windows and Android versions).
Virtua Racing (c) SEGA. This archive contains no SEGA code or data; you need your own ROM set.
Source code and licences: https://github.com/kazuyette/vr-recomped (MIT; TinyCC: LGPL-2.1, see licenses/).
