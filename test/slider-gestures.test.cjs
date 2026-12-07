const { test } = require('node:test');
const assert = require('node:assert/strict');
const { readFileSync } = require('node:fs');
const vm = require('node:vm');
const html = readFileSync('data/index.html','utf8');
const source = html.slice(html.indexOf('    function sliderGestureAxis('), html.indexOf("    for (const field of controls.querySelectorAll('input[type=range]'))"));
function harness() {
  const listeners = {};
  const events = [];
  const surface = {setAttribute(){},setPointerCapture(){},addEventListener(k,fn){listeners[k]=fn;}};
  const wrapper = {append(){}};
  const field = {min:'0',max:'100',value:'50',get valueAsNumber(){return Number(this.value);},before(){},focus(){},getBoundingClientRect(){return {width:216,left:0};},dispatchEvent(e){events.push(e.type);}};
  const ctx = {document:{createElement(){return this.count++ ? surface : wrapper;},count:0},controls:{disabled:false},Event:class {constructor(type){this.type=type;}}};
  vm.createContext(ctx);
  vm.runInContext(source,ctx);
  ctx.installSliderGestures(field);
  function fire(type,x,y,extra={}) {listeners[type]({pointerId:1,clientX:x,clientY:y,isPrimary:true,button:0,pointerType:'touch',preventDefault(){},...extra});}
  return {field,events,fire};
}
test('vertical and diagonal scrolling never edits or sends a slider',()=>{
  for(const [x,y] of [[3,12],[9,12],[11,10]]) {
    const h=harness();h.fire('pointerdown',100,100);h.fire('pointermove',100+x,100+y);
    h.fire('pointermove',150,150);h.fire('pointercancel',150,150);
    assert.equal(h.field.value,'50');assert.deepEqual(h.events,[]);
  }
});
test('tap and small movement do not change value',()=>{
  const h=harness();h.fire('pointerdown',100,100);h.fire('pointermove',104,103);h.fire('pointerup',104,103);
  assert.equal(h.field.value,'50');assert.deepEqual(h.events,[]);
});
test('intentional horizontal drag previews and commits once',()=>{
  const h=harness();h.fire('pointerdown',100,100);h.fire('pointermove',120,103);h.fire('pointermove',140,108);
  h.fire('pointerup',140,108);h.fire('lostpointercapture',140,108);
  assert.equal(h.field.value,'70');assert.deepEqual(h.events,['input','input','change']);
});
