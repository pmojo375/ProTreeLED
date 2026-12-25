import test from 'node:test';
import assert from 'node:assert/strict';
import {execFileSync} from 'node:child_process';
import {fileURLToPath} from 'node:url';
import {demo, loadAudio, recorderWords, rate} from './audio.mjs';
import {ledVisibility, scanViews} from './geometry.mjs';
import {micCheck} from './mic-check.mjs';
import {settingHelp} from './help.mjs';
import {pack} from '../data/spatial-core.mjs';

const exe = fileURLToPath(new URL('./build/replay', import.meta.url));
const schema = JSON.parse(execFileSync(exe, ['--controls']));
const prefix = 6000, stride = 1532;

test('every native setting and preview control has help for its effect', () => {
  schema.forEach(({name, fields}, mode) => {
    for (const key of ['mode', 'palette', 'fps', 'mapView', ...fields.map(([key]) => key)]) {
      assert.ok(settingHelp(mode, key)?.trim(), `Missing help for ${name} / ${key}`);
    }
  });
  assert.match(settingHelp(25, 'Width'), /spiral/);
  assert.match(settingHelp(27, 'Width'), /snowflake/);
});

function run(words, {fps=30, mode=36, style=0, map, silent=false, changes={}, program} = {}) {
  const fields = schema[mode].fields;
  const values = Buffer.alloc(4 * fields.length);
  fields.forEach(([name,,,v],i) =>
    values.writeInt32LE(changes[name] ?? (name === 'Reactor Style' ? style : v), i * 4));
  const input = Buffer.concat([
    Buffer.from([mode, 0, fps, +!!map | (silent ? 2 : 0) | (program ? 4 : 0)]), values,
    ...(program ? [Buffer.from([program.steps.length,+program.loop,+program.shuffle]),
      Buffer.from(Int32Array.from(program.steps.flat()).buffer)] : []),
    Buffer.from(map ?? []),
    Buffer.from(words.buffer, words.byteOffset, words.byteLength)
  ]);
  const data = execFileSync(exe, {input, maxBuffer: 8*1024*1024, stdio:['pipe','pipe','pipe']});
  assert.equal(data.length, prefix + Math.ceil(words.length * fps / rate) * stride);
  return data;
}

test('mic check measures unnormalized recorder samples and persistent hum', () => {
  const words = new Int32Array(rate*10);
  // Stable 120 Hz tone plus a louder, brief 1 kHz event. The latter
  // should not be reported as persistent.
  for (let i = 0; i < words.length; ++i) {
    const t = i/rate;
    words[i] = Math.round(1000*Math.sin(2*Math.PI*120*t) +
      (t < .25 ? 4000*Math.sin(2*Math.PI*1000*t) : 0)) << 8;
  }
  const original = words.slice();
  const result = micCheck(words);
  assert.deepEqual(words,original);
  assert.ok(Math.abs(result.strongest.hz-120) < .5);
  const tone = result.tones.find(t => t.hz === 120);
  assert.ok(tone.contrast > 20);
  const expected = 20*Math.log10(1000/Math.SQRT2/2**23);
  assert.ok(Math.abs(tone.level-expected) < .25);
  const louder = micCheck(words.map(v => v*2));
  assert.ok(Math.abs(louder.level-result.level-6.02) < .01);
});

test('mic check skips tone estimates on short or silent input', () => {
  const silent = micCheck(new Int32Array(rate*10));
  assert.equal(silent.rms,0);
  assert.equal(silent.tones.length,0);
  const short = micCheck(Int32Array.of(0,2**28,0,-(2**28)));
  assert.equal(short.tones.length,0);
  assert.ok(Math.abs(short.peak + 18.06) < .01);
});

function recorderWav(expected, hz) {
  const wav = new ArrayBuffer(44 + expected.length * 3);
  const data = Buffer.from(wav);
  data.write('RIFF');
  data.writeUInt32LE(wav.byteLength - 8, 4);
  data.write('WAVEfmt ', 8);
  data.writeUInt32LE(16, 16);
  data.writeUInt16LE(1, 20);
  data.writeUInt16LE(1, 22);
  data.writeUInt32LE(hz, 24);
  data.writeUInt32LE(hz * 3, 28);
  data.writeUInt16LE(3, 32);
  data.writeUInt16LE(24, 34);
  data.write('data', 36);
  data.writeUInt32LE(expected.length * 3, 40);
  expected.forEach((v,i) => data.writeIntLE(v,44 + i*3,3));
  return wav;
}

