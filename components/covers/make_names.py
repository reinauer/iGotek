#!/usr/bin/env python3
"""Writes names.txt: which box pictures there are at libretro. Needs the GitHub CLI."""
import json, pathlib, subprocess
API = 'repos/libretro-thumbnails/Commodore_-_Amiga/git/trees/'
def tree(what):
    answer = json.loads(subprocess.check_output(['gh', 'api', API + what]))
    assert not answer['truncated']
    return answer['tree']
boxes = next(x['sha'] for x in tree('master') if x['path'] == 'Named_Boxarts')
names = sorted(x['path'][:-4] for x in tree(boxes) if x['path'].endswith('.png'))
(pathlib.Path(__file__).parent / 'names.txt').write_text('\n'.join(names) + '\n', encoding='utf-8')
print(len(names), 'boxes')
