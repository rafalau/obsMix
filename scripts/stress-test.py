#!/usr/bin/env python3
"""Stress test for obsMix through its HTTP API (docs/09): an automatic operator.

Usage: scripts/stress-test.py <seconds> <seed> <result.json> <obsmix pid> [--streams]
Runs a random (seeded, repeatable) mix of what a live operator does - preview, cut, transitions,
overlays with titles, title text changes, list items, play/pause, volume, fade to black, bursts of
cuts - while recording (and with --streams: the 3 stream channels and Fullscreen on), and samples
obsMix 4 times a second: render lag (the <frames> element of the API XML), RSS, CPU, API answer
time (the API runs on the UI thread). Frames lost are matched to the actions just before them.
Run it on a copy of the project (XDG_CONFIG_HOME / XDG_DATA_HOME pointing to a copy), never on
the operator's own.
"""
import json, random, re, sys, time, threading, urllib.parse, urllib.request
import xml.etree.ElementTree as ET

API = 'http://127.0.0.1:8088/api/'
duration = float(sys.argv[1]) if len(sys.argv) > 1 else 600
seed = int(sys.argv[2]) if len(sys.argv) > 2 else 1
out = sys.argv[3] if len(sys.argv) > 3 else 'stress-result.json'
pid = int(sys.argv[4]) if len(sys.argv) > 4 else 0
rnd = random.Random(seed)


def call(function=None, **params):
    q = {} if function is None else {'Function': function}
    q.update({k: str(v) for k, v in params.items()})
    url = API + ('?' + urllib.parse.urlencode(q) if q else '')
    t = time.monotonic()
    with urllib.request.urlopen(url, timeout=10) as r:
        body = r.read()
    return body, (time.monotonic() - t) * 1000


def state():
    body, _ = call()
    return ET.fromstring(body)


root = state()
inputs = []
for i in root.find('inputs'):
    inputs.append({'number': i.get('number'), 'key': i.get('key'), 'type': i.get('type'), 'title': i.get('title'),
                   'texts': [t.get('name') for t in i.findall('text')]})
visual = [i for i in inputs if i['type'] not in ('Audio', 'AudioInput', 'Capture-Audio') and not i['type'].lower().startswith('audio')]
titles = [i for i in inputs if i['texts']]
lists = [i for i in inputs if i['type'] in ('VideoList', 'List')]
media = [i for i in inputs if i['type'] in ('Video', 'VideoList', 'List')]
audio = [i for i in inputs if i['type'].lower().startswith('audio') or i['type'] in ('Capture-Audio',)]
print('inputs', [(i['number'], i['type'], i['title']) for i in inputs], flush=True)
print('titles', [(i['number'], i['texts']) for i in titles], flush=True)

samples = []
errors = []
counts = {}
stop = threading.Event()


def sampler():
    last_cpu = None
    hz = 100
    while not stop.is_set():
        s = {'t': time.monotonic()}
        try:
            body, ms = call()
            s['api_ms'] = ms
            fr = ET.fromstring(body).find('frames')
            if fr is not None:
                s['lagged'] = int(fr.get('renderLagged'))
                s['skipped'] = int(fr.get('encodeSkipped'))
        except Exception as e:
            s['api_ms'] = None
            errors.append(('sample', str(e)))
        if pid:
            try:
                with open(f'/proc/{pid}/status') as f:
                    rss = re.search(r'VmRSS:\s+(\d+)', f.read())
                s['rss_mb'] = int(rss.group(1)) / 1024 if rss else None
                with open(f'/proc/{pid}/stat') as f:
                    fields = f.read().rsplit(')', 1)[1].split()
                cpu = int(fields[11]) + int(fields[12])
                if last_cpu:
                    s['cpu_pct'] = (cpu - last_cpu[0]) / hz / (s['t'] - last_cpu[1]) * 100
                last_cpu = (cpu, s['t'])
                with open(f'/proc/{pid}/stat') as f:
                    pass
                s['threads'] = int(fields[17])
            except FileNotFoundError:
                errors.append(('process', 'obsMix is gone'))
                stop.set()
        samples.append(s)
        stop.wait(0.25)


actions_log = []


def act(name, **p):
    counts[name] = counts.get(name, 0) + 1
    actions_log.append((time.monotonic(), name, p.get('Input', '')))
    try:
        body, ms = call(name, **p)
        if ms > 1000:
            errors.append((name, f'slow answer {ms:.0f} ms'))
    except Exception as e:
        errors.append((name, str(e)))


words = ['001', '014', 'NOME DO ANIMAL', 'OUTRO NOME', 'R$ 12.500,00', 'R$ 1.250.000,00', 'LOTE 13',
         'ÁGUA ÇÃO ÊÕ', '', 'X' * 80, 'CAVALO COM NOME MUITO MAIS LONGO DO QUE CABE NA CAIXA DO TÍTULO']


