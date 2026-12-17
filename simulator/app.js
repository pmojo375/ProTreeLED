import {demo, loadAudio, rate} from './audio.mjs';

const $ = id => document.getElementById(id);
const clamp = (x, low, high) => Math.max(low, Math.min(x, high));
const leds = 500, prefix = leds * 12, stride = 32 + leds * 3;
const styles = ['Stage Show', 'BPM Orbitals', 'Fireworks', 'Spectral Fountain', 'Club Beat Sync', 'Auto Mood'];
const modes = ['Audio Playground', 'Music Reactor', 'Spectrum Aurora'];
const palettes = ['Rainbow', 'Rainbow Stripe', 'Cloud', 'Lava', 'Ocean', 'Forest', 'Party', 'Heat',
  'Retro C9', 'Blue White', 'Fairy Light', 'Red Green White', 'Red White', 'Snow', 'Holly', 'Ice'];
const schema = await (await fetch('/controls')).json();
const defaults = () => ({mode:36, palette:0, fps:30, ...Object.fromEntries(schema.map(([k,,v]) => [k,v]))});
const settings = [defaults(), {...defaults(), 'Reactor Style':1}];
let track, map, runs = [], editing = 0, compare = false, busy = false;
let position = 0, duration = 0, start = 0, end = 0, looping = false;
let context, source, gain, origin, buffer, yaw = .32, rotating = false;
const nameOf = s => s.mode === 36 ? styles[s['Reactor Style']] : modes[s.mode - 35];
const pressed = (id, on) => $(id).setAttribute('aria-pressed', on);
const error = message => {
  $('notice').hidden = !message;
  $('notice').textContent = message;
};

function dirty() {
  $('apply').disabled = busy || !track || runs.every((r,i) => JSON.stringify(r.settings) === JSON.stringify(settings[i]));
}

function options() {
  const s = settings[editing], root = $('options');
  root.replaceChildren();
  $('tabs').hidden = !compare;
  pressed('editA', !editing);
  pressed('editB', editing);
  function select(label, key, names, values = names.map((_,i) => i)) {
    const el = document.createElement('label'), box = document.createElement('select');
    names.forEach((n,i) => box.add(new Option(n, values[i])));
    box.value = s[key];
    box.onchange = () => {
      s[key] = +box.value;
      if (key === 'mode') options();
      dirty();
    };
    el.append(label, box);
    root.append(el);
  }
  select('Mode', 'mode', modes, [35,36,37]);
  if (s.mode === 36) select('Style', 'Reactor Style', styles);
  select('Palette', 'palette', palettes);
  const more = document.createElement('details');
  more.innerHTML = '<summary>More controls</summary>';
  const main = ['Show Lead ms','BPM Sync','Audio Punch','Music Influence'];
  for (const key of [...main, ...schema.map(([k]) => k).filter(k => !main.includes(k))]) {
    if (key === 'Reactor Style' || key === 'Reactor Layers') continue;
    if (s.mode !== 36 && (key.endsWith(' Level') || key === 'Music Influence')) continue;
    if (s.mode === 35 && (key === 'BPM Sync' || key === 'Show Lead ms')) continue;
    const [,max] = schema.find(([k]) => k === key);
    const el = document.createElement('label'), value = document.createElement('b');
    const slider = document.createElement('input');
    slider.type = 'range';
    slider.max = max;
    slider.value = s[key];
    value.textContent = s[key];
    slider.oninput = () => {
      s[key] = +slider.value;
      value.textContent = slider.value;
      dirty();
    };
    el.append(value, key, slider);
    (main.includes(key) ? root : more).append(el);
  }
  root.append(more);
  select('Render rate', 'fps', ['15 FPS','30 FPS','60 FPS'], [15,30,60]);
  dirty();
}

