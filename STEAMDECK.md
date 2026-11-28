# Steam Deck

1. In Desktop mode, open a terminal (Konsole). Build on the Deck itself needs developer packages that SteamOS does not
   keep; the simplest is to build on another Linux PC (`./build.sh /path/to/vr.zip`) and copy `out/linux/` to the
   Deck, e.g. `~/Games/VirtuaRacing/`, with your `vr.zip` next to `vr`.
2. Check that it starts: `~/Games/VirtuaRacing/vr`.
3. Steam → *Add a Game* → *Add a Non-Steam Game* → browse to `vr`. In Game Mode, the Deck's controls are a standard
   SDL game controller: left stick steering, R2 accelerator, L2 brake, A / B gears, X / Y / L1 / R1 views, Start,
   Select = coin; the settings menu opens with Select + Start.

The program needs SDL2 and OpenGL ES 3 drivers, both part of SteamOS.
