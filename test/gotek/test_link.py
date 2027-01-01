"""Checks both ends of the link between the Gotek and iGotek:
   test_link.py <FlashFloppy source> <its out/stm32f105/prod/shugart> <stick_tool>"""
import re, subprocess, sys, tempfile, os
from concurrent.futures import ProcessPoolExecutor
import gotek_sim
from gotek_sim import Gotek

SOURCE, BUILD, TOOL = sys.argv[1:4]
STATUS = b'report = '
RAM = 64                                # KB, see Gotek


def stick(config=None, what='make'):
    d = tempfile.mkdtemp()
    args = [TOOL, what, d + '/stick.img']
    if config is not None:
        with open(d + '/cfg', 'w') as f: f.write(''.join(f'{k} = {v}\r\n' for k, v in config.items()))
        args.append(d + '/cfg')
    subprocess.run(args, check=True)
    return d + '/stick.img'


def decode(g, path):
    with open(path, 'wb') as f: f.write(g.image)
    cfg = os.path.dirname(path) + '/cfg'
    head, *rest = subprocess.run([TOOL, 'show', path] + [cfg] * os.path.exists(cfg), check=True, capture_output=True, text=True).stdout.splitlines()
    return head, dict(l.split(' = ', 1) for l in rest)


def is_status(data): return data.startswith(STATUS)


def status(data): return dict(l.split(' = ', 1) for l in data.split(b'\0')[0].decode().splitlines())


def where(data):
    s = status(data)
    return int(s['track']), int(s['side']), int(s['selected'] == 'yes')


def reports(g): return [(t, d) for t, s, d in g.writes if is_status(d)]


def factory_defaults():
    text = open(SOURCE + '/examples/FF.CFG').read()
    return dict(re.findall(r'^([a-z0-9-]+) = (.+?)\s*$', text, re.M))


def test_track_display():
    path = stick()
    g = Gotek(BUILD, path, ram_kb=RAM)
    moves = [(40, 1, 1), (41, 0, 1), (79, 1, 1), (79, 1, 0)]         # track, side, selected
    seen, moved_at = [], [None]

    def on_write(g, sector, data):
        if not is_status(data): return
        seen.append((g.time, *where(data)))
        if moved_at[0] is not None and where(data) == expected[0]:
            assert g.time - moved_at[0] < .1, 'report came late'
            moved_at[0] = None
        if moved_at[0] is None:
            if not moves: return g.stop('done')
            t, side, sel = moves.pop(0)
            g.poke('drive', bytes([t, side])); g.poke('drive', bytes([sel]), 3)
            expected[0] = (t, side, sel)
            moved_at[0] = g.time
    expected = [None]
    g.on_write = on_write
    end = g.run()
    assert end == 'done', (end, seen)
    head, settings = decode(g, path)
    chip = 'STM32F105' if RAM == 64 else 'AT32F415'
    assert head.startswith(f'version ig-test chip {chip} track 79 side 1 error 0'), head
    assert settings == factory_defaults(), set(settings.items()) ^ set(factory_defaults().items())
    return 'track display, and factory settings as in FF.CFG'


def test_pace():
    path = stick()
    g = Gotek(BUILD, path, ram_kb=RAM)

    def on_write(g, *_):
        if g.time > 5: g.stop('done')
    g.on_write = on_write
    assert g.run() == 'done'
    times = [t for t, _ in reports(g)]
    gaps = [b - a for a, b in zip(times, times[1:])]
    assert all(.9 < x < 1.1 for x in gaps), gaps
    return 'idle: one report a second'


