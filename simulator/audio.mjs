export const rate = 16000;

// Preserve every bit of a recorder WAV. Return null for other formats so the
// browser can decode/resample them as a convenience for testing music files.
export function recorderWords(buffer) {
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
        view.getUint32(i + 4, true) === rate && view.getUint16(i + 14, true) === 24;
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

export async function loadAudio(file) {
  if (file.size > 240e6) throw Error('Choose a file under 240 MB.');
  const buffer = await file.arrayBuffer();
  let words = recorderWords(buffer);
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
  return {words, exact, name: file.name, format: exact ? '24-bit PCM · original levels' : 'Downmixed · simulated mic level'};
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