test('32 kHz capture retains treble and full-rate audio reaches Music Reactor', async () => {
  assert.equal(rate, 32000);
  const input = Array.from({length:32000}, (_,i) => Math.round(4000*Math.sin(2*Math.PI*12000*i/32000)));
  const clip = await loadAudio(new Blob([recorderWav(input, 32000)]));
  assert.equal(clip.exact, true);
  assert.deepEqual(clip.words, Int32Array.from(input, v => v * 256));
  const frames = run(clip.words);
  assert.equal(frames.length, prefix + 30 * stride);
  assert.ok(Math.abs(frames.readFloatLE(prefix + stride + 8) - 4000/Math.SQRT2) < 1);
});

test('older 16 kHz WAVs keep timing, original sample values and mic level', async () => {
  const input = Array.from({length:16000}, (_,i) => Math.round(5000*Math.sin(2*Math.PI*1000*i/16000)));
  const clip = await loadAudio(new Blob([recorderWav(input, 16000)]));
  assert.equal(clip.words.length, rate);
  assert.equal(clip.exact, true);
  for (let i = 12; i < input.length-12; ++i) {
    assert.equal(clip.words[i*2], input[i] << 8);
    const target = 5000*Math.sin(2*Math.PI*1000*(i+.5)/16000);
    assert.ok(Math.abs((clip.words[i*2+1] >> 8) - target) < 25);
  }
});

test('24-bit recorder samples restore exact signed I2S slots, including extremes', () => {
  const expected = [0, 1, -1, 32768, -32769, 8388607, -8388608, -123456];
  const wav = recorderWav(expected, rate);
  assert.deepEqual([...recorderWords(wav)], expected.map(v => v * 256));
  assert.throws(() => recorderWords(wav.slice(0,-1)), /Incomplete/);
});

test('deterministic native DSP and show cues through a full break and recovery', () => {
  const {words} = demo();
  const a = run(words);
  assert.ok(a.equals(run(words)), 'two cold starts must produce identical output');
  const b = run(words, {style:1});
  assert.ok(!a.equals(b), 'different styles should change the LEDs');
  let cues = 0, ticks = 0;
  for (let i = prefix; i < a.length; i += stride) {
    const bpm = a.readUInt16LE(i) / 100;
    assert.equal(bpm, b.readUInt16LE(i)/100);
    if (a[i+5]) cues++;
    if (a.readUInt16LE(i+6) & 4096) ticks++;
  }
  assert.ok(cues > 35 && ticks > 30);
  assert.ok(Math.abs(a.readUInt16LE(a.length-stride)/100 - 120) < 2);
});

test('muting includes all styles, the idle background and independent accents', () => {
  const song = demo().words.subarray(0,rate * 6);
  function expectBlack(frames) {
    for (let j = prefix; j < frames.length; j += stride) {
      assert.ok(!frames.subarray(j+32,j+stride).some(Boolean), 'light leaked at frame ' + (j-prefix)/stride);
    }
  }
  for (let style = 0; style < 6; ++style) {
    expectBlack(run(song, {style, changes:{'Lab Gain':0}}));
    expectBlack(run(song, {style, changes:{'Reactor Layers':0}}));
  }
  const levels = Object.fromEntries(['Aurora','Ring','Treble','Snare','Hat'].map(k => [k+' Level',0]));
  expectBlack(run(song, {changes:levels}));
  const quiet = new Int32Array(rate * 6);
  for (const mode of [35,36,37]) {
    expectBlack(run(quiet,{mode,changes:{'Auto Idle Sec':1,'Lab Gain':0}}));
  }
});

