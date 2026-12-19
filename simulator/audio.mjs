export const rate = 32000;

// Preserve every bit of a recorder WAV. Return null for other formats so the
// browser can decode/resample them as a convenience for testing music files.
export function recorderWords(buffer, sampleRate = rate) {
  const view = new DataView(buffer);
  const tag = i => String.fromCharCode(...new Uint8Array(buffer, i, 4));
  if (buffer.byteLength < 12 || tag(0) !== 'RIFF' || tag(8) !== 'WAVE') return null;
  let recorder = false;
  for (let i = 12; i + 8 <= buffer.byteLength;) {
    const name = tag(i), size = view.getUint32(i + 4, true);
    i += 8;
    if (i + size > buffer.byteLength) throw Error('Incomplete WAV. Try downloading the take again.');
    if (name === 'fmt ' && size >= 16) {
      recorder = view.getUint16(i, true) === 1 && view.getUint16(i + 2, true) === 1 &&
        view.getUint32(i + 4, true) === sampleRate && view.getUint16(i + 14, true) === 24;
    }
    if (recorder && name === 'data') {
      if (size % 3) throw Error('Incomplete 24-bit sample.');
      const words = new Int32Array(size / 3);
      const bytes = new Uint8Array(buffer, i, size);
      for (let n = 0, p = 0; n < words.length; n++, p += 3) {
        words[n] = bytes[p] << 8 | bytes[p + 1] << 16 | bytes[p + 2] << 24;
      }
      return words;
    }
    i += size + (size & 1);
  }
  return null;
}

// Reconstruct the missing midpoints of older 16 kHz tree recordings with a
// symmetric, windowed sinc. Retain every original sample and its raw gain.
function upsampleLegacy(input) {
  const weights = Array.from({length:12}, (_, i) => {
    const x = (i + .5) * Math.PI;
    return Math.sin(x) / x * (.54 + .46 * Math.cos(x / 12));
  });
  const scale = .5 / weights.reduce((sum, w) => sum + w, 0);
  const output = new Int32Array(2 * input.length);
  for (let i = 0; i < input.length; ++i) {
    output[2*i] = input[i];
    let sum = 0;
    for (let j = 0; j < weights.length; ++j) {
      const pair = input[Math.max(0, i-j)] + input[Math.min(input.length-1, i+j+1)];
      sum += pair * weights[j];
    }
    output[2*i + 1] = Math.max(-8388608, Math.min(8388607, Math.round(sum * scale / 256))) * 256;
  }
  return output;
}

export async function loadAudio(file) {
  if (file.size > 240e6) throw Error('Choose a file under 240 MB.');
  const buffer = await file.arrayBuffer();
  let words = recorderWords(buffer);
  const legacy = words ? null : recorderWords(buffer, 16000);
  if (legacy) {
    if (legacy.length > 600 * 16000) throw Error('Choose a clip up to 10 minutes.');
    words = upsampleLegacy(legacy);
  }
  const exact = !!words;
  if (!words) {
    // Stereo music is typically much louder than the room microphone.
    // Mix to mono and simulate a modest microphone level for non-tree files.
    const decoder = new OfflineAudioContext(1, 1, rate);
    const decoded = await decoder.decodeAudioData(buffer);
    if (decoded.duration > 600) throw Error('Choose a clip up to 10 minutes.');
    const channels = Array.from({length: decoded.numberOfChannels}, (_, i) => decoded.getChannelData(i));
    words = new Int32Array(decoded.length);
    for (let i = 0; i < words.length; i++) {
      let sum = 0;
      for (const c of channels) sum += c[i];
      words[i] = Math.round(12000 * sum / channels.length) << 8;
    }
  }
  if (!words.length || words.length > 600 * rate) throw Error('Choose a nonempty clip up to 10 minutes.');
  const format = legacy ? '16 kHz PCM · resampled to 32 kHz at original level' :
    exact ? '24-bit PCM · original levels' : 'Downmixed · simulated mic level';
  return {words, exact, name: file.name, format};
}

// A fixed 120 BPM arrangement, with a break and a return to the full kit.
export function demo() {
  const words = new Int32Array(rate * 32);
  let seed = 13, last = 0;
  const sin = x => Math.sin(x * Math.PI * 2);
  for (let i = 0; i < words.length; i++) {
    const t = i / rate, beat = Math.floor(t * 2), b = t % .5, step = t % .125;
    const root = [55, 43.654, 65.406, 49][Math.floor(t / 2) % 4];
    const note = [4, 6, 8, 12, 9, 8, 6, 8][Math.floor(t * 4) % 8];
    seed = (Math.imul(seed, 1664525) + 1013904223) >>> 0;
    const noise = seed / 2147483648 - 1;
    let v = .16 * sin(root * note * (t % .25)) * Math.exp(-12 * (t % .25));
    if (t < 16 || t >= 20) {
      v += .78 * sin(48 * b + 2.4 * (1 - Math.exp(-40 * b))) * Math.exp(-16 * b);
      v += .26 * sin(root * b) * Math.sin(Math.PI * b * 2);
      if (beat % 2) v += .42 * (noise + .45 * sin(190 * b)) * Math.exp(-22 * b);
      if (t > 4) v += .12 * (noise - last) * Math.exp(-90 * step);
    } else if (t >= 19) {
      v += (t - 19) * .5 * noise * Math.exp(-45 * step);
    }
    last = noise;
    words[i] = Math.round(v * 5600) << 8;
  }
  return {words, name: 'Pulse study', format: 'Demo · 120 BPM'};
}
