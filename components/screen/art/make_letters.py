#!/usr/bin/env python3
"""Draws the letters that LVGL's Montserrat fonts lack: those of the European languages.
Usage: make_letters.py <LVGL source> <FreeType library> >letters.c"""
import ctypes, sys

lvgl, library = sys.argv[1:3]
ft = ctypes.CDLL(library)
P, L, I, U, S = ctypes.c_void_p, ctypes.c_long, ctypes.c_int, ctypes.c_uint, ctypes.c_short
class Generic(ctypes.Structure): _fields_ = [('data', P), ('end', P)]
class Box(ctypes.Structure): _fields_ = [(n, L) for n in ('x0', 'y0', 'x1', 'y1')]
class Metrics(ctypes.Structure): _fields_ = [(n, L) for n in ('w', 'h', 'bx', 'by', 'advance', 'vx', 'vy', 'va')]
class Bitmap(ctypes.Structure): _fields_ = [('rows', U), ('width', U), ('pitch', I), ('buffer', P), ('grays', ctypes.c_ushort), ('mode', ctypes.c_ubyte), ('pmode', ctypes.c_ubyte), ('palette', P)]
class Slot(ctypes.Structure): _fields_ = [('library', P), ('face', P), ('next', P), ('index', U), ('generic', Generic), ('metrics', Metrics), ('lin_h', L), ('lin_v', L), ('adv_x', L), ('adv_y', L), ('format', I), ('bitmap', Bitmap), ('left', I), ('top', I)]
class Face(ctypes.Structure): _fields_ = [('num_faces', L), ('index', L), ('flags', L), ('style', L), ('num_glyphs', L), ('family', P), ('style_name', P), ('fixed', I), ('sizes', P), ('charmaps', I), ('maps', P), ('generic', Generic), ('bbox', Box), ('em', ctypes.c_ushort), ('asc', S), ('desc', S), ('height', S), ('maw', S), ('mah', S), ('up', S), ('ut', S), ('slot', ctypes.POINTER(Slot))]
ft.FT_Get_Char_Index.argtypes = [P, ctypes.c_ulong]
ft.FT_Load_Glyph.argtypes = [P, U, ctypes.c_int32]
handle, face = P(), ctypes.POINTER(Face)()
assert not ft.FT_Init_FreeType(ctypes.byref(handle))
assert not ft.FT_New_Face(handle, (lvgl + '/scripts/generators/built_in_font/Montserrat-Medium.ttf').encode(), L(0), ctypes.byref(face))
FORCE_AUTOHINT, RENDER, TARGET_LIGHT = 1 << 5, 1 << 2, 1 << 16

def glyph(c):
    """Width, height, x, y, advance (1/16) and the pixels, 0 to 15, as LVGL wants them"""
    index = ft.FT_Get_Char_Index(face, c)
    if not index: return None
    assert not ft.FT_Load_Glyph(face, index, RENDER | FORCE_AUTOHINT | TARGET_LIGHT)
    s = face.contents.slot.contents
    b = s.bitmap
    data = ctypes.string_at(b.buffer, b.rows * b.pitch) if b.rows else b''
    pixels = [data[y * b.pitch + x] >> 4 for y in range(b.rows) for x in range(b.width)]
    return b.width, b.rows, s.left, s.top - b.rows, round(s.lin_h / 4096), pixels

if __name__ == '__main__':
    print('// Made by art/make_letters.py from Montserrat Medium (SIL Open Font License 1.1).\n'
          '// Letters that LVGL\'s own fonts lack. Those come from there: see letters.h\n#include "letters.h"\n\n// clang-format off')
    codes = [c for c in range(0xa1, 0x180) if c not in (0xad, 0xb0) and ft.FT_Get_Char_Index(face, c)] + [0x2013, 0x2014, 0x2018, 0x2019, 0x201c, 0x201d, 0x2026, 0x20ac]
    codes = [c for c in codes if ft.FT_Get_Char_Index(face, c)]
    first, last = codes[0], codes[-1]
    print('static const uint16_t kCodes[] = {' + ','.join(str(c - first) for c in codes) + '};')
    for size in (14, 16, 20):
        assert not ft.FT_Set_Pixel_Sizes(face, 0, size)
        bits, table, top, bottom = [], [], 0, 0
        for c in codes:
            w, h, x, y, advance, pixels = glyph(c)
            table.append(f'{{{len(bits)},{advance},{w},{h},{x},{y}}}')
            pixels += [0] * (len(pixels) & 1)
            bits += [a << 4 | b for a, b in zip(pixels[::2], pixels[1::2])]
            top, bottom = max(top, y + h), min(bottom, y)
        print(f'\nstatic const uint8_t kBits{size}[] = {{')
        for i in range(0, len(bits), 32): print(','.join(map(str, bits[i:i + 32])) + ',')
        print(f'}};\nstatic const lv_font_fmt_txt_glyph_dsc_t kGlyphs{size}[] = {{{{0}},')
        for i in range(0, len(table), 8): print(','.join(table[i:i + 8]) + ',')
        print(f'''}};
static const lv_font_fmt_txt_cmap_t kMap{size} = {{
    .range_start = {first}, .range_length = {last - first + 1}, .glyph_id_start = 1, .unicode_list = kCodes,
    .list_length = {len(codes)}, .type = LV_FONT_FMT_TXT_CMAP_SPARSE_TINY}};
static const lv_font_fmt_txt_dsc_t kFont{size} = {{
    .glyph_bitmap = kBits{size}, .glyph_dsc = kGlyphs{size}, .cmaps = &kMap{size}, .cmap_num = 1, .bpp = 4}};
const lv_font_t kLetters{size} = {{
    .get_glyph_dsc = lv_font_get_glyph_dsc_fmt_txt, .get_glyph_bitmap = lv_font_get_bitmap_fmt_txt,
    .line_height = {top - bottom}, .base_line = {-bottom}, .static_bitmap = 1, .dsc = &kFont{size}}};''')