test('reactor follows bright percussion over steady rumble without relying on a BPM lock', () => {
  const noise = new Int32Array(rate*10), song = new Int32Array(noise.length);
  let seed = 721;
  for (let i = 0; i < noise.length; ++i) {
    seed = (Math.imul(seed,1664525) + 1013904223) >>> 0;
    const t = i/rate, phase = t % .5;
    const hiss = 400*(seed/2147483648-1);
    const rumble = 500*Math.sin(2*Math.PI*74*t);
    const attack = t < 1 ? 0 : Math.exp(-42*phase);
    const highs = 1200*attack*[1600,2300,3400,4700,5800].reduce(
      (sum,hz) => sum + Math.sin(2*Math.PI*hz*t), 0);
    noise[i] = Math.round(rumble + hiss) << 8;
    song[i] = Math.round(rumble + hiss + highs) << 8;
  }
  function cues(words, fps) {
    const data = run(words,{fps,changes:{'BPM Sync':0}});
    const times = [];
    for (let pos = prefix; pos < data.length; pos += stride)
      if (data[pos+5]) times.push((pos-prefix)/stride/fps);
    return times;
  }
  for (const fps of [15,30,60]) {
    assert.ok(cues(noise,fps).length <= 1, 'steady noise should not launch repeated rings');
    const hits = cues(song,fps);
    assert.equal(hits.length,18);
    hits.forEach((t,i) => {
      const delay = t - (1 + i*.5);
      assert.ok(delay >= 0 && delay <= .12, 'cue follows the attack within capture and frame latency');
    });
  }
});

test('a midrange song over room rumble locks to the beat and stays on its subdivisions', () => {
  const bpm = 118, eighth = 30/bpm, words = new Int32Array(rate*22);
  let seed = 834, rumble = 0, mid = 0;
  function random() {
    seed = (Math.imul(seed,1664525) + 1013904223) >>> 0;
    return seed/2147483648 - 1;
  }
  for (let i = 0; i < words.length; ++i) {
    const t = i/rate;
    rumble += .026*(random()-rumble);
    mid += .2*(random()-mid);
    // A sustained chord with alternating bright attacks, no bass drum.
    const pos = (t-1)/eighth;
    const attack = Math.exp(-24*(pos-Math.floor(pos))*eighth) * (Math.floor(pos)%2 ? .63 : 1);
    const music = mid*2500 + 3000*attack*random() +
      5000*Math.sin(2*Math.PI*783*t) + 3800*Math.sin(2*Math.PI*1110*t);
    const room = 1800*Math.sin(2*Math.PI*8*t) + rumble*7000 + random()*260;
    words[i] = Math.round(room + (t >= 1 ? music : 0)) << 8;
  }
  const data = run(words);
  let ticks = 0, aligned = 0;
  for (let i = prefix; i < data.length; i += stride) {
    const t = (i-prefix)/stride/30;
    const hits = data.readUInt16LE(i+6);
    if (t < 1) {
      assert.equal(hits, 0, 'room noise generated a detector hit');
      assert.equal(data[i+5], 0, 'room noise triggered a show cue');
    }
    if (t < 12) continue;
    assert.ok(data[i+4] & 2, 'automatic beat clock should remain active');
    assert.ok(Math.abs(data.readUInt16LE(i)/100 - bpm) < 2);
    if (hits & 4096) {
      ++ticks;
      const nearest = 1 + Math.round((t-1)/eighth)*eighth;
      if (Math.abs(t-nearest) < .07) ++aligned;
    }
  }
  assert.ok(ticks >= 18 && ticks <= 21, 'one tick per beat');
  assert.ok(aligned >= .9*ticks, 'ticks stay within capture and render latency');
});

test('Stage Show emphasizes the known drum hits over extra detections between them', () => {
  const frames = run(demo().words);
  function brightness(frame) {
    const pos = prefix + frame * stride + 32;
    let total = 0;
    for (let i = pos; i < pos + 1500; i += 3)
      total += Math.max(frames[i], frames[i+1], frames[i+2]);
    return total;
  }
  // The demo has a drum every 15 frames at 30 FPS. Exclude acquisition
  // and the drum break. Use the audio schedule, independent of detector flags.
  let attack = 0, tail = 0;
  for (let frame = 6*30; frame < 32*30; frame += 15) {
    if (frame >= 16*30 && frame < 22*30) continue;
    for (let i = 0; i < 3; i++) {
      attack += brightness(frame+i);
      tail += brightness(frame+10+i);
    }
  }
  assert.ok(attack > 1.7 * tail, 'the lights should visibly fall between hits');
});