async function render(words, geometry, s) {
  const header = new Uint8Array([s.mode,s.palette,s.fps,+!!geometry,...schema.map(([key]) => s[key])]);
  const body = new Blob([header, geometry?.data ?? new Uint8Array(), words], {type:'application/octet-stream'});
  const response = await fetch('/render', {method:'POST', body});
  if (!response.ok) throw Error(await response.text());
  const data = await response.arrayBuffer();
  const count = Math.ceil(words.length * s.fps / rate);
  if (data.byteLength !== prefix + count * stride) throw Error('Incomplete replay. Restart the local server.');
  return {settings:s, count, xyz:new Float32Array(data,0,leds*3),
          view:new DataView(data,prefix), bytes:new Uint8Array(data,prefix)};
}

// Commit a complete pair together. On failure keep the last good take playable.
async function update(nextTrack = track, nextMap = map, pair = compare) {
  if (busy || !nextTrack) return;
  busy = true;
  pause();
  error('');
  $('busy').hidden = false;
  $('busy').textContent = 'Rendering from the start…';
  $('export').disabled = $('play').disabled = true;
  document.querySelector('aside').inert = true;
  const fresh = nextTrack !== track;
  try {
    const next = [];
    for (let i = 0; i < (pair ? 2 : 1); i++) {
      const s = {...settings[i]};
      const reuse = !fresh && nextMap === map && JSON.stringify(runs[i]?.settings) === JSON.stringify(s);
      next.push(reuse ? runs[i] : await render(nextTrack.words, nextMap, s));
    }
    if (fresh) {
      track = nextTrack;
      duration = track.words.length / rate;
      buffer = new AudioBuffer({numberOfChannels:1, sampleRate:rate, length:track.words.length});
      const samples = buffer.getChannelData(0);
      let peak = 1;
      for (const word of track.words) peak = Math.max(peak, Math.abs(word));
      for (let i = 0; i < samples.length; i++) samples[i] = track.words[i] / peak * .9;
      start = 0;
      end = duration;
      looping = false;
      pressed('loop', false);
      position = track.preview ?? 0;
    }
    runs = next;
    map = nextMap;
    compare = pair;
    if (!compare) editing = 0;
    pressed('compare', compare);
    $('labelA').textContent = 'A   /   ' + nameOf(runs[0].settings);
    $('labelB').hidden = $('laneB').hidden = !pair;
    if (pair) $('labelB').textContent = 'B   /   ' + nameOf(runs[1].settings);
    $('wave').style.height = pair ? '108px' : '92px';
    $('track').textContent = track.name;
    $('format').textContent = track.format;
    $('clearMap').hidden = !map;
    $('info').textContent = '500 LEDs · ' + (map?.name ?? 'Default spiral') + ' · ' +
      runs.map(r => r.settings.fps + ' FPS').join(' / ') + ' · 16 kHz mono';
    options();
    resize();
  } catch (e) {
    error(e.message);
  } finally {
    busy = false;
    $('busy').hidden = true;
    $('export').disabled = $('play').disabled = !runs.length;
    document.querySelector('aside').inert = false;
    dirty();
  }
}

$('apply').onclick = () => update();
$('compare').onclick = () => update(track, map, !compare);
$('editA').onclick = () => { editing = 0; options(); };
$('editB').onclick = () => { editing = 1; options(); };
$('copy').onclick = () => { settings[1] = {...settings[0]}; editing = 1; options(); };
$('reset').onclick = () => { settings[editing] = defaults(); options(); };
$('open').onclick = () => $('file').click();
$('map').onclick = () => $('mapFile').click();
$('clearMap').onclick = () => update(track, null);
$('demo').onclick = () => update(demo());
for (const id of ['file','mapFile']) $(id).onchange = async () => {
  const file = $(id).files[0];
  $(id).value = '';
  if (!file || busy) return;
  try {
    if (id === 'file') await update(await loadAudio(file));
    else {
      if (file.size !== 12 + 8 * leds) throw Error('Choose a 500 LED map from /xyz-file.');
      await update(track, {data:await file.arrayBuffer(), name:file.name});
    }
  } catch (e) { error(e.message); }
};