VARIANTS = [
    {'interface': 'amiga', 'pin02': 'nchg', 'pin34': 'rdy', 'write-protect': 'yes', 'max-cyl': '82',
     'track-change': 'realtime', 'write-drain': 'eot', 'motor-delay': '120', 'chgrst': 'pa14',
     'display-type': 'oled-128x64-rotate-narrower-inverse-hflip', 'oled-font': '8x16', 'display-order': '3,0d,1',
     'rotary': 'quarter,v2,reverse', 'twobutton-action': 'rotary-fast,reverse', 'notify-volume': '7,slotnr',
     'da-report-version': '"v3.0.0.0"', 'indexed-prefix': '"AB"', 'nav-scroll-rate': '65535'},
    {'interface': 'ibmpc-hdout', 'host': 'pc98', 'pin02': 'low', 'pin34': 'ndens', 'display-type': 'lcd-20x04',
     'chgrst': 'delay-3', 'write-drain': 'realtime', 'folder-sort': 'small', 'sort-priority': 'none',
     'rotary': 'trackball', 'twobutton-action': 'htu', 'display-on-activity': 'sel', 'show-filename-ext': 'auto',
     'display-off-secs': '255', 'display-scroll-rate': '1234', 'extend-image': 'no', 'nav-loop': 'no',
     'hfe-rpm': '1023', 'hfe-step': '2', 'step-volume': '0', 'osd-display-order': '7,2', 'side-select-glitch-filter': '9'},
    {'interface': 'shugart', 'host': 'ibm-3174', 'display-type': 'oled-128x32-narrow-ztech-slow', 'rotary': 'none',
     'index-suppression': 'no', 'folder-sort': 'never', 'sort-priority': 'files', 'twobutton-action': 'eject',
     'oled-contrast': '0', 'head-settle-ms': '255', 'display-probe-ms': '0', 'osd-columns': '16'},
]


def test_settings(i):
    """What iGotek writes to FF.CFG is what the Gotek reports back."""
    want = {**factory_defaults(), **VARIANTS[i], 'nav-mode': 'native', 'image-on-startup': 'last'}
    path = stick(want)
    g = Gotek(BUILD, path, ram_kb=RAM)
    # The first report after FF.CFG was read
    count = [0]

    def on_write(g, s, d):
        if is_status(d):
            count[0] += 1
            if count[0] == 2: g.stop('done')
    g.on_write = on_write
    end = g.run()
    assert end == 'done', end
    # It restarts once to use another display type, not forever
    assert g.restarts <= 1, g.restarts
    got = decode(g, path)[1]
    assert got == want, sorted(set(got.items()) ^ set(want.items()))
    return f'settings survive the round trip ({i + 1})'


def test_off(how):
    path = stick({**factory_defaults(), 'usb-link': 'no'} if how == 'usb-link = no' else None)
    g = Gotek(BUILD, path, ram_kb=RAM)
    if how == 'ordinary drive':
        at = g.image.find(b'USBLINK SYS')
        g.image[at:at + 11] = b'OTHER   SYS'
    g.hook('floppy_handle', lambda: g.stop('done') if g.time > 4 else 0)
    assert g.run() == 'done'
    assert not reports(g), 'reported although off'
    return f'no reports: {how}'


def test_error():
    path = stick()
    g = Gotek(BUILD, path, stop_on_error=False, ram_kb=RAM)

    def on_write(g, s, d):
        if not is_status(d): return
        if status(d)['error'] != '0': return g.stop('done')
        g.disk_fails = True
        g.poke('drive', bytes([60]))       # makes it read another track
    g.on_write = on_write
    assert g.run() == 'done', g.end
    assert ' error 1' in decode(g, path)[0]
    return 'an error on the Gotek is reported'


def request(g, number, word):
    """What iGotek writes to its own sector of the link file"""
    at = g.image.find(b'USBLINK2')
    g.image[at:at + 512] = f'USBLINK2\nrequest = {number} {word}\n'.encode().ljust(512, b'\0')


def in_use(g, on): g.poke('drive', bytes([on]), 3)