test('capture completes before the first reactive frame at both frame rates', () => {
  const {words} = demo();
  for (const [mode, fps] of [[35,15],[37,60]]) {
    const a = run(words.subarray(0,rate*4 + 1), {mode,fps});
    for (let i = 0; i < Math.ceil(fps*.032); ++i) {
      assert.equal(a.readFloatLE(prefix + stride*i + 8), 0);
    }
    assert.ok(a.readFloatLE(prefix + stride*Math.ceil(fps*.032) + 8) > 0);
  }
});

test('camera shading hides the rear, preserves the front and follows rotation', () => {
  for (const radius of [.04, .34]) {
    assert.equal(ledVisibility(0, radius, 0), 1);
    assert.equal(ledVisibility(0, -radius, 0), 0);
    assert.equal(ledVisibility(0, -radius, .15), .15);
    assert.equal(ledVisibility(0, -radius, 1), 1);
    const edge = ledVisibility(radius, radius * .1, .15);
    assert.ok(edge > .15 && edge < 1);
  }
  assert.equal(ledVisibility(0, 0, 0), 1);
});

test('partial scans hide fallback positions without renumbering lights or changing LED output', () => {
  const points = Array.from({length:500}, () => ({x:null,y:null,z:null,status:'unmapped',c:0}));
  points[1] = {x:.1,y:.25,z:null,status:'partial',c:.5};
  points[2] = {x:.1,y:.25,z:0,status:'mapped',c:1};
  points[499] = {x:.1,y:.7,z:.1,status:'estimated',c:.5};
  const map = pack(points);
  assert.deepEqual(scanViews(map.buffer,500), {measured:[6], placed:[6,1497]});
  const words = new Int32Array(rate);
  const opts = {mode:7, silent:true, changes:{'Start LED':0,'End (exclusive)':500}};
  assert.ok(run(words,{...opts,map}).subarray(prefix).equals(run(words,opts).subarray(prefix)));
});

test('map coordinates affect the renderer and invalid checksums fail', () => {
  const map = pack(Array.from({length:500}, () => ({x:.25,y:.5,z:-.1,status:'mapped',c:1})));
  const words = demo().words.subarray(0,rate*2);
  const a = run(words,{map});
  assert.ok(Math.abs(a.readFloatLE(0) - .25) < 1e-5);
  assert.ok(!a.subarray(prefix).equals(run(words).subarray(prefix)));
  new Uint8Array(map.buffer ?? map)[8] ^= 1;
  assert.throws(() => run(words,{map}), e => e.status === 2);
});

test('Show Off runs the same minute at every FPS, loops and can soften its flashes', () => {
  const mode = 44;
  const {name, audio, duration, chapters} = schema[mode];
  assert.equal(name, 'Show Off');
  assert.equal(audio, false);
  assert.equal(duration, 60);
  assert.deepEqual(chapters.map(([t]) => t), [0,8,16,24,32,36,44,52,56]);
  const words = new Int32Array(rate * (duration + 1));
  function show(fps, flash = 255) {
    const data = run(words, {mode, fps, silent:true, changes:{'Flash level':flash}});
    return t => {
      const offset = prefix + stride * Math.round(t * fps) + 32;
      return data.subarray(offset, offset + 1500);
    };
  }
  const normal = show(30), soft = show(30, 0);
  for (const fps of [15,60]) {
    const preview = show(fps);
    for (let i = 0; i < 60 * 15; ++i)
      assert.ok(preview(i/15).equals(normal(i/15)), 'timing at ' + fps + ' FPS');
  }
  for (let i = 0; i < 30; ++i)
    assert.ok(normal(i/30).equals(normal(60+i/30)), 'restarts at exactly one minute');
  const total = pixels => pixels.reduce((s,v) => s + v, 0);
  assert.equal(total(normal(0)), 0);
  assert.ok(total(normal(6)) > 2 * total(normal(1)));
  assert.ok(soft(12).equals(normal(12)));
  assert.equal(total(normal(35.9)), 0);
  assert.ok(total(soft(52)) > 0);
  assert.ok(total(normal(52)) > total(soft(52)) * 1.25);
  assert.ok(total(normal(52)) > total(normal(52.4)) * 1.5);
  assert.equal(total(normal(59.96)), 0);
  for (const [start] of chapters)
    assert.ok(!normal(start+1).equals(normal(start+2)), 'motion following ' + start);
});

