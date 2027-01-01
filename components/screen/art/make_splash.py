#!/usr/bin/env python3
"""Turns splash.svg into src/splash_image.c. Needs rsvg-convert and the font JetBrains Mono."""
import pathlib, struct, subprocess, zlib
here = pathlib.Path(__file__).parent
png = subprocess.run(['rsvg-convert', here / 'splash.svg'], check=True, capture_output=True).stdout
at, data = 8, b''
while at < len(png):
    n, kind = struct.unpack('>I4s', png[at:at + 8])
    body = png[at + 8:at + 8 + n]
    if kind == b'IHDR': w, h, depth, color = struct.unpack('>IIBB', body[:10])
    if kind == b'IDAT': data += body
    at += n + 12
assert (depth, color) == (8, 6)
raw, stride, before, alpha = zlib.decompress(data), w * 4, bytearray(w * 4), b''
for y in range(h):
    kind, line = raw[y * (stride + 1)], bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
    for i in range(stride):
        a, b, c = line[i - 4] if i > 3 else 0, before[i], before[i - 4] if i > 3 else 0
        p = a + b - c
        paeth = min((abs(p - a), 0, a), (abs(p - b), 1, b), (abs(p - c), 2, c))[2]
        line[i] = (line[i] + (0, a, b, (a + b) // 2, paeth)[kind]) & 255
    alpha += line[3::4]
    before = line
rows = '\n'.join('    ' + ','.join(map(str, alpha[i:i + 32])) + ',' for i in range(0, len(alpha), 32))
(here.parent / 'src/splash_image.c').write_text(f'''// Made by art/make_splash.py from art/splash.svg
#include "lvgl.h"

static const uint8_t kPixels[] = {{
{rows}
}};

const lv_image_dsc_t kSplashImage = {{
    .header = {{.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_A8, .w = {w}, .h = {h}, .stride = {w}}},
    .data_size = sizeof(kPixels),
    .data = kPixels,
}};
''')
