const { test } = require('node:test');
const assert = require('node:assert/strict');
const { readFileSync } = require('node:fs');
const vm = require('node:vm');

const html = readFileSync('data/record.html', 'utf8');
const script = html.match(/<script>([\s\S]*?)<\/script>/)[1];
const block = 512 * 3;

function recorder(hello = 'ready 64', live = false, rate = 16000) {
  const elements = {};
  const byId = id => elements[id] ??= {hidden: true, classList: {add() {}, remove() {}}};
  byId('meter').getContext = () => ({clearRect() {}, fillRect() {}});
  byId('boost').value = '42';
  byId('playback').pause = () => {};
  const sent = [];
  const scheduled = [];
  let socket, pull, file, audio, control;
  class AudioContext {
    constructor() { audio = this; this.currentTime = 1; }
    createGain() {
      return {connect() {}, gain: {setTargetAtTime: value => { this.volume = value; }}};
    }
    createBuffer(channels, length, hz) {
      assert.equal(channels, 1);
      assert.equal(hz, rate);
      const samples = new Float32Array(length);
      return {getChannelData: () => samples, duration: length/rate};
    }
    createBufferSource() {
      return {connect() {}, start(time) { scheduled.push({time, samples: this.buffer.getChannelData(0)}); }};
    }
    resume() { return Promise.resolve(); }
    close() { this.closed = true; }
  }
  class Socket {
    static OPEN = 1;
    readyState = Socket.OPEN;
    constructor(url) {
      if (url.pathname === '/ws_control') control = this;
      else socket = this;
    }
    send(command) { sent.push(command); }
    close() { this.readyState = 3; }
  }
  class LocalURL extends URL {
    static createObjectURL(blob) { file = blob; return 'blob:test'; }
  }
  vm.runInNewContext(script, {
    document: {getElementById: byId}, window: {addEventListener() {}, AudioContext},
    URL: LocalURL, location: {href: 'http://tree/record'},
    WebSocket: Socket, Blob, ArrayBuffer, clearTimeout() {},
    setTimeout(fn, delay) { if (delay < 4000) pull = fn; return fn; },
  });
  assert.equal(socket, undefined); // Opening the page must not record.
  assert.equal(audio, undefined);
  assert.equal(control, undefined);
  elements[live ? 'listen' : 'start'].onclick();
  const receive = data => socket.onmessage({data});
  receive(hello);
  pull();
  assert.deepEqual(sent, ['r']);
  return {elements, receive, socket, sent, poll: () => pull(), file: () => file,
          scheduled, audio: () => audio, control: () => control};
}

test('listen schedules signed samples continuously, skips backlog and stops without a WAV', () => {
  const r = recorder('ready 64 packed', true);
  const packet = new Uint8Array(2 + 1025);
  packet.set([1, 0, 2, 0,128, 255,127]);
  r.receive(packet.buffer);
  const firstLevel = r.elements.level.textContent;
  r.elements.boost.value = '60';
  r.elements.boost.oninput();
  assert.equal(r.audio().volume, 1000);
  r.poll();
  r.receive(packet.buffer);
  assert.equal(r.elements.level.textContent, firstLevel);
  assert.match(firstLevel, /2048 RMS/);
  assert.deepEqual([...r.scheduled[0].samples.slice(0,2)], [-32768/8388608, 32767/8388608]);
  assert.deepEqual(r.scheduled.map(s => s.time), [1.1, 1.1 + .032]);
  r.poll();
  packet[0] = 32;
  r.receive(packet.buffer);
  assert.equal(r.scheduled.length, 2);
  assert.match(r.elements.details.textContent, /skipped/);
  r.audio().currentTime = 2;
  packet[0] = 1;
  r.receive(packet.buffer);
  assert.equal(r.scheduled[2].time, 2.1);
  r.elements.stop.onclick();
  assert.equal(r.audio().closed, true);
  assert.equal(r.socket.readyState, 3);
  assert.equal(r.file(), undefined);
  assert.equal(r.elements.save.hidden, true);
});

test('monitoring keeps an existing download intact even after connection loss', () => {
  const r = recorder();
  r.receive(new ArrayBuffer(block));
  r.elements.stop.onclick();
  r.receive('done 1');
  const previous = r.file();
  assert.equal(r.audio(), undefined);
  r.elements.listen.onclick();
  assert.equal(r.elements.save.hidden, true);
  r.receive('ready 64');
  r.receive(new ArrayBuffer(block));
  r.receive('overrun 1');
  assert.equal(r.audio().closed, true);
  assert.equal(r.file(), previous);
  assert.equal(r.elements.save.hidden, false);
  assert.match(r.elements.notice.textContent, /Wi-Fi/);
});

test('brightness test writes only on user action and restores the previous setting', () => {
  const r = recorder('ready 64', true);
  const {lights, blackout} = r.elements;
  lights.open = true;
  lights.ontoggle();
  r.control().onmessage({data: '{"type":"State","values":{"Brightness":"73"}}'});
  assert.deepEqual(r.sent, ['r']);
  blackout.onclick();
  blackout.onclick();
  assert.deepEqual(r.sent.slice(1).map(JSON.parse), [
    {type: 'Brightness', value: '0'}, {type: 'Brightness', value: '73'}
  ]);
  r.control().onclose();
  assert.equal(blackout.disabled, true);
  assert.equal(r.audio().closed, undefined);
});