// The audio device is the master clock. Seeking only selects cached frames.
function now() {
  if (!source) return position;
  const stamp = context.getOutputTimestamp?.();
  const t = stamp?.performanceTime ? stamp.contextTime + (performance.now() - stamp.performanceTime) / 1000
                                   : context.currentTime;
  const elapsed = Math.max(position, t - origin);
  return looping && elapsed >= end ? start + (elapsed - end) % (end - start) : Math.min(duration,elapsed);
}
function pause() {
  if (!source) return;
  position = now();
  source.stop();
  source.disconnect();
  source = null;
  $('play').classList.remove('playing');
  $('play').setAttribute('aria-label','Play');
}
function play() {
  if (!buffer || busy) return;
  if (!context) {
    context = new AudioContext();
    gain = context.createGain();
    gain.connect(context.destination);
    gain.gain.value = $('volume').value / 100;
  }
  context.resume();
  if (looping && (position < start || position >= end)) position = start;
  if (position >= duration) position = 0;
  source = context.createBufferSource();
  source.buffer = buffer;
  source.loop = looping;
  source.loopStart = start;
  source.loopEnd = end;
  source.connect(gain);
  origin = context.currentTime - position;
  source.start(0, position);
  $('play').classList.add('playing');
  $('play').setAttribute('aria-label','Pause');
}
function seek(t, resume = !!source) {
  pause();
  position = looping ? clamp(t, start, end) : clamp(t, 0, duration);
  if (resume) play();
  draw();
}
function step(direction) {
  if (!runs.length) return;
  const fps = runs[0].settings.fps;
  seek((Math.floor(now() * fps + 1e-6) + direction) / fps, false);
}
$('volume').oninput = () => { if (gain) gain.gain.value = $('volume').value / 100; };
$('play').onclick = () => source ? pause() : play();
$('start').onclick = () => seek(looping ? start : 0);
$('prev').onclick = () => step(-1);
$('next').onclick = () => step(1);
for (const id of ['in','out','loop']) $(id).onclick = () => {
  if (!runs.length) return;
  const resume = !!source;
  pause();
  if (id === 'in') { start = position < duration ? position : 0; if (start >= end) end = duration; }
  if (id === 'out') { end = position || duration; if (end <= start) start = 0; }
  if (id === 'loop') looping = !looping;
  pressed('loop', looping);
  if (looping && (position < start || position >= end)) position = start;
  if (resume) play();
  timeline();
  draw();
};
document.onkeydown = e => {
  if (e.target.matches('input,select,summary') || e.altKey || e.metaKey || e.ctrlKey) return;
  if (e.code === 'Space') $('play').click();
  else if (e.key === 'ArrowLeft') step(-1);
  else if (e.key === 'ArrowRight') step(1);
  else return;
  e.preventDefault();
};

$('export').onclick = () => {
  const rows = ['show,time_ms,mode,style,fps,lead_ms,bpm,confidence,beat,clock_active,clock_tick,show_cue,kick,snare,silent,rms,floor'];
  runs.forEach(({count,settings:s,view:v,bytes:b},lane) => {
    for (let i = 0; i < count; i++) {
      const j = i*stride, flags = b[j+4], hits = v.getUint16(j+6,true);
      rows.push([lane ? 'B' : 'A',Math.round(i*1000/s.fps),s.mode,nameOf(s),s.fps,s['Show Lead ms'],
        v.getUint16(j,true)/100,(b[j+2]/255).toFixed(3),b[j+3],(flags>>1)&1,(hits>>12)&1,
        b[j+5],(hits>>1)&1,(hits>>2)&1,flags&1,v.getFloat32(j+8,true),v.getFloat32(j+12,true)].join(','));
    }
  });
  const a = document.createElement('a');
  a.download = 'protree-replay.csv';
  a.href = URL.createObjectURL(new Blob([rows.join('\n')], {type:'text/csv'}));
  a.click();
  setTimeout(() => URL.revokeObjectURL(a.href), 1000);
};

