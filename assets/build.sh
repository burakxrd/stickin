#!/bin/sh
# Rebuilds every image made from the SVG files. Needs rsvg-convert,
# ImageMagick and the JetBrains Mono font (social.svg only). Run it after changing an SVG and commit the results.
set -eu
cd "$(dirname "$0")"
tmp=$(mktemp -d)
trap 'rm -r "$tmp"' EXIT

png() { rsvg-convert -w "$2" -h "$2" "$1" -o "$tmp/$3.png"; }

for s in 16 20 24; do png stickin-small.svg $s i$s; done
for s in 32 40 48 64 128 256; do png stickin.svg $s i$s; done
magick "$tmp/i16.png" "$tmp/i20.png" "$tmp/i24.png" "$tmp/i32.png" "$tmp/i40.png" \
       "$tmp/i48.png" "$tmp/i64.png" "$tmp/i128.png" "$tmp/i256.png" stickin.ico

# Setup wizard: the tall image and the small one at the top right, at
# 100, 150 and 200 percent.
for p in 100 150 200; do
    w=$((164 * p / 100)); h=$((314 * p / 100)); m=$((128 * p / 100)); s=$((55 * p / 100))
    png stickin.svg $m big
    magick -size ${w}x$h xc:'#1B1B1B' "$tmp/big.png" -gravity center -composite -alpha off -type TrueColor BMP3:wizard-$p.bmp
    png stickin.svg $s small
    magick -size ${s}x$s xc:white "$tmp/small.png" -composite -alpha off -type TrueColor BMP3:wizard-small-$p.bmp
done

# Picture of StickIn under "Sign-in options" on the sign-in screen. Windows
# shows it at about 34 px, so the mark fills most of the square.
png stickin.svg 128 tile
magick -size 128x128 xc:'#1B1B1B' "$tmp/tile.png" -gravity center -composite -alpha off -type TrueColor BMP3:../src/provider/tileimage.bmp

# GitHub social preview (repository Settings, Social preview).
rsvg-convert -w 1280 -h 640 social.svg -o social.png