test('stop drains queued PCM into a mono 16 kHz 24-bit WAV', async () => {
  const r = recorder();
  const packet = new Uint8Array(block * 2).fill(0xab);
  r.receive(packet.buffer);
  r.elements.stop.onclick();
  assert.deepEqual(r.sent, ['r', 's']);
  r.receive(new ArrayBuffer(block));
  r.receive('done 3');
  const wav = Buffer.from(await r.file().arrayBuffer());
  assert.equal(wav.toString('ascii', 0, 4), 'RIFF');
  assert.equal(wav.readUInt32LE(4), wav.length - 8);
  assert.equal(wav.toString('ascii', 8, 16), 'WAVEfmt ');
  assert.equal(wav.readUInt16LE(20), 1);
  assert.equal(wav.readUInt16LE(22), 1);
  assert.equal(wav.readUInt32LE(24), 16000);
  assert.equal(wav.readUInt32LE(28), 48000);
  assert.equal(wav.readUInt16LE(32), 3);
  assert.equal(wav.readUInt16LE(34), 24);
  assert.equal(wav.toString('ascii', 36, 40), 'data');
  assert.equal(wav.readUInt32LE(40), block * 3);
  assert.deepEqual(wav.subarray(44), Buffer.concat([packet, Buffer.alloc(block)]));
  assert.equal(r.elements.save.hidden, false);
});

test('preserve complete blocks and flag partial recordings on failures', () => {
  for (const reason of ['overrun 1', 'input 1', 'timeout 1', 'done 2', 'disconnect']) {
    const r = recorder();
    r.receive(new ArrayBuffer(block));
    if (reason === 'disconnect') r.socket.onclose({});
    else r.receive(reason);
    assert.equal(r.file().size, block + 44);
    assert.match(r.elements.save.download, /-partial\.wav$/);
    assert.ok(r.elements.notice.textContent);
  }
});

test('busy recorder has no empty download', () => {
  const r = recorder();
  r.socket.onclose({reason: 'Another recording is active'});
  assert.equal(r.file(), undefined);
  assert.equal(r.elements.start.hidden, false);
  assert.equal(r.elements.notice.textContent, 'Another recording is active');
});

test('packed replies restore negative samples and retain all loud sample bits', async () => {
  const r = recorder('ready 1024 packed');
  const packet = new Uint8Array(2 + 1025 + 1537);
  packet.set([2, 0, 2, 0,128, 255,255, 0,0, 255,127]);
  packet.set([3, 0,0,128, 255,255,127, 86,52,18], 2 + 1025);
  r.receive(packet.buffer);
  r.elements.stop.onclick();
  r.receive('done 2');
  const wav = new Uint8Array(await r.file().arrayBuffer());
  assert.equal(wav.length, 44 + block * 2);
  assert.deepEqual([...wav.slice(44, 56)], [0,128,255, 255,255,255, 0,0,0, 255,127,0]);
  assert.deepEqual([...wav.slice(44 + block, 53 + block)], [0,0,128, 255,255,127, 86,52,18]);
});

test('pipeline stays bounded and catches up after a slow response', () => {
  const r = recorder('ready 512 packed');
  for (let i = 0; i < 20; ++i) r.poll();
  assert.equal(r.sent.length, 4);
  const packet = new Uint8Array(2 + 5 * 1025);
  packet[0] = 12;
  for (let i = 0; i < 5; ++i) packet[2 + i * 1025] = 2;
  r.receive(packet.buffer);
  assert.equal(r.sent.length, 5);
  assert.match(r.elements.details.textContent, /0.22 \/ 16.38 s/);
  r.elements.stop.onclick();
  r.receive(packet.buffer);
  assert.equal(r.sent.at(-1), 's');
});

test('malformed packed blocks never enter the WAV', () => {
  const r = recorder('ready 512 packed');
  r.receive(new Uint8Array([1, 0, 2, 42]).buffer);
  assert.equal(r.file(), undefined);
  assert.match(r.elements.notice.textContent, /Invalid audio block/);
});

test('32 kHz WAV uses 16 ms blocks and half the buffer time', async () => {
  const r = recorder('ready 64 packed 32000', false, 32000);
  assert.equal(r.elements.rate.textContent, '32 kHz');
  const packet = new Uint8Array(2 + 1025);
  packet.set([51, 0, 2, 1, 0]);
  r.receive(packet.buffer);
  assert.match(r.elements.details.textContent, /0.80 \/ 1.02 s/);
  r.elements.stop.onclick();
  r.receive('done 1');
  const wav = Buffer.from(await r.file().arrayBuffer());
  assert.equal(wav.readUInt32LE(24), 32000);
  assert.equal(wav.readUInt32LE(28), 96000);
  assert.equal(wav.readUInt16LE(34), 24);
  assert.equal(wav.length, block + 44);
  assert.equal(wav[44], 1);
});

test('32 kHz live monitor schedules continuous blocks at the source rate', () => {
  const r = recorder('ready 64 packed 32000', true, 32000);
  const packet = new Uint8Array(2 + 1025);
  packet.set([1, 0, 2]);
  r.receive(packet.buffer);
  r.poll();
  r.receive(packet.buffer);
  assert.deepEqual(r.scheduled.map(s => s.time), [1.1, 1.1 + .016]);
  r.elements.stop.onclick();
});
