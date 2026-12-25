import {demo, loadAudio, rate} from './audio.mjs';
import {ledVisibility, scanViews} from './geometry.mjs';
import {initMicCheck} from './mic-check.mjs';
import {settingHelp} from './help.mjs';
import {closeHelp, helpButton} from './tooltips.mjs';

const $ = id => document.getElementById(id);
const updateMicCheck = initMicCheck($('micCheck'));
const clamp = (x, low, high) => Math.max(low, Math.min(x, high));
const leds = 500, prefix = leds * 12, stride = 32 + leds * 3;
const allOffsets = Array.from({length:leds}, (_,i) => i * 3);
const styles = ['Stage Show', 'BPM Orbitals', 'Fireworks', 'Spectral Fountain', 'Club Beat Sync', 'Auto Mood'];
const palettes = ['Rainbow', 'Rainbow Stripe', 'Cloud', 'Lava', 'Ocean', 'Forest', 'Party', 'Heat',
  'Retro C9', 'Blue White', 'Fairy Light', 'Red Green White', 'Red White', 'Snow', 'Holly', 'Ice'];
let {version} = await (await fetch('/build')).json();
let modes = await (await fetch('/controls')).json();
const defaults = (mode = 25) => ({
  mode, palette:0, fps:30,
  ...Object.fromEntries(modes[mode].fields.map(([k,,,v]) => [k,v]))
});
function readProgram() {
  try {
    const show = JSON.parse(localStorage.getItem('tree-preview-v1'));
    if (Array.isArray(show?.steps) && show.steps.length > 0 && show.steps.length <= 20 &&
        show.steps.every(s => Array.isArray(s) && s.length === 22 && s.every(Number.isInteger) &&
          s[0] >= 0 && s[0] !== 49 && s[0] < modes.length-1 && s[1] >= 1 && s[1] <= 600)) return show;
  } catch { /* A broken or unavailable browser store can use the built-in demo. */ }
  return null;
}
const program = readProgram();
const settings = [defaults(location.hash === '#director' ? 49 : 25), defaults(modes.length - 1)];
if (program) modes[49].duration = Math.min(600,program.steps.reduce((t,s) => t+s[1],0));
function silentLength(pair) {
  return Math.max(12, ...settings.slice(0, pair ? 2 : 1).map(s => s.mode===46 ? s["Sequence (s)"]+8 : modes[s.mode].duration || 0));
}
function silentClip(seconds = silentLength(compare)) {
  return {name:'Effect preview', format:'Silent · ' + seconds + '-second loop', silent:true,
          words:new Int32Array(rate * seconds), preview:seconds === 12 ? 1 : 0};
}
let track, map, runs = [], editing = 0, compare = false, busy = false;
let position = 0, duration = 0, start = 0, end = 0, looping = false;
let context, source, gain, origin, buffer, yaw = .32, rotating = false;
const nameOf = s => s.mode === 36 ? styles[s['Reactor Style']] : modes[s.mode].name;
const pressed = (id, on) => $(id).setAttribute('aria-pressed', on);
const error = message => {
  $('notice').hidden = !message;
  $('notice').textContent = message;
};

function dirty() {
  $('apply').disabled = busy || !track || runs.every((r,i) => JSON.stringify(r.settings) === JSON.stringify(settings[i]));
  $('pending').hidden = $('apply').disabled || track?.silent || duration <= 40;
}

$('volume').before(...helpButton($('volume'), 'Playback volume',
  'Adjusts what you hear through your speakers. The detector and the rendered lights use the original audio level.'));

let chapterButtons = [];
function markChapter(t) {
  if (!chapterButtons.length) return;
  const active = chapterButtons.findLast(({time}) => time <= t);
  for (const entry of chapterButtons) {
    if (entry === active) {
      if (!entry.button.hasAttribute('aria-current')) entry.button.setAttribute('aria-current', 'time');
    } else entry.button.removeAttribute('aria-current');
  }
}

