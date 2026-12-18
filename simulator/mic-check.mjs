import {rate} from './audio.mjs';

// Two seconds per Hann window gives about 0.5 Hz resolution. Sample
// across long takes so a ten-minute recording has a bounded analysis cost.
const size = 32768;
const binHz = rate / size;
const window = Float64Array.from({length:size}, (_,i) => .5 - .5*Math.cos(2*Math.PI*i/size));
const db = power => 10*Math.log10(power);
const median = values => {
  values.sort((a,b) => a-b);
  const i = values.length >> 1;
  return (values[i] + values[values.length - 1 - i]) / 2;
};

function spectrum(words, start) {
  const real = new Float64Array(size), imag = new Float64Array(size);
  // Bit-reversed input for a radix-2 FFT.
  for (let i = 0, j = 0; i < size; ++i) {
    real[j] = words[start+i] / 2**31 * window[i];
    let bit = size >> 1;
    while (j & bit) { j ^= bit; bit >>= 1; }
    j ^= bit;
  }
  for (let width = 2; width <= size; width *= 2) {
    const angle = -2*Math.PI/width;
    const cos = Math.cos(angle), sin = Math.sin(angle);
    for (let base = 0; base < size; base += width) {
      let x = 1, y = 0;
      for (let i = base; i < base + width/2; ++i) {
        const j = i + width/2;
        const r = x*real[j] - y*imag[j], im = x*imag[j] + y*real[j];
        real[j] = real[i]-r;
        imag[j] = imag[i]-im;
        real[i] += r;
        imag[i] += im;
        const next = x*cos - y*sin;
        y = x*sin + y*cos;
        x = next;
      }
    }
  }
  // One-sided mean-square power, corrected for Hann window energy.
  const power = new Float64Array(size/2);
  for (let i = 1; i < power.length; ++i)
    power[i] = (real[i]**2 + imag[i]**2) * 2 / (size*size * 3/8);
  return power;
}

export function micCheck(words) {
  let sum = 0, energy = 0, peak = 0;
  for (let i = 0; i < words.length; ++i) {
    const v = words[i] / 2**31;
    sum += v;
    energy += v*v;
    peak = Math.max(peak, Math.abs(v));
  }
  const rms = Math.sqrt(Math.max(0, energy/words.length - (sum/words.length)**2));
  const report = {rms:rms*2**23, level:db(rms*rms), peak:db(peak*peak), tones:[]};
  const count = Math.min(24, Math.floor(words.length/size));
  if (count < 3 || !rms) return report;
  const spectra = Array.from({length:count}, (_,i) =>
    spectrum(words, Math.round(i*(words.length-size)/(count-1))));
  // Median power across windows downweights isolated notes and clicks.
  const typical = Float64Array.from(spectra[0], (_,i) => median(spectra.map(s => s[i])));
  function tone(hz) {
    const i = Math.round(hz/binHz);
    const power = typical[i-1]+typical[i]+typical[i+1];
    const neighbors = [];
    for (let k = 5; k <= 18; ++k) neighbors.push(typical[i-k],typical[i+k]);
    const nearby = median(neighbors)*3;
    return {hz, level:db(power), contrast:power ? db(power/Math.max(1e-30,nearby)) : 0};
  }
  report.tones = [50,60,100,120,150,180,200,240,300,360].map(tone);
  // Flag candidates only. A sustained musical note can also stand out.
  for (let i = Math.ceil(30/binHz); i < typical.length-18; ++i) {
    if (typical[i] <= typical[i-1] || typical[i] <= typical[i+1]) continue;
    const candidate = tone(i*binHz);
    if (candidate.contrast >= 8 && candidate.level > (report.strongest?.level ?? -Infinity))
      report.strongest = candidate;
  }
  return report;
}

// Retain just the reference measurements in this tab, never the recording.
export function initMicCheck(panel) {
  const get = id => panel.querySelector('#' + id);
  let reference, current, clip;
  const signed = n => (n > 0 ? '+' : '') + n.toFixed(1);
  const level = n => Number.isFinite(n) ? n.toFixed(1) : '—';

  function display() {
    if (!clip || !panel.open) return;
    current ??= {...micCheck(clip.words), name:clip.name};
    const {rms, peak, tones, strongest} = current;
    get('signal').textContent = rms ?
      'RMS ' + Math.round(rms) + ' · ' + level(current.level) + ' dBFS · Peak ' + level(peak) +
      ' dBFS · Playback normalization ' + signed(20*Math.log10(.9) - peak) + ' dB' :
      'No varying signal in this recording.';
    get('dominant').textContent = !tones.length ? 'Use at least 7 seconds of non-silent audio for the tone check.' :
      strongest ? 'Strongest persistent tone near ' + Math.round(strongest.hz) +
        ' Hz · ' + Math.round(strongest.contrast) + ' dB above nearby frequencies. Music can produce this too.' :
        'No persistent tone stood out by 8 dB or more.';
    get('saveRef').disabled = !tones.length;
    get('clearRef').hidden = !reference;
    get('refName').textContent = reference ? 'Reference · ' + reference.name : '';
    get('toneTable').hidden = !tones.length;
    const body = get('toneRows');
    body.replaceChildren();
    function row(label, value, previous, contrast) {
      const tr = body.insertRow();
      const delta = value - previous;
      const values = [label,level(value),level(previous),Number.isFinite(delta) ? signed(delta) : '—',
        contrast == null ? '—' : signed(contrast)];
      for (const text of values) tr.insertCell().textContent = text;
    }
    row('Overall', current.level, reference?.level);
    tones.forEach(({hz,level,contrast},i) =>
      row(hz + ' Hz', level, reference?.tones[i].level, contrast));
  }
  get('saveRef').onclick = () => { reference = current; display(); };
  get('clearRef').onclick = () => { reference = null; display(); };
  panel.ontoggle = display;
  return track => {
    clip = track.exact ? track : null;
    panel.hidden = !clip;
    current = null;
    display();
  };
}
