#!/usr/bin/env bash
# Optional. Only needed if regenerating the checked-in PE icon/manifest.
set -euo pipefail
cd "$(dirname "$0")/../winres"
inkscape ../web/station.svg -w 256 -h 256 --export-type=png -o - | magick png:- -define icon:auto-resize=256,128,64,48,32,24,16 desk.ico
x86_64-w64-mingw32-windres --preprocessor=cpp --preprocessor-arg=-P --target=pe-x86-64 -I . -O coff -i desk.rc -o ../desktop_windows_amd64.syso