function options() {
  chapterButtons = [];
  const s = settings[editing], root = $('options');
  closeHelp();
  root.replaceChildren();
  root.scrollTop = 0;
  $('tabs').hidden = !compare;
  pressed('editA', !editing);
  pressed('editB', editing);
  let index = 0;
  function field(name, key, input, detail, value) {
    const el = document.createElement('div'), heading = document.createElement('div');
    el.className = 'field';
    heading.className = 'heading';
    const label = document.createElement('label');
    label.htmlFor = input.id = 'setting-' + index++;
    label.textContent = name;
    heading.append(label, ...helpButton(input, name, settingHelp(s.mode, key), detail));
    if (value) heading.append(value);
    el.append(heading, input);
    return el;
  }
  const initial = defaults(s.mode);
  function select(label, key, names, values = names.map((_,i) => i)) {
    const box = document.createElement('select');
    names.forEach((n,i) => box.add(new Option(n, values[i])));
    box.value = s[key];
    box.onchange = () => {
      if (key === 'mode') {
        settings[editing] = {...defaults(+box.value), fps:s.fps, palette:s.palette};
        options();
      } else s[key] = +box.value;
      changed();
    };
    const detail = key === 'mode' ? '' : 'Default ' + names[values.indexOf(initial[key])];
    root.append(field(label, key, box, detail));
  }
  select('Effect', 'mode', modes.map(({name},i) => i + ' · ' + name));
  if (map && map.measured.length < leds) {
    const box = document.createElement('select');
    box.add(new Option('Placed (' + map.placed.length + ')', 'placed'));
    if (map.measured.length < map.placed.length)
      box.add(new Option('Measured only (' + map.measured.length + ')', 'measured'));
    if (map.placed.length < leds) box.add(new Option('All (' + leds + ')', 'all'));
    box.value = map.view;
    box.onchange = () => {
      map.view = box.value;
      draw();
    };
    root.append(field('Map view', 'mapView', box, 'Default Placed'));
  }
  if (s.mode === modes.length - 1) {
    const hint = document.createElement('p');
    hint.textContent = 'Edit simulator/custom.cpp and save to rebuild this effect.';
    root.append(hint);
  }
  if (s.mode === 49) {
    const hint=document.createElement('p');
    hint.textContent = (program ? 'Saved preview' : 'Christmas demonstration') + ' · Edit steps and overlays in Show Director. Preview is limited to ten minutes.';
    root.append(hint);
  }
  if (modes[s.mode].chapters) {
    const hint = document.createElement('p');
    hint.textContent = track?.silent
      ? 'A one-minute show with flashing effects. Jump to a scene or press Play to watch the whole loop.'
      : 'The show runs on its own clock. Choose Silent loop for the full minute and scene shortcuts.';
    root.append(hint);
  }
  if (track?.silent && modes[s.mode].audio) {
    const hint = document.createElement('p');
    hint.textContent = 'Choose Demo track or Open audio to drive this effect with music.';
    root.append(hint);
  }
  if (s.mode === 36) select('Style', 'Reactor Style', styles);
  if ([1,10,11,13,14,15,16,17,22,35,36,37].includes(s.mode)) select('Palette','palette',palettes);
  const main = ['Show Lead ms','BPM Sync','Audio Punch','Music Influence'];
  const order = k => main.includes(k) ? main.indexOf(k) : main.length;
  const fields = [...modes[s.mode].fields].sort(([a],[b]) => order(a) - order(b));
  const colors = document.createElement('div');
  colors.className = 'colors';
  for (const [key,min,max,start] of fields) {
    if (key === 'Reactor Style') continue;
    if (key === 'Overlays') {
      const group = document.createElement('div');
      group.className = 'overlay-choices';
      group.setAttribute('role','group');
      group.setAttribute('aria-label',key);
      ['Gold sparkles','Snow','Shooting stars','Embers','Bubbles','Audio waves'].forEach((name,i) => {
        const input = document.createElement('input'), label = document.createElement('label');
        input.type = 'checkbox';
        input.checked = Boolean(s[key] & (1 << i));
        input.onchange = () => {
          s[key] ^= 1 << i;
          changed();
        };
        label.append(input, name);
        group.append(label);
      });
      root.append(field(key,key,group,'Default off'));
      continue;
    }
    if (key === 'Destination') {
      const ids = Array.from({length:modes.length-1},(_,i)=>i).filter(i=>i!==46);
      select(key,key,ids.map(i=>modes[i].name),ids);
      continue;
    }
    if (key === 'Liquid style') {
      select(key,key,['Ocean','Champagne','Neon','Lava','Custom']);
      continue;
    }
    if (max === 1) {
      select(key, key, ['Off','On']);
      continue;
    }
    const input = document.createElement('input');
    if (max === 0xffffff) {
      input.type = 'color';
      input.value = '#' + s[key].toString(16).padStart(6,'0');
      input.oninput = () => { s[key] = parseInt(input.value.slice(1),16); dirty(); };
      const el = field(key, key, input, 'Default #' + start.toString(16).padStart(6,'0'));
      if (key.startsWith('Color ')) {
        if (!colors.childElementCount) root.append(colors);
        colors.append(el);
      } else root.append(el);
    } else {
      const value = document.createElement('b');
      input.type = 'range';
      input.min = min;
      input.max = max;
      input.value = s[key];
      value.textContent = s[key];
      input.oninput = () => {
        s[key] = +input.value;
        value.textContent = input.value;
        dirty();
      };
      root.append(field(key, key, input, `Range ${min}–${max} · Default ${start}`, value));
    }
    input.onchange = changed;
  }
  select('Render rate', 'fps', ['15 FPS','30 FPS','60 FPS'], [15,30,60]);
  if (track?.silent && modes[s.mode].chapters) {
    const chapters = document.createElement('div');
    chapters.className = 'chapters';
    for (const [time, name] of modes[s.mode].chapters) {
      const button = document.createElement('button');
      const stamp = document.createElement('span');
      stamp.textContent = fmt(time).slice(0,-3);
      button.append(stamp, ' ', name);
      chapterButtons.push({button, time});
      button.onclick = () => {
        if (looping && (time < start || time >= end)) {
          start = 0;
          end = duration;
          timeline();
        }
        seek(time);
      };
      chapters.append(button);
    }
    root.append(chapters);
    markChapter(now());
  }
  dirty();
}

