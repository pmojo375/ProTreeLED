"""Inline the browser renderer and its assets into a single offline file."""
from pathlib import Path
from base64 import b64encode
from subprocess import check_output
from os import environ
import json

src = Path(__file__).resolve().parent
sim = src.parent
out = sim / 'build' / 'phone'
fl = Path(environ.get('FASTLED_DIR', '../.pio/libdeps/um_pros3/FastLED'))
html = (src / 'index.html').read_text()
# Include the shared local-file decoder only. Pocket Studio has no demo audio.
audio, marker, _ = (sim / 'audio.mjs').read_text().partition('export function demo(')
if not marker:
    raise ValueError('Check the boundary of the shared audio decoder')
audio = audio.rsplit('\n}', 1)[0].replace('export ', '') + '\n}\n'
fields = json.loads(check_output([sim/'build/replay', '--controls']))[:-1]
show = json.loads(check_output([sim/'build/replay', '--stage']))
assert len(fields) == len(show['modes']) and fields[-1]['name'] == 'Blizzard'
pieces = {
    'STYLE': (src/'style.css').read_text(),
    'SCHEMA': json.dumps(fields,separators=(',',':')),
    'DEMO': json.dumps(show['demo'],separators=(',',':')),
    'WASM': b64encode((out/'tree.wasm').read_bytes()).decode(),
    'AUDIO': audio,
    'CODE': (src/'engine.js').read_text() + (src/'app.js').read_text()
}
for name, code in pieces.items():
    html = html.replace('/*'+name+'*/', code)
licenses = '\n'.join([ (fl/'LICENSE').read_text(), 'CQ kernel · Copyright 2020 Kenny Peng',
    (fl/'src/third_party/cq_kernel/LICENSE').read_text(), (src/'KISS-FFT-LICENSE').read_text(),
    (src/'WASI-NOTICES').read_text()])
html = html.replace('<!--LICENSES-->','<!--\n'+licenses.replace('--','—')+'\n-->')
(out/'ProTree-Pocket.html').write_text(html, encoding='utf-8')
