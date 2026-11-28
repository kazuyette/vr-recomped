#!/bin/sh
# Adds Virtua Racing to the applications menu (this folder stays where it is).
D=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$HOME/.local/share/applications"
cat > "$HOME/.local/share/applications/virtua-racing.desktop" <<EOD
[Desktop Entry]
Type=Application
Name=Virtua Racing
Comment=Sega Model 1 arcade game, native recompilation
Exec="$D/vr" %f
Path=$D
Icon=$D/virtua-racing.png
Categories=Game;
Terminal=false
EOD
echo "Virtua Racing added to the applications menu."