const tree = $('tree'), wave = $('wave'), plot = document.createElement('canvas');
const bars = Array.from({length:16}, () => $('bands').appendChild(document.createElement('i')));
const fmt = t => Math.floor(t / 60) + ':' + (Math.floor(t * 100) % 6000 / 100).toFixed(2).padStart(5,'0');
function resize() {
  if (!runs.length) return;
  for (const canvas of [tree,wave]) {
    const rect = canvas.getBoundingClientRect(), scale = Math.min(2,devicePixelRatio);
    canvas.width = rect.width * scale;
    canvas.height = rect.height * scale;
  }
  timeline();
  draw();
}
new ResizeObserver(resize).observe($('stage'));

// Zoom to the loop so individual cues stay readable on a ten-minute take.
const left = () => looping ? start : 0;
const span = () => looping ? end - start : duration;
const fraction = t => (t-left())/span();
function timeline() {
  const w = plot.width = wave.width, h = plot.height = wave.height;
  const g = plot.getContext('2d'), d = h / (compare ? 108 : 92);
  const samples = buffer.getChannelData(0);
  g.fillStyle = looping ? '#244136' : '#162536';
  g.fillRect(w * fraction(start), 0, w * (end-start) / span(), h);
  g.fillStyle = '#88accf';
  const sample = x => (left() + x * span() / w) * rate;
  for (let x = 0; x < w; ++x) {
    let peak = 0;
    for (let i = Math.floor(sample(x)); i < Math.min(samples.length,sample(x+1)); i++)
      peak = Math.max(peak,Math.abs(samples[i]));
    const height = Math.max(1, Math.sqrt(peak) * 54 * d);
    g.fillRect(x,30*d-height/2,1,height);
  }
  function tick(x,y,color) {
    g.fillStyle = color;
    g.fillRect(x,y*d,2*d,11*d);
  }
  runs.forEach((r,lane) => {
    for (let i = 0; i < r.count; i++) {
      const x = w * fraction(i / r.settings.fps);
      if (!lane && (r.view.getUint16(i*stride+6,true) & 4096)) tick(x,62,'#9badc3');
      if (r.bytes[i*stride+5]) tick(x,78+16*lane,lane ? '#ffc678' : '#66edc0');
    }
  });
  g.fillStyle = '#a5d8ff';
  for (const t of [start,end]) g.fillRect(w*fraction(t),0,1,h);
  $('in').textContent = start ? 'In ' + fmt(start) : 'Set in';
  $('out').textContent = end < duration ? 'Out ' + fmt(end) : 'Set out';
}

