#!/usr/bin/env python3
"""Shows our web pages without a board, on http://localhost:8033 (or /setup).
With "super-mini" as the second argument it is the board without a card, and the
third one is what is wrong with its disk: "lost", "incomplete", "not saved" or "no memory".
With "gel" it starts in that style, and with "other" at the end, the Gotek has another firmware until 20 seconds after the update."""
import http.server, json, pathlib, struct, sys, time, urllib.parse, zlib
web = pathlib.Path(__file__).parents[2] / 'components/network/web'
F = lambda n: {'name': n, 'folder': True, 'size': 0}
D = lambda n: {'name': n, 'folder': False, 'size': 901120}
card = {'': [F('Games'), F('Tools'), D('Workbench 1.3.adf')], '/Tools': [],
        '/Games': [D('Another World.adf')] + [D(f'Monkey &lt;b&gt; Island 2 (Disk {i} of 3).adf') for i in (1, 2, 3)]}
drive = {'disks': [], 'current': -1, 'from_card': False, 'folder': '', 'path': '', 'inserting': '', 'waiting': '', 'error': '', 'backup_failed': False, 'changed': False, 'favorite': False}
favorites, recent, searches = [], [], 0
network = {'device': '', 'mode': 'connected', 'name': 'HomeNet', 'address': '192.168.1.50', 'host': 'igotek-7f3a', 'error': ''}
joined = 0
style = 'gel' if 'gel' in sys.argv else 'amiga'
options = dict(l.split(' = ', 1) for l in '''interface = jc
host = unspecified
pin02 = auto
pin34 = auto
write-protect = no
max-cyl = 255
track-change = instant
motor-delay = ignore
image-on-startup = last
nav-mode = native
rotary = full
display-type = auto
oled-font = 6x13
oled-contrast = 143
display-order = default
display-off-secs = 60
display-on-activity = yes
display-scroll-rate = 200
step-volume = 10
notify-volume = 0
da-report-version = ""
usb-link = yes'''.splitlines())
away = 0   # the Gotek restarts until then

