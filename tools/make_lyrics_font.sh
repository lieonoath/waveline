#!/bin/sh
# Rebuilds romfs/fonts/lyrics.bcfnt: Inter Display Bold (SIL OFL 1.1), Latin letters (with
# accents and Vietnamese), punctuation and currency only, to keep it small. Songs with
# lyrics in other scripts use the 3DS system font throughout.
# Needs curl, unzip, python3 and devkitPro's mkbcfnt (in the devkitpro/devkitarm image).
set -e
out="$(cd "$(dirname "$0")/.." && pwd)/romfs/fonts"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
curl -sSL -o "$tmp/inter.zip" https://github.com/rsms/inter/releases/download/v4.1/Inter-4.1.zip
unzip -q "$tmp/inter.zip" -d "$tmp/inter"
python3 -c "
r=[(0x20,0x7E),(0xA0,0x24F),(0x300,0x36F),(0x1E00,0x1EFF),(0x2010,0x2027),(0x2030,0x205E),(0x20A0,0x20BF),(0x2122,0x2122)]
print(' '.join(str(c) for a,b in r for c in range(a,b+1)))" > "$tmp/glyphs.txt"
mkdir -p "$out"
"${MKBCFNT:-mkbcfnt}" -s 24 -w "$tmp/glyphs.txt" -o "$out/lyrics.bcfnt" "$tmp/inter/extras/ttf/InterDisplay-Bold.ttf"
cp "$tmp/inter/LICENSE.txt" "$out/Inter-OFL.txt"