test('Show Off follows mapped height and keeps a fallback for unplaced pixels', () => {
  const points = Array.from({length:500}, () => ({x:null,y:null,z:null,status:'unmapped',c:0}));
  points[499] = {x:.2,y:.05,z:0,status:'mapped',c:1};
  const data = run(new Int32Array(3*rate), {mode:44, map:pack(points), silent:true});
  const frame = data.subarray(-1500);
  assert.ok(frame.subarray(0,3).some(Boolean), 'unmapped base still lights');
  assert.ok(frame.subarray(1497).some(Boolean), 'mapped last LED is near the base');
  assert.ok(!frame.subarray(1494,1497).some(Boolean), 'unmapped neighbor is near the tip');
});

test('all firmware renderers and the playground light the virtual tree', () => {
  const words = demo().words.subarray(0,rate * 4);
  assert.equal(schema.length, 52);
  for (const [mode,{name}] of schema.entries()) {
    const frames = run(words,{mode});
    let lit = false;
    for (let j = prefix; j < frames.length; j += stride) {
      if (frames.subarray(j+32,j+stride).some(x => x > 0)) lit = true;
    }
    assert.ok(lit, name);
  }
});

test('silent animation, indexed ranges, color changes and validation', () => {
  const silence = new Int32Array(rate);
  const helix = run(silence,{mode:25,silent:true});
  assert.ok(!helix.subarray(prefix+32,prefix+stride).equals(helix.subarray(-1500)));
  const pink = run(silence,{mode:25,silent:true,changes:{'Color 1':0xff0099}});
  assert.ok(!pink.equals(helix));
  assert.throws(() => run(silence,{mode:25,changes:{Width:1000}}), e => e.status === 1);
  const range = run(silence,{mode:7,changes:{'Start LED':1,'End (exclusive)':2}});
  assert.deepEqual([...range.subarray(-1500,-1491)], [0,0,0,255,255,255,0,0,0]);
  const custom = run(silence,{mode:50,silent:true});
  assert.ok(custom.equals(run(silence,{mode:50,silent:true})));
});