// Short previews update on release. Replaying a whole song is explicit.
let pending;
function changed() {
  dirty();
  clearTimeout(pending);
  if (track?.silent || duration <= 40) pending = setTimeout(() => update(), 180);
}

async function render(clip, geometry, s) {
  const words = clip.words;
  const show = s.mode === 49 && program;
  const flags = (geometry ? 1 : 0) | (clip.silent ? 2 : 0) | (show ? 4 : 0);
  const extra = show ? [new Uint8Array([show.steps.length,+show.loop,+show.shuffle]),
      new Int32Array(show.steps.flat())] : [];
  const header = new Uint8Array([s.mode,s.palette,s.fps,flags]);
  const fields = modes[s.mode].fields;
  const controls = new DataView(new ArrayBuffer(fields.length * 4));
  fields.forEach(([key],i) => controls.setInt32(4*i,s[key],true));
  const body = new Blob([header, controls, ...extra, geometry?.data ?? new Uint8Array(), words],
                        {type:'application/octet-stream'});
  const response = await fetch('/render', {method:'POST', body});
  if (!response.ok) throw Error(await response.text());
  const data = await response.arrayBuffer();
  const count = Math.ceil(words.length * s.fps / rate);
  if (data.byteLength !== prefix + count * stride) throw Error('Incomplete replay. Restart the local server.');
  return {settings:s, count, xyz:new Float32Array(data,0,leds*3),
          view:new DataView(data,prefix), bytes:new Uint8Array(data,prefix)};
}