def cover():
    chunk = lambda name, data: struct.pack('>I', len(data)) + name + data + struct.pack('>I', zlib.crc32(name + data))
    lines = b''.join(b'\0' + bytes(c for x in range(512) for c in (y // 3, x // 2, 140)) for y in range(650))
    return b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', 512, 650, 8, 2, 0, 0, 0)) + chunk(b'IDAT', zlib.compress(lines)) + chunk(b'IEND', b'')

other = 'other' in sys.argv
update = {'waiting': '', 'busy': '', 'progress': 0, 'checked': False, 'test': False, 'version': '', 'gotek': '', 'error': ''}
versions, update_ends = {'igotek': 'test', 'gotek': 'test'}, None
def update_state():
    global update_ends, other, installed_at
    if update['waiting'] and time.time() > installed_at:
        other, versions['gotek'], update['waiting'] = False, update['waiting'], ''
    if update_ends and time.time() > update_ends[0]:
        what, update_ends = update_ends[1], None
        update.update(busy='', checked=True, version='1.1', gotek='1.1' if update['test'] else 'test')
        if what == 'gotek' and other: update['waiting'], installed_at = update['gotek'], time.time() + 20
        elif what != 'check': versions[what] = update['version']
    elif update_ends: update['progress'] = 100 - round((update_ends[0] - time.time()) / 6 * 100)
    return update

kept, saved_at = None, 0
if sys.argv[2:3] == ['super-mini']:
    problem = (sys.argv[3:4] or [''])[0].replace('other', '')
    kept = {'name': 'Empty disk.adf', 'size': 901120, 'room': 950272, 'saved': True, 'changed': False, 'problem': problem, 'lost': 'Lemmings.adf' if problem == 'lost' else ''}
    if problem == 'no memory': kept.update(name='', size=0)
    else: drive.update(disks=[kept['name']], current=0)

def state():
    s = full_state()
    if other: del s['gotek']
    if not kept: return s
    kept['saved'] = kept['problem'] != 'not saved' and time.time() > saved_at
    return {**s, 'board': 'super-mini', 'screen': False, 'card': 'missing', 'cover': 0, 'kept': kept}

def full_state():
    update_state()
    live = drive['current'] >= 0
    if network['mode'] == 'setup' and joined and time.time() - joined > 2:
        network.update({'mode': 'connected'} if network['name'] == 'HomeNet' else {'error': 'The password is wrong.'})
    return {'version': versions['igotek'], 'board': 'jc3248', 'screen': True, 'style': style, 'uptime': 600, 'card': 'ready', 'usb': live, 'cover': drive['current'] + 1 if drive['folder'] == '/Games' else 0, 'drive': drive, 'network': network,
            'gotek': {'connected': live and time.time() > away, 'version': versions['gotek'], 'chip': 'AT32F415', 'track': int(time.time()) % 80, 'side': 0, 'selected': True,
                      'writing': False, 'ejected': False, 'error': 0, 'uptime': 300, 'reset': 'power', 'settings': options},
            'update': update_state()}

class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self, *_): pass
    def out(self, what, status=200, kind='application/json'):
        data = what if isinstance(what, bytes) else what.encode() if isinstance(what, str) else json.dumps(what).encode()
        self.send_response(status)
        self.send_header('Content-Type', kind)
        self.send_header('Content-Length', str(len(data)))
        self.end_headers()
        self.wfile.write(data)
    def do_GET(self):
        url = urllib.parse.urlparse(self.path)
        path = urllib.parse.parse_qs(url.query).get('path', [''])[0]
        if url.path in ('/', '/setup'):
            if url.path == '/setup': network.update(mode='setup', name='', error='')
            self.out((web / ('setup.html' if url.path == '/setup' else 'index.html')).read_text()
                     .replace('<html lang="en"', '<html lang="en" class="gel"' if style == 'gel' else '<html lang="en"', 1), kind='text/html; charset=utf-8')
        elif url.path == '/api/v1/state': self.out(state())
        elif url.path == '/api/v1/folder': self.out({'entries': card[path]}) if path in card else self.out('This folder cannot be read', 404)
        elif url.path in ('/api/v1/favorites', '/api/v1/recent'):
            paths = favorites if url.path.endswith('favorites') else recent
            self.out({'complete': True, 'entries': [{'name': p.rsplit('/', 1)[1], 'folder': False, 'from': p.rsplit('/', 1)[0]} for p in paths]})
        elif url.path == '/api/v1/search':   # complete at the third time
            global searches
            searches += 1
            words = urllib.parse.parse_qs(url.query).get('words', [''])[0].lower().split()
            self.out({'complete': searches % 3 == 0, 'entries': [{**e, 'from': f} for f in card for e in card[f] if words and all(w in e['name'].lower() for w in words)]})
        elif url.path == '/api/v1/disk': self.out(b'DOS\0' + bytes(901116), kind='application/octet-stream')
        elif url.path == '/api/v1/cover': self.out(cover(), kind='image/png')
        elif url.path == '/api/v1/log': self.out('I (300) igotek: hello <b>there</b>\n' * 40, kind='text/plain')
        elif url.path == '/api/v1/screen':   # changes its color every second
            self.out(struct.pack('<2sIIIIiiHHIIIIIIIII', b'BM', 66 + 307200, 0, 66, 40, 480, 320, 1, 16, 3, 307200, 0, 0, 0, 0,
                                 0xf800, 0x7e0, 0x1f) + struct.pack('<H', int(time.time()) * 2081 & 65535) * 153600, kind='image/bmp')
        elif url.path == '/api/v1/networks':
            self.out({'networks': [{'name': 'HomeNet', 'signal': -50, 'open': False}, {'name': 'Cafe', 'signal': -80, 'open': True}]})
        else: self.out('', 404)
    def do_POST(self):
        global joined, away, update_ends, saved_at, style
        body, length = b'', int(self.headers.get('Content-Length', 0))
        while len(body) < length:            # as slowly as the real one
            body += self.rfile.read(min(16384, length - len(body)))
            time.sleep(.05 if length > 16384 else 0)
        url = urllib.parse.urlparse(self.path)
        what = url.path.removeprefix('/api/v1/')
        if not self.headers.get('X-iGotek'): return self.out('Not allowed', 403)
        if what == 'file':
            folder, name = urllib.parse.parse_qs(url.query)['path'][0].rsplit('/', 1)
            if kept:
                time.sleep(1)
                if len(body) > kept['room']: return self.out('This disk is too large.', 413)
                kept.update(name=name, size=len(body), problem='', lost='', changed='changed' in name)
                drive.update(disks=[name], current=0)
                saved_at = time.time() + 6
                return self.out(state())
            if any(e['name'] == name for e in card[folder]): return self.out('There is already a disk with this name', 409)
            card[folder].append(D(name))
            return self.out(state())
        data = json.loads(body) if what not in ('update',) else {}
        if what == 'insert' and kept: drive.update(disks=[kept['name']], current=0)
        elif what == 'insert':
            folder, name = data['path'].rsplit('/', 1)
            names = [e['name'] for e in card[folder] if '(Disk' in e['name']] if '(Disk' in name else [name]
            drive.update(disks=names, current=names.index(name), folder=folder, path=data['path'], from_card=True)
            drive.update(changed='World' in name, favorite=data['path'] in favorites)
            if data['path'] in recent: recent.remove(data['path'])
            recent.insert(0, data['path'])
            time.sleep(.5)
        elif what == 'restore': drive.update(changed=False)
        elif what == 'favorite':
            if data['path'] in favorites: favorites.remove(data['path'])
            if data['on']: favorites.append(data['path'])
            drive['favorite'] = data['on']
        elif what == 'step' and drive['disks']: drive['current'] = (drive['current'] + data['by']) % len(drive['disks']); drive['path'] = drive['folder'] + '/' + drive['disks'][drive['current']]
        elif what == 'gotek-settings':
            print(data, flush=True)
            if not data or not set(data) <= set(options): return self.out('The Gotek does not know these settings', 409)
            options.update({k: v for k, v in data.items() if k != 'motor-delay' or v == 'ignore' or v.isdigit()})
            away = time.time() + 2
        elif what == 'online-update':
            if 'test' in data: update.update(test=data['test'], version='', gotek='')
            update.update(busy='checking' if data['what'] == 'check' else 'installing', progress=0, error='')
            update_ends = time.time() + (2 if data['what'] == 'check' else 6), data['what']
        elif what == 'name':
            host = '-'.join(''.join(c if c.isascii() and c.isalnum() else ' ' for c in data['name'].lower()).split())
            if data['name'] and not host: return self.out('The name needs letters from A to Z, or digits', 409)
            network.update(device=data['name'], host=host or 'igotek-7f3a')
        elif what == 'style': style = data['style']
        elif what == 'touch': print(data['touches'], flush=True)
        elif what == 'eject': drive.update(disks=[], current=-1, from_card=False, folder='', path='')
        elif what == 'network': joined, _ = time.time(), network.update(name=data['name'], error='')
        self.out(state())

if __name__ == '__main__':
    http.server.ThreadingHTTPServer(('localhost', int(sys.argv[1]) if len(sys.argv) > 1 else 8033), Handler).serve_forever()