function preview(mode, seconds, options={}) {
  const data = run(new Int32Array(seconds*rate), {mode,silent:true,...options});
  return t => {
    const start = prefix + Math.round(t*(options.fps || 30))*stride + 32;
    return data.subarray(start,start+1500);
  };
}
function countLights(frame, condition) {
  let n=0;
  for(let i=0;i<frame.length;i+=3) if(condition(frame[i],frame[i+1],frame[i+2])) n++;
  return n;
}
test('Slosh samples the middle of a measured tree at half height', () => {
  const points = Array.from({length:500}, () => ({x:null,y:null,z:null,status:'unmapped',c:0}));
  [.22,.49,.84].forEach((y,i)=>points[i]={x:.21,y,z:.11,status:'mapped',c:1});
  const frame=preview(43,1,{map:pack(points),changes:{'Simulate tilt':0}})(0);
  assert.ok(frame[2]>0 && frame[5]>frame[2]);
  assert.equal(frame.subarray(6).some(Boolean),false);
});
test('Ignition follows the score at 15 and 60 FPS and hands off to its destination', () => {
  for(const fps of [15,60]) {
    const f=preview(46,16,{fps,changes:{Destination:7}});
    assert.ok(!f(1).some(Boolean));
    assert.ok(f(2).subarray(0,300).some(Boolean) && !f(2).subarray(300).some(Boolean));
    assert.ok(!f(5.8).subarray(0,900).some(Boolean) && f(5.8).subarray(1350).some(v=>v>200));
    assert.ok(f(6.6).subarray(450,750).some(v=>v>190));
    assert.equal(countLights(f(10),(r,g)=>r>80 || g>80),500);
    assert.ok(f(15.6).every(v=>v===255));
  }
});
test('Frozen Christmas spreads, shatters, restores and honors the hold time', () => {
  const f=preview(48,15);
  const blue=t=>countLights(f(t),(r,g,b)=>b>g && b>r);
  assert.equal(blue(0),0);
  assert.ok(blue(3)>10 && blue(3)<490);
  assert.ok(blue(8)>450);
  assert.ok(f(12).equals(f(0)));
  const hold=preview(48,13,{changes:{'Frozen hold (s)':15}});
  assert.ok(countLights(hold(12),(r,g,b)=>b>g && b>r)>450);
});
test('Storm has localized returns, optional rainfall and a quiet cloud layer', () => {
  const f=preview(41,4), clouds=preview(41,4,{changes:{'Strike frequency':0,Rainfall:0}});
  const bright=p=>countLights(p,(r,g,b)=>Math.min(r,g,b)>130);
  const peaks=Array.from({length:120},(_,i)=>bright(f(i/30)));
  assert.ok(Math.max(...peaks)<180);
  assert.ok(peaks.filter((v,i)=>v>6 && !(peaks[i-1]>6)).length>=2);
  assert.ok(!bright(clouds(.5)) && !clouds(1).equals(clouds(3)));
  assert.ok(!f(1).equals(preview(41,2,{changes:{Rainfall:0}})(1)));
});
test('Independent layers obey opacity and leave untouched frames identical', () => {
  const f=preview(47,2);
  const layers=preview(47,2,{changes:{Overlays:31}});
  const off=preview(47,2,{changes:{Overlays:31,'Overlay opacity':0}});
  for(const t of [.2,.5,1,1.8]) {
    assert.ok(f(t).equals(off(t)));
    assert.ok(!f(t).equals(layers(t)));
  }
});
test('Director accepts the shared program format, loops and rejects invalid steps', () => {
  const {modes,demo}=JSON.parse(execFileSync(exe,['--stage']));
  assert.equal(modes.length,51);
  assert.equal(demo.reduce((total,s)=>total+s[1],0),schema[49].duration);
  const steps=[0xff0000,0x0000ff].map(color=>{
    const s=Array(22).fill(0);
    modes[7][1].forEach((field,i)=>s[i]=field[3]);
    s[1]=1; s[2]=color; s[6]=0;
    return s;
  });
  const program={steps,loop:true,shuffle:false};
  const f=preview(49,3,{program});
  assert.deepEqual([...f(0).slice(0,3)],[255,0,0]);
  assert.deepEqual([...f(1).slice(0,3)],[0,0,255]);
  assert.ok(f(2).equals(f(0)));
  for(const [key,value] of [[0,49],[1,0],[6,7],[8,64],[15,501]]) {
    const bad=steps[0].slice();
    bad[key]=value;
    assert.throws(()=>preview(49,1,{program:{...program,steps:[bad]}}), e=>e.status===1);
  }
});

test('Blizzard follows elapsed time and wind, respecting gaps in the mapped tree', () => {
  const normal=preview(50,5), left=preview(50,5,{changes:{Wind:-76}});
  for(const fps of [15,60]){
    const f=preview(50,5,{fps});
    for (const t of [0,1,2,3,4]) assert.ok(f(t).equals(normal(t)));
  }
  assert.ok(!normal(2).equals(left(2)));
  assert.ok(!normal(0).equals(normal(1)));
  assert.ok(!preview(50,1,{changes:{'Sky glow':0,'Flake density':0}})(0).some(Boolean));
  const points=Array.from({length:500},()=>({x:null,y:null,z:null,status:'unmapped',c:0}));
  points[381]={x:.2,y:.4,z:.1,status:'mapped',c:1};
  const f=preview(50,1,{map:pack(points)})(0);
  assert.ok(f.slice(381*3,382*3).some(Boolean));
  assert.equal(f.filter((v,i)=>Math.floor(i/3)!==381 && v).length,0);
  const stage=JSON.parse(execFileSync(exe,['--stage']));
  const s=stage.modes[50][1].map(field=>field[3]);
  const sequence=preview(49,2,{program:{steps:[s],loop:false,shuffle:false}});
  assert.ok(sequence(1).equals(normal(1)));
});
