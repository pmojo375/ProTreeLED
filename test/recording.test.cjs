const { test } = require('node:test');
const assert = require('node:assert/strict');
const { readFileSync } = require('node:fs');
const vm = require('node:vm');

const html = readFileSync('data/record.html', 'utf8');
const script = html.match(/<script>([\s\S]*?)<\/script>/)[1];
const block = 512 * 3;

function recorder() {
  const elements = {};
  const byId = id => elements[id] ??= {hidden: true, classList: {add() {}, remove() {}}};
  byId('meter').getContext = () => ({clearRect() {}, fillRect() {}});
  const sent = [];
  let socket, pull, file;
  class Socket {
    static OPEN = 1;
    readyState = Socket.OPEN;
    constructor() { socket = this; }
    send(command) { sent.push(command); }
    close() { this.readyState = 3; }
  }
  class LocalURL extends URL {
    static createObjectURL(blob) { file = blob; return 'blob:test'; }
  }
  vm.runInNewContext(script, {
    document: {getElementById: byId}, window: {addEventListener() {}},
    URL: LocalURL, location: {href: 'http://tree/record'},
    WebSocket: Socket, Blob, ArrayBuffer, clearTimeout() {},
    setTimeout(fn, delay) { if (delay < 4000) pull = fn; return fn; },
  });
  assert.equal(socket, undefined); // Opening the page must not record.
  elements.start.onclick();
  const receive = data => socket.onmessage({data});
  receive('ready 64');
  pull();
  assert.deepEqual(sent, ['r']);
  return {elements, receive, socket, sent, file: () => file};
}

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
  for (const reason of ['overrun 1', 'input 1', 'done 2', 'disconnect']) {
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
