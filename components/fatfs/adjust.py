#!/usr/bin/env python3
"""Copies FatFs from ESP-IDF and changes what ESP-IDF has no settings for.
Usage: adjust.py <src folder of ESP-IDF's fatfs component> <new folder>"""
import pathlib, re, sys

source, target = map(pathlib.Path, sys.argv[1:3])


def change(text, old, new):
    text, n = re.subn(old, lambda _: new, text, flags=re.M)
    if n != 1: sys.exit(f'This version of FatFs is another one: found {n} times: {old}')
    return text


def config(text, name, value): return change(text, rf'^#define\s+{name}\s+\S+', f'#define {name} {value}')


files = {f.name: f.read_text(encoding='utf-8', errors='surrogateescape') for f in source.iterdir() if f.suffix in ('.c', '.h')}
# Cards with more than 32 GB come with exFAT, and a Mac gives them a GUID partition table
settings = files['ffconf.h']
settings = config(settings, 'FF_FS_EXFAT', 1)
settings = config(settings, 'FF_LBA64', 1)
# With exFAT, 'not set' is not good enough any more
settings = config(settings, 'FF_USE_LABEL', 0)
# The code for it in ESP-IDF takes sector numbers for 32 bits wide, and would erase others
files['ffconf.h'] = config(settings, 'FF_USE_TRIM', 0)

# FatFs looks through a folder from its start for each file it opens. With tens of
# thousands of files this takes seconds, so iGotek can tell where the file should be
code = files['ff.c']
code = change(code, r'^static FRESULT dir_find \(.*\n', 'static FRESULT dir_find_from (\n\tDWORD from,\n')
code = change(code, r'^\tres = dir_sdi\(dp, 0\);\s*/\* Rewind directory object \*/\n(?=\tif \(res != FR_OK\) return res;\n#if FF_FS_EXFAT\n)', '\tres = dir_sdi(dp, from);\n')
code = change(code, r'^#if !FF_FS_READONLY\n(?=/\*-+\*/\n/\* Register an object to the directory )', '''DWORD ff_look_here;	/* Offset in the folder of the last part of the path, or 0 */

static FRESULT dir_find (FF_DIR* dp)
{
	if (ff_look_here && (dp->fn[NSFLAG] & NS_LAST) && dir_find_from(ff_look_here, dp) == FR_OK) return FR_OK;
	return dir_find_from(0, dp);
}

#if !FF_FS_READONLY
''')
files['ff.c'] = code

target.mkdir(parents=True, exist_ok=True)
for name, text in files.items():
    data = text.encode('utf-8', 'surrogateescape')
    # Unchanged files are not built again
    if not (target / name).exists() or (target / name).read_bytes() != data: (target / name).write_bytes(data)
