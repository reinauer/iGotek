#!/usr/bin/env python3
"""Makes the web installer from the firmware in build-*:
    installer/make.py            put it into build-installer
    installer/make.py --serve    and open it on this computer
With --same-version it fails if the firmware is not all from this commit.
For the public page, --release <folder> has the files of the last release. That is
what people get, and with --newer they can choose the firmware from build-*, too."""
import functools, http.server, json, pathlib, shutil, subprocess, sys, webbrowser

ROOT = pathlib.Path(__file__).resolve().parent.parent
SITE = ROOT / 'build-installer'
BOARDS = {'jc3248': 'JC3248', 'super-mini': 'Super Mini'}
PORT = 8032


def version_of(board):
    """What this firmware will call itself. iGotek compares it with latest.json"""
    with open(ROOT / f'build-{board}/igotek.bin', 'rb') as f:
        return f.read(80)[48:].split(b'\0')[0].decode()


def make():
    release = pathlib.Path(sys.argv[sys.argv.index('--release') + 1]).resolve() if '--release' in sys.argv else None
    versions = {board: version_of(board) for board in BOARDS if (ROOT / f'build-{board}/flash_args').exists()}
    if not versions: sys.exit('No firmware found. Build it first: ./build.sh jc3248')
    version = next(iter(versions.values()))
    if '--same-version' in sys.argv:
        wanted = subprocess.run(['git', 'describe', '--always', '--tags'], cwd=ROOT,
                                check=True, capture_output=True, text=True).stdout.strip()
        if set(versions.values()) != {wanted}: sys.exit(f'These must all be {wanted}: {versions}')
    shutil.rmtree(SITE, ignore_errors=True)
    SITE.mkdir()
    shutil.copy(ROOT / 'installer/index.html', SITE)
    write_licenses(SITE)
    if release:
        shutil.unpack_archive(release / 'igotek-installer.zip', SITE / 'firmware')
        if '--newer' not in sys.argv:
            shutil.copytree(release, SITE / 'update', ignore=shutil.ignore_patterns('*.zip'))
            print('Installer with the release only, in', SITE)
            return
    made = []
    for board in versions:
        name, build = BOARDS[board], ROOT / f'build-{board}'
        out = SITE / ('experimental' if release else 'firmware') / board
        out.mkdir(parents=True)
        parts = []
        for line in (build / 'flash_args').read_text().splitlines():
            if line.startswith('0x'):
                offset, path = line.split()
                shutil.copy(build / path, out)
                parts.append({'path': pathlib.Path(path).name, 'offset': int(offset, 16)})
        (out / 'manifest.json').write_text(json.dumps({
            'name': f'iGotek for {name}', 'version': versions[board],
            'new_install_prompt_erase': True, 'new_install_improv_wait_time': 0,
            'builds': [{'chipFamily': 'ESP32-S3', 'parts': parts}]}, indent=2))
        made.append(board)
    make_updates(version, made)
    if not release: shutil.make_archive(str(SITE / 'igotek-installer'), 'zip', SITE / 'firmware')    # belongs into a release
    print('Installer', version, 'for', ', '.join(made), 'in', SITE)


def write_licenses(folder):
    """They have to come with every download"""
    texts = [(ROOT / name).read_text(encoding='utf-8') for name in ('LICENSE', 'THIRD-PARTY-NOTICES.txt')]
    (folder / 'licenses.txt').write_text('\n\n'.join(texts), encoding='utf-8')


def make_updates(version, boards):
    """The files that iGotek looks for on GitHub, see online_update.h. On our page
    they are for those who want experimental builds. The same
    ones belong into a release, and so do the .hex files, which are for people."""
    out = SITE / 'update'
    out.mkdir()
    write_licenses(out)
    files = {}
    for board in boards:
        files[board] = f'igotek-{board}.bin'
        shutil.copy(ROOT / f'build-{board}/igotek.bin', out / files[board])
    latest = {'version': version, 'files': files}
    for upd in (ROOT / 'build-flashfloppy').glob('flashfloppy-*.upd'):
        files['gotek'] = upd.name
        latest['gotek'] = upd.stem.removeprefix('flashfloppy-')
        shutil.copy(upd, out)
    for hex_file in (ROOT / 'build-flashfloppy').glob('flashfloppy-*.hex'): shutil.copy(hex_file, out)
    (out / 'latest.json').write_text(json.dumps(latest, indent=2))


class Handler(http.server.SimpleHTTPRequestHandler):
    def end_headers(self):
        self.send_header('Cache-Control', 'no-store')    # always the latest build
        super().end_headers()

    def log_message(self, *_): pass


def serve():
    handler = functools.partial(Handler, directory=str(SITE))
    server = http.server.ThreadingHTTPServer(('127.0.0.1', PORT), handler)
    url = f'http://localhost:{PORT}/'
    print('Open', url, 'in Chrome or Edge. Ctrl+C ends it.', flush=True)
    if '--no-browser' not in sys.argv: webbrowser.open(url)
    try: server.serve_forever()
    except KeyboardInterrupt: pass


make()
if '--serve' in sys.argv: serve()
