import {readFileSync} from 'node:fs';
import {execFileSync} from 'node:child_process';
import assert from 'node:assert/strict';

const schema=JSON.parse(execFileSync('build/replay',['--controls'])).slice(0,-1);
const wasm=readFileSync('build/phone/tree.wasm').toString('base64');
const engine=readFileSync('mobile/engine.js','utf8');
const load=new (Object.getPrototypeOf(async()=>{}).constructor)('wasm', engine+'; return tree;');
// Deterministic input blocks for the analysis path. No playback.
let bits=73;
const words=Int32Array.from({length:120*1024},(_,i)=>{
  bits=(Math.imul(1664525,bits)+1013904223)|0;
  return (bits >> (i%14791<2800?16:21)) << 8;
});
for (const [mode,{fields,name}] of schema.entries()) {
  const w=await load(wasm);
  assert.equal(w.mapTree(0),500);
  const values=fields.map(f=>f[3]);
  new Int32Array(w.memory.buffer,w.controls(),values.length).set(values);
  assert.equal(w.configure(mode,values.length,1,800,0,1),1,name);
  let peak=0;
  for (let i=0;i<120;i++) {
    if (i>0) {
      new Int32Array(w.memory.buffer,w.audioBuffer(),1024).set(words.subarray(i*1024,i*1024+1024));
      w.feed();
    }
    const ptr=w.tick(32,1,1);
    const rgb=new Uint8Array(w.memory.buffer,ptr,1500);
    for(const v of rgb) peak=Math.max(peak,v);
  }
  assert.ok(peak>0,name);
  console.log(mode,name,peak);
}

// Compare two seconds of the underlying LED data, independent of canvas
// projection, gamma, scaling and rear-LED attenuation.
const w=await load(wasm);
w.mapTree(0);
const values=Int32Array.from(schema[50].fields,f=>f[3]);
new Int32Array(w.memory.buffer,w.controls(),values.length).set(values);
assert.equal(w.configure(50,values.length,1,800,0,1),1);
const input=Buffer.concat([Buffer.from([50,0,30,2]),Buffer.from(values.buffer),Buffer.alloc(2*32000*4)]);
const desktop=execFileSync('build/replay',{input});
for(let i=0;i<60;i++){
  const ptr=w.tick(i%3===0?34:33,0,0);
  const frame=new Uint8Array(w.memory.buffer,ptr,1500);
  const start=6000+1532*i+32;
  const diff=frame.reduce((sum,v,j)=>sum+Math.abs(v-desktop[start+j]),0);
  assert.ok(diff/frame.length<.1,'Blizzard frame '+i+' differs from desktop');
}
console.log('Blizzard matches native replay');