function scene(g, r, lane, index) {
  const w = tree.width / runs.length, h = tree.height;
  const cx = (lane + .5)*w, scale = Math.min(h*.79, w*1.16);
  const base = h*.47 + scale*.50;
  const cos = Math.cos(yaw), sin = Math.sin(yaw);
  const radius = Math.max(1.5,scale*.0076);
  g.save();
  g.beginPath();
  g.rect(lane*w,0,w,h);
  g.clip();
  g.strokeStyle = '#49617d55';
  for (const k of [.24,.34,.44]) {
    g.beginPath();
    g.ellipse(cx,base+scale*.012,k*scale,k*scale*.13,0,0,Math.PI*2);
    g.stroke();
  }
  g.globalCompositeOperation = 'lighter';
  const rgb = r.bytes, p = r.xyz;
  for (let i = 0; i < leds*3; i+=3) {
    const z = p[i+2]*cos - p[i]*sin;
    const perspective = 1 + z*.29;
    const x = cx + scale * (p[i]*cos + p[i+2]*sin)*perspective;
    const y = base - scale*(p[i+1] - z*.13);
    const offset = index*stride + 32 + i;
    const red = rgb[offset], green = rgb[offset+1], blue = rgb[offset+2];
    const size = radius * perspective;
    if (!(red || green || blue)) {
      g.fillStyle = '#192531';
      g.fillRect(x-size*.45,y-size*.45,size,size);
      continue;
    }
    g.fillStyle = 'rgb(' + red + ',' + green + ',' + blue + ')';
    const depth = .77 + z*.65;
    for (const [factor,opacity] of [[5,.05],[2.4,.16],[1,1]]) {
      g.globalAlpha = Math.min(1, depth * opacity);
      g.beginPath();
      g.arc(x,y,size*factor,0,Math.PI*2);
      g.fill();
    }
    g.globalAlpha = Math.max(red,green,blue) / 510;
    g.fillStyle = 'white';
    g.beginPath();
    g.arc(x,y,size*.55,0,Math.PI*2);
    g.fill();
  }
  g.restore();
}
function draw() {
  if (!runs.length) return;
  const t = now();
  const g = tree.getContext('2d');
  g.clearRect(0,0,tree.width,tree.height);
  if (compare) {
    g.fillStyle = '#283241';
    g.fillRect(tree.width/2,0,1,tree.height);
  }
  runs.forEach((r,lane) => {
    const i = Math.min(r.count-1, Math.floor(t*r.settings.fps + 1e-6));
    scene(g,r,lane,i);
    if (lane) return;
    const j = i*stride, v = r.view;
    const tempo = v.getUint16(j,true)/100;
    $('bpm').textContent = tempo ? tempo.toFixed(1) : '—';
    $('confidence').textContent = Math.round(r.bytes[j+2]*100/255) + '%';
    $('clock').textContent = r.bytes[j+4] & 2 ? 'Beat ' + r.bytes[j+3] : 'Seeking';
    $('level').textContent = Math.round(v.getFloat32(j+8,true)) + ' / ' + Math.round(v.getFloat32(j+12,true));
    bars.forEach((bar,n) => bar.style.height = (r.bytes[j+16+n]*100/255) + '%');
  });
  $('time').textContent = fmt(t) + ' / ' + fmt(duration);
  const graph = wave.getContext('2d');
  graph.clearRect(0,0,wave.width,wave.height);
  graph.drawImage(plot,0,0);
  graph.fillStyle = 'white';
  graph.fillRect(Math.min(wave.width-2,wave.width*fraction(t)),0,2,wave.height);
}

let resumeAfterSeek = false;
const scrub = e => {
  const rect = wave.getBoundingClientRect();
  seek(left() + span()*(e.clientX-rect.left)/rect.width,false);
};
wave.onpointerdown = e => {
  resumeAfterSeek = !!source;
  wave.setPointerCapture(e.pointerId);
  scrub(e);
};
wave.onpointermove = e => { if (wave.hasPointerCapture(e.pointerId)) scrub(e); };
wave.onlostpointercapture = () => { if (resumeAfterSeek) play(); };
let previousX;
tree.onpointerdown = e => { previousX = e.clientX; tree.setPointerCapture(e.pointerId); };
tree.onpointermove = e => {
  if (!tree.hasPointerCapture(e.pointerId)) return;
  yaw += (e.clientX - previousX) * .012;
  previousX = e.clientX;
  draw();
};
$('rotate').onclick = () => { rotating = !rotating; pressed('rotate',rotating); };
$('center').onclick = () => { yaw = .32; rotating = false; pressed('rotate',false); draw(); };
let last = 0;
function animate(ms) {
  if (source || rotating) {
    if (rotating) yaw += Math.min(50, ms-last)*.00035;
    if (source && now() >= duration) pause();
    draw();
  }
  last = ms;
  requestAnimationFrame(animate);
}
requestAnimationFrame(animate);
await update({...demo(),preview:8});