// Commit a complete pair together. On failure keep the last good take playable.
async function update(nextTrack = track, nextMap = map, pair = compare, force = false) {
  clearTimeout(pending);
  if (busy || !nextTrack) return;
  busy = true;
  const resume = !!source && nextTrack === track;
  if (nextTrack.silent && nextTrack.words.length !== silentLength(pair) * rate)
    nextTrack = silentClip(silentLength(pair));
  pause();
  error('');
  $('busy').hidden = false;
  $('busy').textContent = 'Rendering from the start…';
  $('export').disabled = $('play').disabled = true;
  document.querySelector('aside').inert = true;
  const fresh = nextTrack !== track;
  const showOptions = !runs.length || pair !== compare || nextMap !== map || force;
  try {
    const next = [];
    for (let i = 0; i < (pair ? 2 : 1); i++) {
      const s = {...settings[i]};
      const reuse = !force && !fresh && nextMap === map && JSON.stringify(runs[i]?.settings) === JSON.stringify(s);
      next.push(reuse ? runs[i] : await render(nextTrack, nextMap, s));
    }
    if (fresh) {
      track = nextTrack;
      updateMicCheck(track);
      duration = track.words.length / rate;
      buffer = new AudioBuffer({numberOfChannels:1, sampleRate:rate, length:track.words.length});
      const samples = buffer.getChannelData(0);
      let peak = 1;
      for (const word of track.words) peak = Math.max(peak, Math.abs(word));
      for (let i = 0; i < samples.length; i++) samples[i] = track.words[i] / peak * .9;
      start = 0;
      end = duration;
      looping = !!track.silent;
      pressed('loop', looping);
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
    const geometry = map ? map.name + ' · ' + map.measured.length + ' measured · ' +
      (map.placed.length - map.measured.length) + ' estimated · ' + (leds - map.placed.length) + ' missing'
      : '500 LEDs · Default spiral';
    $('info').textContent = geometry + ' · ' +
      runs.map(r => r.settings.fps + ' FPS').join(' / ') +
      (track.silent ? ' · LED colors by index' : ' · 32 kHz mono');
    $('laneLEDs').hidden = !track.silent;
    $('laneLEDs').textContent = compare ? 'A\nB' : 'A';
    $('silent').setAttribute('aria-pressed', !!track.silent);
    $('demo').setAttribute('aria-pressed', track.format.startsWith('Demo'));
    document.querySelector('main').classList.toggle('silent', !!track.silent);
    if (showOptions || fresh) options();
    resize();
  } catch (e) {
    error(e.message);
  } finally {
    busy = false;
    $('busy').hidden = true;
    $('export').disabled = $('play').disabled = !runs.length;
    document.querySelector('aside').inert = false;
    if (resume) play();
    dirty();
  }
}

$('apply').onclick = () => update();
$('compare').onclick = () => update(track, map, !compare);
$('editA').onclick = () => { editing = 0; options(); };
$('editB').onclick = () => { editing = 1; options(); };
$('copy').onclick = () => { settings[1] = {...settings[0]}; editing = 1; options(); changed(); };
$('reset').onclick = () => { settings[editing] = defaults(settings[editing].mode); options(); changed(); };
$('open').onclick = () => $('file').click();
$('map').onclick = () => $('mapFile').click();
$('clearMap').onclick = () => update(track, null);
$('demo').onclick = () => update(demo());
$('silent').onclick = () => update(silentClip());
for (const id of ['file','mapFile']) $(id).onchange = async () => {
  const file = $(id).files[0];
  $(id).value = '';
  if (!file || busy) return;
  try {
    if (id === 'file') await update(await loadAudio(file));
    else {
      if (file.size !== 12 + 8 * leds) throw Error('Choose a 500 LED map from /xyz-file.');
      const data = await file.arrayBuffer();
      const views = scanViews(data, leds);
      await update(track, {data, name:file.name, ...views, all:allOffsets, view:'placed'});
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
  draw();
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
  if (e.target.matches('input,select,summary,.help,#micCheck button') || e.altKey || e.metaKey || e.ctrlKey) return;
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
      rows.push([lane ? 'B' : 'A',Math.round(i*1000/s.fps),s.mode,'"' + nameOf(s).replaceAll('"','""') + '"',s.fps,s['Show Lead ms'],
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

const farSide = $('farSide');
farSide.before(...helpButton(farSide, 'Far-side brightness',
  'Dims LEDs behind the trunk in both previews. Zero hides them. At 100% both sides shine equally. Drag to rotate and see the other side. This only changes the camera view.',
  'Range 0–100% · Default ' + farSide.defaultValue + '%'));
farSide.oninput = () => {
  $('farValue').value = farSide.value + '%';
  draw();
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
// The silent timeline shows the actual RGB output along the wire.
// Average adjacent pixels into rows with the tip at the top.
function lightStrip(g, w, h) {
  const image = g.createImageData(w, h);
  for (let y = 0; y < h; ++y) {
    const lane = Math.floor(runs.length * y / h);
    const r = runs[lane];
    const top = leds - Math.floor(leds * (y * runs.length / h - lane));
    const bottom = Math.max(0, top - Math.ceil(leds * runs.length / h));
    for (let x = 0; x < w; ++x) {
      const t = left() + x * span() / w;
      const j = Math.min(r.count-1, Math.floor(t * r.settings.fps)) * stride + 32;
      const pixel = (y*w + x)*4;
      for (let c = 0; c < 3; ++c) {
        let sum = 0;
        for (let i = bottom; i < top; ++i) sum += r.bytes[j + 3*i + c];
        image.data[pixel+c] = 10 + 12 * Math.sqrt(sum/(top-bottom));
      }
      image.data[pixel+3] = 255;
    }
  }
  g.putImageData(image,0,0);
  if (compare) {
    g.fillStyle = '#131922';
    g.fillRect(0,h/2-1,w,2);
  }
}

function timeline() {
  const w = plot.width = wave.width, h = plot.height = wave.height;
  const g = plot.getContext('2d'), d = h / (compare ? 108 : 92);
  $('in').textContent = start ? 'In ' + fmt(start) : 'Set in';
  $('out').textContent = end < duration ? 'Out ' + fmt(end) : 'Set out';
  if (track.silent) return lightStrip(g,w,h);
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
}

function scene(g, r, lane, index) {
  const w = tree.width / runs.length, h = tree.height;
  const cx = (lane + .5)*w, scale = Math.min(h*.79, w*1.16);
  const base = h*.47 + scale*.50;
  const cos = Math.cos(yaw), sin = Math.sin(yaw);
  const rear = farSide.valueAsNumber / 100;
  const radius = Math.max(1.5,scale*.0076);
  g.save();
  g.beginPath();
  g.rect(lane*w,0,w,h);
  g.clip();
  if (!map) {
    g.strokeStyle = '#49617d55';
    for (const k of [.24,.34,.44]) {
      g.beginPath();
      g.ellipse(cx,base+scale*.012,k*scale,k*scale*.13,0,0,Math.PI*2);
      g.stroke();
    }
  }
  g.globalCompositeOperation = 'lighter';
  const rgb = r.bytes, p = r.xyz;
  const showUnlit = !modes[r.settings.mode].audio;
  const offsets = map ? map[map.view] : allOffsets;
  if (!offsets.length) {
    g.fillStyle = '#b7c8db';
    g.textAlign = 'center';
    g.font = (14 * devicePixelRatio) + 'px system-ui';
    g.fillText('No positions in this view', cx, h / 2, w * .9);
  }
  for (const i of offsets) {
    const horizontal = p[i]*cos + p[i+2]*sin;
    const z = p[i+2]*cos - p[i]*sin;
    const visibility = ledVisibility(horizontal, z, rear);
    if (!visibility) continue;
    const perspective = 1 + z*.29;
    const x = cx + scale * horizontal * perspective;
    const y = base - scale*(p[i+1] - z*.13);
    const offset = index*stride + 32 + i;
    const red = rgb[offset], green = rgb[offset+1], blue = rgb[offset+2];
    const size = radius * perspective;
    if (!(red || green || blue)) {
      if (!showUnlit) continue;
      g.globalAlpha = visibility;
      g.fillStyle = '#192531';
      g.beginPath();
      g.arc(x,y,size*.48,0,Math.PI*2);
      g.fill();
      continue;
    }
    // Shade the whole emitter, including the halo and the white center.
    const rgbText = red + ',' + green + ',' + blue;
    const halo = size * 5;
    const glow = g.createRadialGradient(x,y,0,x,y,halo);
    glow.addColorStop(0, 'rgb(' + rgbText + ')');
    glow.addColorStop(.18, 'rgb(' + rgbText + ')');
    glow.addColorStop(.24, 'rgba(' + rgbText + ',.32)');
    glow.addColorStop(.48, 'rgba(' + rgbText + ',.10)');
    glow.addColorStop(1, 'rgba(' + rgbText + ',0)');
    g.globalAlpha = visibility;
    g.fillStyle = glow;
    g.fillRect(x-halo,y-halo,2*halo,2*halo);
    g.globalAlpha = visibility * Math.max(red,green,blue) / 510;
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
    if (lane || track.silent) return;
    const j = i*stride, v = r.view;
    const tempo = v.getUint16(j,true)/100;
    $('bpm').textContent = tempo ? tempo.toFixed(1) : '—';
    $('confidence').textContent = Math.round(r.bytes[j+2]*100/255) + '%';
    $('clock').textContent = track.silent ? 'Off' : r.bytes[j+4] & 2 ? 'Beat ' + r.bytes[j+3] : 'Seeking';
    $('level').textContent = Math.round(v.getFloat32(j+8,true)) + ' / ' + Math.round(v.getFloat32(j+12,true));
    bars.forEach((bar,n) => bar.style.height = (r.bytes[j+16+n]*100/255) + '%');
  });
  markChapter(t);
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
await update(silentClip());

// Keep the current view, map, playhead and both lanes across native builds.
async function pollBuild() {
  try {
    const state = await (await fetch('/build')).json();
    $('build').textContent = state.building ? 'Building…' : state.error ? 'Build failed' :
      state.watching ? 'Watching C++' : 'Manual build';
    $('compileError').hidden = !state.error;
    $('compileError').textContent = state.error;
    if (state.version !== version && !busy && !state.building && !state.error) {
      const schema = await (await fetch('/controls')).json();
      if (busy) return;
      modes = schema;
      for (const s of settings) {
        for (const [key,lo,hi,value] of modes[s.mode].fields)
          s[key] = clamp(s[key] ?? value, lo, hi);
      }
      version = state.version;
      await update(track, map, compare, true);
    }
  } catch {
    $('build').textContent = 'Server offline';
  } finally {
    setTimeout(pollBuild, 900);
  }
}
pollBuild();