def test_requests():
    """Eject and insert, without plugging the stick in again"""
    path = stick()
    g = Gotek(BUILD, path, ram_kb=RAM)
    mounts, delays, asked = [], [], [0.0]
    g.u.hook_add(gotek_sim.UC_HOOK_CODE, lambda *_: mounts.append(g.time), None, g.sym['floppy_insert'], g.sym['floppy_insert'])
    request(g, 7, 'eject')                 # was there before, so it does not count
    # When, what we do then, and the report that must follow
    steps = [(None, ('7', 'no')),
             (lambda: request(g, 8, 'eject'), ('8', 'yes')), (lambda: request(g, 9, 'insert'), ('9', 'no')),
             (lambda: request(g, 10, 'nonsense'), ('10', 'no')), (lambda: request(g, 11, 'eject'), ('11', 'yes')),
             (lambda: request(g, 12, 'eject'), ('12', 'yes')), (lambda: request(g, 1, 'insert'), ('1', 'no'))]
    since = [0.0]

    def on_write(g, s, d):
        if not is_status(d): return
        now = status(d)['request'], status(d)['ejected']
        want = steps[0][1]
        if now != want:
            assert g.time - since[0] < 1, (now, want)
            return
        if since[0]: delays.append(g.time - since[0])
        since[0] = 0.0
        if g.time < asked[0] + 2.5: return  # must stay like this
        steps.pop(0)
        if not steps: return g.stop('done')
        steps[0][0]()
        since[0] = asked[0] = g.time
    g.on_write = on_write
    end = g.run(60)
    assert end == 'done', (end, [want for _, want in steps])
    assert len(mounts) == 3, mounts         # the disk itself was put in again after each "insert"
    return f'eject and insert without a new connection, after {min(d for d in delays if d):.2f} s'


def test_reload():
    """Another disk and other settings, without plugging the stick in again"""
    g = Gotek(BUILD, stick(), ram_kb=RAM)
    want = {**factory_defaults(), 'step-volume': '3', 'nav-mode': 'native', 'image-on-startup': 'last'}
    with open(stick(want, 'make-other'), 'rb') as f: other = f.read()
    new, mounts, asked = [None], [], [0.0]
    g.u.hook_add(gotek_sim.UC_HOOK_CODE, lambda *_: mounts.append(b'Another disk' in g.ram('cfg', 800)), None,
                 g.sym['floppy_insert'], g.sym['floppy_insert'])

    def on_write(g, s, d):
        if not is_status(d): return
        now = status(d)
        if new[0] is None and now['request'] == '0' and g.time > 1 and not asked[0]:
            assert now['reload'] == 'no'
            request(g, 1, 'reload'); asked[0] = g.time      # not while the disk is in
        elif now['request'] == '1':
            assert now['reload'] == 'no' and now['ejected'] == 'no'
            request(g, 2, 'eject')
        elif now['request'] == '2' and now['ejected'] == 'yes':
            request(g, 3, 'reload'); asked[0] = g.time
        elif now['request'] == '3':
            assert now['reload'] == 'yes' and now['ejected'] == 'yes'
            g.image[:] = other
            new[0] = g.time
        elif new[0] and now['ejected'] == 'no' and len(mounts) == 2 and g.time > new[0] + 2:
            assert now['reload'] == 'no' and now['request'] == '0' and now['error'] == '0'
            return g.stop('done')
    g.on_write = on_write
    assert g.run(60) == 'done', (g.end, mounts, new)
    assert mounts == [False, True] and not g.restarts, (mounts, g.restarts)
    settings = {}
    at = g.image.find(b'USBLINK2') + 1024
    for l in bytes(g.image[at:at + 3072]).split(b'\0')[0].decode().splitlines(): settings.update([l.split(' = ', 1)])
    assert settings == want, set(settings.items()) ^ set(want.items())
    first = next(t for t, s, d in g.writes if t > new[0])
    return f'another disk and other settings without a new connection, first report after {first - new[0]:.2f} s'


