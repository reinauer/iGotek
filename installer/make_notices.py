#!/usr/bin/env python3
"""Writes THIRD-PARTY-NOTICES.txt: the licences of the software inside iGotek and
inside the update for the Gotek. Run it after changing or updating a library.
Usage: installer/make_notices.py <ESP-IDF> <FlashFloppy source>
Needs managed_components, so build the firmware first."""
import pathlib, re, sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
idf, flashfloppy = (pathlib.Path(p) for p in sys.argv[1:3])
libraries, modules = idf / 'components', ROOT / 'managed_components'


def text(path): return path.read_text(encoding='utf-8', errors='replace')


def header(path):
    """The first comment of a source file that is a licence"""
    for comment in re.findall(r'/\*.*?\*/', text(path), re.S):
        if 'opyright' in comment:
            comment = re.sub(r'^/ ?|-*\*/$', '', comment, flags=re.M)
            return re.sub(r'^   (?=\S|  )', '', comment[comment.index('Copyright'):], flags=re.M)
    sys.exit(f'No licence in {path}')


TLSF = """Copyright (c) 2006-2016, Matthew Conte
All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:
    * Redistributions of source code must retain the above copyright
      notice, this list of conditions and the following disclaimer.
    * Redistributions in binary form must reproduce the above copyright
      notice, this list of conditions and the following disclaimer in the
      documentation and/or other materials provided with the distribution.
    * Neither the name of the copyright holder nor the
      names of its contributors may be used to endorse or promote products
      derived from this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND
ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL MATTHEW CONTE BE LIABLE FOR ANY
DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
(INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE."""

NET80211 = """Copyright (c) 2001 Atsushi Onoe
Copyright (c) 2002-2009 Sam Leffler, Errno Consulting
All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions
are met:
1. Redistributions of source code must retain the above copyright
   notice, this list of conditions and the following disclaimer.
2. Redistributions in binary form must reproduce the above copyright
   notice, this list of conditions and the following disclaimer in the
   documentation and/or other materials provided with the distribution.

THIS SOFTWARE IS PROVIDED BY THE AUTHOR ``AS IS'' AND ANY EXPRESS OR
IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES
OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED.
IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY DIRECT, INDIRECT,
INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT
NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE."""

def debian(path, wanted):
    """Licences from a list of files with theirs, in Debian's format. Each once, with those
    who hold the copyright of the files that are wanted"""
    holders, licences = {}, {}
    for part in re.split(r'\n\s*\n(?=\S)', text(path)):
        entry = {k: v.strip('\n') for k, v in re.findall(r'^([A-Za-z-]+):[ ]*((?:.*)(?:\n[ \t].*)*)', part, re.M)}
        if 'Files' in entry:
            if any(wanted(f) for f in entry['Files'].split()):
                mine = holders.setdefault(entry['License'].split()[0], {})
                mine.update(dict.fromkeys(l.strip() for l in entry.get('Copyright', '').splitlines() if l.strip(' .')))
        elif 'License' in entry:
            name, _, licence = entry['License'].partition('\n')
            licences[name.strip()] = re.sub(r'^ ?\.?$|^ ', '', licence, flags=re.M)
    return '\n\n'.join('\n'.join('Copyright: ' + h for h in mine) + '\n\n' + licences[name] for name, mine in holders.items())


def in_picolibc(file):
    """Its library for our chip, without tests and other processors"""
    return file == '*' or re.match(r'newlib/lib[cm]/(?!.*test)(?!machine/(?!xtensa))', file)


lvgl = modules / 'lvgl__lvgl'
PARTS = [
    ('Used by iGotek', None),
    ('ESP-IDF, with its Wi-Fi libraries, Mbed TLS and drivers. Also the components mdns, esp_lcd_touch and '
     'esp_lcd_axs15231b.\nCopyright (C) Espressif Systems (Shanghai) CO LTD. Mbed TLS: Copyright The Mbed TLS Contributors',
     text(idf / 'LICENSE')),
    ('FreeRTOS', text(libraries / 'freertos/FreeRTOS-Kernel/LICENSE.md')),
    ('lwIP', text(libraries / 'lwip/lwip/COPYING')),
    ('wpa_supplicant', text(libraries / 'wpa_supplicant/README')),
    ('FreeBSD net80211, in the Wi-Fi libraries', NET80211),
    ('http_parser', text(libraries / 'http_parser/LICENSE.txt')),
    ('cJSON', text(modules / 'espressif__cjson/cJSON/LICENSE')),
    ('FatFs, in ESP-IDF', header(libraries / 'fatfs/src/ff.h')),
    ('TLSF, in ESP-IDF', TLSF),
    ('Xtensa HAL', header(libraries / 'xtensa/include/xtensa/hal.h')),
    ('TJpgDec, in the ROM of the ESP32-S3', re.search(
        r'TJpgDec License\n=+\n\n(.*?)\n\n\n', text(idf / 'docs/en/COPYRIGHT.rst'), re.S)[1]),
    ('TinyUSB', text(modules / 'espressif__tinyusb/LICENSE')),
    ('LVGL', text(lvgl / 'LICENCE.txt')),
    ('QR code generator, in LVGL', text(lvgl / 'src/libs/qrcode/LICENSE.txt')),
    ('Montserrat, the font on the touch screen', text(ROOT / 'components/screen/art/Montserrat-OFL.txt')),
    ('The arrows and icons in this font: Font Awesome Free 5',
     'Copyright (c) Fonticons, Inc. (https://fontawesome.com)\n'
     'This Font Software is licensed under the SIL Open Font License, Version 1.1, which is above.'),
    ('Gotek-Touchscreen-interface: the start-up commands of the JC3248 screen',
     text(ROOT / 'components/screen/LICENSE.Gotek-Touchscreen-interface')),
    ('Picolibc', debian(libraries / 'esp_libc/COPYING.picolibc', in_picolibc)),
    ('Newlib, parts of which are in Picolibc', text(libraries / 'esp_libc/COPYING.NEWLIB')),
    ('Used by FlashFloppy, the update for the Gotek', None),
    ('FlashFloppy', text(flashfloppy / 'COPYING')),
    ('CMSIS, in FlashFloppy', header(flashfloppy / 'src/usb/stm32_usbh_msc/inc/core_cm3.h')),
]

out = ['iGotek itself is under the MIT License, see LICENSE, except for the busterlabs name\n'
       'and logo. It contains software by others, under the licences below. The C++ library\n'
       'comes from GCC, under the GPL with the GCC Runtime Library Exception, which asks for\n'
       'nothing here.\n']
for name, licence in PARTS:
    if licence is None: out.append(f'\n{"=" * 80}\n{name}\n{"=" * 80}\n')
    else: out.append(f'\n{"-" * 80}\n{name}\n{"-" * 80}\n\n' + '\n'.join(l.rstrip() for l in licence.strip('\n').splitlines()) + '\n')
(ROOT / 'THIRD-PARTY-NOTICES.txt').write_text(''.join(out), encoding='utf-8')