def step():
    r = rnd.random()
    target = rnd.choice(visual)['number']
    if r < 0.22:
        act('PreviewInput', Input=target)
        act(rnd.choice(['Cut', 'Fade', 'Merge', 'Wipe', 'Slide', 'Transition1', 'Transition2', 'Transition3', 'Transition4']))
    elif r < 0.32:
        act('CutDirect', Input=target)
    elif r < 0.40:
        act('PreviewInput', Input=target)
    elif r < 0.55 and titles:
        t = rnd.choice(titles)
        act(f'OverlayInput{rnd.randint(1, 4)}', Input=t['number'])
    elif r < 0.60:
        act(rnd.choice(['OverlayInputAllOff', 'OverlayInput1Out', 'OverlayInput2Out']))
    elif r < 0.75 and titles:
        t = rnd.choice(titles)
        if t['texts']:
            act('SetText', Input=t['number'], SelectedName=rnd.choice(t['texts']), Value=rnd.choice(words))
    elif r < 0.83 and lists:
        act(rnd.choice(['NextItem', 'PreviousItem']), Input=rnd.choice(lists)['number'])
    elif r < 0.90 and media:
        act(rnd.choice(['Play', 'Pause', 'PlayPause', 'Restart']), Input=rnd.choice(media)['number'])
    elif r < 0.94 and audio:
        act('SetVolume', Input=rnd.choice(audio)['number'], Value=rnd.randint(0, 100))
    elif r < 0.97:
        # A burst: an operator hammering the buttons.
        for _ in range(rnd.randint(5, 12)):
            act('CutDirect', Input=rnd.choice(visual)['number'])
            time.sleep(rnd.uniform(0.02, 0.12))
    else:
        act('FadeToBlack')
        time.sleep(rnd.uniform(0.5, 1.5))
        act('FadeToBlack')


threading.Thread(target=sampler, daemon=True).start()
act('StartRecording')
streams = '--streams' in sys.argv
if streams:
    act('FullscreenOn')
    for c in range(3):
        act('StartStreaming', Value=c)
start = time.monotonic()
next_rec_cycle = start + duration / 2
while time.monotonic() - start < duration and not stop.is_set():
    step()
    if time.monotonic() > next_rec_cycle:
        act('StopRecording')
        if streams:
            act('StopStreaming', Value=1)
            act('FullscreenOff')
        time.sleep(2)
        act('StartRecording')
        if streams:
            act('StartStreaming', Value=1)
            act('FullscreenOn')
        next_rec_cycle = float('inf')
    time.sleep(rnd.uniform(0.15, 1.2))
act('OverlayInputAllOff')
act('StopRecording')
if streams:
    for c in range(3):
        act('StopStreaming', Value=c)
    act('FullscreenOff')
time.sleep(3)
stop.set()
time.sleep(1.2)

api = [s['api_ms'] for s in samples if s.get('api_ms') is not None]
rss = [s['rss_mb'] for s in samples if s.get('rss_mb')]
cpu = [s['cpu_pct'] for s in samples if s.get('cpu_pct') is not None]
third = max(1, len(rss) // 3)
result = {
    'seconds': round(time.monotonic() - start), 'actions': counts, 'errors': errors[:50], 'error_count': len(errors),
    'api_ms': {'median': sorted(api)[len(api) // 2] if api else None, 'max': max(api) if api else None,
               'over_250': sum(1 for a in api if a > 250)},
    'rss_mb': {'first': round(sum(rss[:third]) / third, 1) if rss else None, 'last': round(sum(rss[-third:]) / third, 1) if rss else None,
               'max': max(rss) if rss else None},
    'cpu_pct': {'mean': round(sum(cpu) / len(cpu), 1) if cpu else None, 'max': round(max(cpu), 1) if cpu else None},
    'threads': {'first': samples[0].get('threads') if samples else None, 'last': samples[-1].get('threads') if samples else None},
}
# Frames lost: when, and what was done in the 1.5 s before.
lost = []
prev = None
for s in samples:
    if 'lagged' in s:
        if prev is not None and s['lagged'] > prev:
            before = [f'{n}({i})' for t, n, i in actions_log if s['t'] - 1.5 <= t <= s['t']]
            lost.append({'at': round(s['t'] - start, 1), 'frames': s['lagged'] - prev, 'actions': before})
        prev = s['lagged']
result['render_lagged'] = sum(l['frames'] for l in lost)
result['lost_events'] = lost[:80]
json.dump({'result': result, 'samples': samples, 'actions': actions_log}, open(out, 'w'))
print(json.dumps(result, indent=1, ensure_ascii=False))