def test_starts_ejected():
    """The disk was ejected when the power went: it stays out until somebody wants it"""
    g = Gotek(BUILD, stick(what='make-ejected'), ram_kb=RAM)
    mounts, asked = [], [0.0]
    g.u.hook_add(gotek_sim.UC_HOOK_CODE, lambda *_: mounts.append(g.time), None, g.sym['floppy_insert'], g.sym['floppy_insert'])

    def on_write(g, s, d):
        if not is_status(d): return
        now = status(d)
        assert now['error'] == '0'
        if not asked[0]:
            assert now['ejected'] == 'yes' and not mounts, (now, mounts)
            if g.time > 3: request(g, 1, 'insert'); asked[0] = g.time
        elif now['ejected'] == 'no' and mounts: return g.stop('done')
        assert not asked[0] or g.time < asked[0] + 1
    g.on_write = on_write
    assert g.run(60) == 'done', (g.end, mounts)
    return 'starts ejected, and inserts when asked to'


def test_request_waits():
    """The Amiga is not disturbed: we wait until it is done"""
    path = stick()
    g = Gotek(BUILD, path, ram_kb=RAM)
    state, reads = ['start'], []
    read = g._read

    def on_read():
        if g.arg(2) == g.image.find(b'USBLINK2') // 512 and state[0] == 'busy': reads.append(g.time)
        return read()
    g.on_read = on_read

    def on_write(g, s, d):
        if not is_status(d): return
        ejected = status(d)['ejected'] == 'yes'
        if state[0] == 'start' and g.time > 1:
            in_use(g, 1); state[:] = 'wait', g.time
        elif state[0] == 'wait' and status(d)['selected'] == 'yes':
            state[:] = 'busy', g.time
            request(g, 1, 'eject')
        elif state[0] == 'busy' and g.time > state[1] + 3:
            assert not reads, 'looked for requests while the drive was in use'
            in_use(g, 0); state[:] = 'free', g.time
        elif state[0] == 'free' and ejected:
            return g.stop('done')
        assert not ejected, state
        assert state[0] != 'free' or g.time < state[1] + 1, 'too late'
    g.on_write = on_write
    assert g.run(60) == 'done', (g.end, state)
    return 'a request waits until the Amiga is done'


def test_button():
    """The user ejects on the Gotek, and iGotek hears of it"""
    path = stick()
    g = Gotek(BUILD, path, ram_kb=RAM)
    state = ['start', 0.0]
    # Lets go when the disk is out. It tells nothing while a button is held
    g.u.hook_add(gotek_sim.UC_HOOK_CODE, lambda *_: g.poke('buttons', b'\0'), None, g.sym['floppy_cancel'], g.sym['floppy_cancel'])

    def on_write(g, s, d):
        if not is_status(d): return
        ejected = status(d)['ejected'] == 'yes'
        if state[0] == 'start' and g.time > 1:
            assert not ejected
            g.poke('buttons', b'\4'); state[:] = 'pressed', g.time
        elif state[0] == 'pressed' and ejected:
            state[:] = 'released', g.time
        elif state[0] == 'released':
            assert ejected
            if g.time > state[1] + 2: return g.stop('done')
        assert state[0] != 'pressed' or g.time < state[1] + 1, 'not reported'
    g.on_write = on_write
    assert g.run(60) == 'done', (g.end, state)
    return 'eject by button is reported'


def call(ram_kb, job):
    global RAM
    RAM = ram_kb
    return f'{ram_kb} KB: {job[0](*job[1:])}'


if __name__ == '__main__':
    jobs = [(test_track_display,), (test_pace,), (test_error,), (test_requests,), (test_reload,), (test_starts_ejected,), (test_request_waits,), (test_button,), (test_off, 'usb-link = no'), (test_off, 'ordinary drive')]
    jobs += [(test_settings, i) for i in range(len(VARIANTS))]
    failed = 0
    with ProcessPoolExecutor(8) as pool:
        for job, f in [((ram_kb, *j), pool.submit(call, ram_kb, j)) for ram_kb in (64, 32) for j in jobs]:
            try: print('ok  ', f.result())
            except Exception as e:
                failed += 1
                print('FAIL', job[0], 'KB:', job[1].__name__, *job[2:], type(e).__name__, str(e)[:1200])
    sys.exit(failed > 0)
