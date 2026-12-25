const $=id=>document.getElementById(id);
const el=(tag,text)=>{const e=document.createElement(tag);if(text!=null)e.textContent=text;return e};
const clamp=(x,a,b)=>Math.min(b,Math.max(a,x));
const names=schema.map(s=>s.name.replace('Interactive ','').replace('Christmas Tree Ignition','Ignition'));
const icons={
  folder:'M3 7V5h6l2 2h10v12H3V7Zm0 3h18',
  music:'M9 17V6l11-3v13M9 17a3 3 0 1 1-3-3h3m11 2a3 3 0 1 1-3-3h3',
  chevron:'m6 9 6 6 6-6', close:'M6 6l12 12M6 18 18 6',
  rotate:'M8 9C-1 11 0 17 12 17s13-6 4-8M9 14l3 3-3 3M12 4v8',
  restart:'M4 10a8 8 0 1 1 1 6M4 4v6h6',
  pause:'M8 6v12M16 6v12', play:'M7 5l11 7-11 7Z',
  tune:'M3 6h4m4 0h10M3 12h11m4 0h3M3 18h4m4 0h10M7 4v4m11 2v4M7 16v4',
  wind:'M2 8h11a3 3 0 1 0-3-3M2 12h17a2.5 2.5 0 1 0-2-4M4 16h9a2.5 2.5 0 1 1-2.5 3',
  globe:'M6 15a8 8 0 1 1 12 0M6 16h12l2 5H4l2-5ZM8 9l.2.1m5-3 .2.1m1.8 5 .2.1m-5 1 .2.1',
  wand:'m3 18 12-12 3 3L6 21l-3-3Zm8-8 3 3M5 3v5M2.5 5.5h5M18 14v6m-3-3h6M20 2v2m-1-1h2',
  ice:'M12 2v20M3.34 7l17.32 10M3.34 17 20.66 7M9 4l3 3 3-3M9 20l3-3 3 3M4 11l4-1-1-4M20 13l-4 1 1 4M4 13l4 1-1 4M20 11l-4-1 1-4',
  bolt:'M14 2 4 14h7l-1 8 10-12h-7l1-8Z',
  spark:'M10 3c1 7 2 8 8 9-6 1-7 2-8 9-1-7-2-8-8-9 6-1 7-2 8-9ZM19 3v5m-2.5-2.5h5M19 17v4m-2-2h4',
  list:'M3 6h18M3 12h11M3 18h8m5-3 5 3-5 3Z'
};
function icon(name){
  const svg=document.createElementNS('http://www.w3.org/2000/svg','svg');
  for(const [key,v] of Object.entries({width:22,height:22,viewBox:'0 0 24 24',fill:'none',stroke:'currentColor','stroke-width':name==='pause'?3.4:1.75,'stroke-linecap':'round','stroke-linejoin':'round','aria-hidden':true}))svg.setAttribute(key,v);
  const path=document.createElementNS(svg.namespaceURI,'path');
  path.setAttribute('d',icons[name]);svg.append(path);return svg;
}
for(const e of document.querySelectorAll('[data-icon]'))e.prepend(icon(e.dataset.icon));
function button(parent,text,click,glyph){
  const b=el('button',text);
  if(glyph)b.prepend(icon(glyph));
  b.onclick=click;parent.append(b);return b;
}
let notice;
function say(message){
  clearTimeout(notice);
  $('status').hidden=false;$('status').textContent=message;
  notice=setTimeout(()=>$('status').hidden=true,3300);
}
const quick=[[50,'Blizzard','wind'],[45,'Globe','globe'],[47,'Wand','wand'],[48,'Frozen','ice'],[41,'Storm','bolt'],[46,'Ignite','spark']];
const quickButtons=quick.map(([m,label,glyph])=>button($('quick'),label,()=>start(m),glyph));
const defaults=m=>Object.fromEntries(schema[m].fields.map(([name,,,v])=>[name,v]));
const presets=schema.map((_,i)=>defaults(i));
const view={Rotation:0,'Rear LEDs':12,'Light size':100,'Brightness':100,Transition:1,'Transition (ms)':800,Palette:0};
const canvas=$('tree'),ctx=canvas.getContext('2d'),sheet=$('sheet'),content=$('content');
let mode=50, paused=false, spinning=false, last=0, framePtr=0, dirty=true, selectedShow=demoSteps;
let mapName='Virtual tree', showName='Christmas demo', count=500;
let xyz, scale, originX, originY, width, height, radius=.34, low=0, high=1;
let audioContext, track, audioSource, audioBuffer, audioStart=0, fed=0;
let flipped=false, sensors=false, sign=0, sensorRead=0, tilt=null;
const fingers=new Map();
function positions(n){
  count=n;$('count').textContent=count+' LEDs';
  xyz=new Float32Array(tree.memory.buffer,tree.positions(),1500).slice();
  radius=.1;low=0;high=1;
  for(let i=0;i<xyz.length;i+=3)if(Number.isFinite(xyz[i+1])){
    radius=Math.max(radius,Math.hypot(xyz[i],xyz[i+2]));
    low=Math.min(low,xyz[i+1]);high=Math.max(high,xyz[i+1]);
  }
  dirty=true;
}
function configure(startEffect=false){
  const controls=schema[mode].fields.map(([key])=>presets[mode][key]);
  ints(tree.controls(),controls.length).set(controls);
  if(!tree.configure(mode,controls.length,view.Transition,view['Transition (ms)'],view.Palette,+startEffect))
    throw Error('Incompatible effect settings.');
  dirty=true;
}
function playPause(stop){
  paused=stop;
  $('pause').replaceChildren(icon(stop?'play':'pause'));
  $('pause').setAttribute('aria-label',stop?'Play':'Pause');
  if(audioContext) (stop?audioContext.suspend():audioContext.resume()).catch(()=>say('Tap Play to resume audio.'));
  last=0;
}
function release(){
  for(const f of fingers.values())tree.touch(f.id,3,f.x,f.y,0);
  fingers.clear();tilt=null;
}
function start(m){
  release();
  flipped=false;
  mode=m;
  if(mode===47){spinning=false;view.Rotation=presets[47]['View angle'];}
  configure(true);playPause(false);panel();
  if(sheet.open)sheet.close();
}
function panel(){
  $('name').textContent=names[mode];
  $('rotate').setAttribute('aria-pressed',String(spinning));
  $('rotate').hidden=mode===47;
  quickButtons.forEach((b,i)=>b.setAttribute('aria-pressed',String(quick[i][0]===mode)));
  const actions=$('actions');
  actions.replaceChildren();
  const action=(label,click,glyph)=>button(actions,label,()=>{if(paused)playPause(false);click()},glyph);
  let hint='Drag the tree to rotate it. Tap the effect name for all 51 modes.';
  if(mode===50){
    hint='Drag to look around. Try a soft flurry or a sweeping gust of snow.';
    function weather(wind,density,gust,fall){
      Object.assign(presets[50],{Wind:wind,'Flake density':density,Gusts:gust,'Fall speed':fall});
      configure();
    }
    action('Flurry',()=>weather(21,38,38,55),'ice');
    action('Whiteout',()=>weather(96,98,100,135),'wind');
    action('Reverse',()=>{presets[50].Wind*=-1;configure()});
  }else if(mode===47){
    hint='Tap for ripples. Drag to paint, hold to charge, or flick up for fireworks.';
    action('Firework',()=>{tree.touch(0,0,0,.1,0);tree.touch(0,2,0,.1,2.5)},'spark');
    action('Ripple',()=>{tree.touch(0,0,0,.54,0);tree.touch(0,2,0,.54,0)},'wand');
  }else if(mode===45||mode===43){
    hint='Drag to tilt or enable phone motion. Shake, swirl or turn the tree upside down.';
    action('Shake',()=>tree.impulse(1.5,1.35,.2,.7));
    action('Swirl',()=>tree.impulse(.3,.1,.1,8));
    action('Flip',()=>{flipped=!flipped;tree.motion(0,flipped?1:-1,0,0,0,0,0)});
    action(sensors?'Motion on':'Motion',toggleSensors).setAttribute('aria-pressed',String(sensors));
  }else if(mode===49){
    hint=showName+' · '+selectedShow.length+' steps. Import a sequence from Show Director.';
    action('Next step',()=>tree.nextStep(),'list');
    action('Load show',()=>$('show').click(),'folder');
  }else if(mode===46){
    hint='Follow the ember to the tip. Choose the destination effect in settings.';
    action('Ignite again',()=>start(46),'spark');
    action('Destination',adjust,'tune');
  }else if(schema[mode].audio){
    hint=track?track.name:'Load a recording from the tree or a music file to drive this effect.';
    action(track?'Audio controls':'Choose audio',music,'music');
    action('Settings',adjust,'tune');
  }else {
    if(mode===48)hint='Watch ice spread between neighboring lights, shatter and melt away.';
    if(mode===41)hint='Look for branching bolts, return strikes and rain. Contains bright flashes.';
    if(mode===44)hint='A one-minute light show with a flashing finale. Adjust Flash level in settings.';
    action('All effects',choose,'list');
    action('Play show',()=>start(49),'spark');
  }
  $('hint').textContent=hint;
}
$('rotate').onclick=()=>{spinning=!spinning;panel()};
$('pause').onclick=()=>playPause(!paused);
$('restart').onclick=()=>{if(track)playTrack();start(mode)};
$('choose').onclick=choose;
$('tune').onclick=adjust;
$('files').onclick=files;
$('sound').onclick=music;
$('close').onclick=()=>sheet.close();
sheet.onclose=()=>{$('studio').classList.remove('adjust');dirty=true};
sheet.onclick=e=>{if(e.target===sheet && e.clientY<sheet.getBoundingClientRect().top)sheet.close()};
function openSheet(title,small=false){
  content.replaceChildren();
  $('sheetTitle').textContent=title;
  sheet.classList.toggle('adjust',small);
  $('studio').classList.toggle('adjust',small);
  if(!sheet.open)sheet.showModal();
  sheet.scrollTop=0;
}
function choose(){
  openSheet('All effects');
  for(const [label,ids] of [
    ['Winter & shows',[50,45,46,47,48,41,43,44,49]],
    ['Music',schema.flatMap((s,i)=>s.audio?[i]:[])],
    ['More effects',schema.flatMap((s,i)=>!s.audio && i<43 && i!==41?[i]:[])]
  ]){
    content.append(el('h3',label));
    for(const i of ids)button(content,i+' · '+schema[i].name,()=>start(i)).setAttribute('aria-pressed',String(i===mode));
  }
}
function setting(obj,key,lo,hi,update,options=null){
  const label=el('label',key);
  const box=el(options?'select':'input');
  if(options){
    options.forEach((name,i)=>{if(name!=null)box.add(new Option(name,i))});
    box.value=obj[key];
  }else if(hi===1){
    box.type='checkbox';box.checked=!!obj[key];
  }else if(hi===0xffffff){
    box.type='color';box.value='#'+obj[key].toString(16).padStart(6,'0');
  }else{
    box.type='range';box.min=lo;box.max=hi;box.value=obj[key];
    const out=el('output',box.value);
    label.append(out);box.oninput=()=>out.value=box.value;
  }
  box.addEventListener('input',()=>{
    obj[key]=box.type==='checkbox'?+box.checked:box.type==='color'?parseInt(box.value.slice(1),16):+box.value;
    update();
  });
  label.append(box);content.append(label);
}
function adjust(){
  openSheet(names[mode],true);
  const properties=presets[mode];
  const change=()=>{if(mode===47)view.Rotation=properties['View angle'];configure()};
  const overlay=key=>key==='Layer tint'||key==='Overlays'||key.startsWith('Overlay ');
  for(const [key,lo,hi] of schema[mode].fields){
    if(overlay(key))continue;
    setting(properties,key,lo,hi,change,key==='Destination'?names.map((n,i)=>i===46?null:n):
      key==='Liquid style'?['Ocean','Champagne','Neon','Lava','Custom']:
      key==='Reactor Style'?['Stage Show','BPM Orbitals','Fireworks','Spectral Fountain','Club Beat Sync','Auto Mood']:null);
  }
  if('Overlays' in properties){
    content.append(el('h3','Overlays'));
    ['Golden sparkles','Snow','Shooting stars','Embers','Bubbles','Audio waves'].forEach((name,i)=>{
      const flags={[name]:properties.Overlays&(1<<i)};
      setting(flags,name,0,1,()=>{properties.Overlays^=1<<i;change()});
    });
  }
  for(const [key,lo,hi] of schema[mode].fields)if(overlay(key)&&key!=='Overlays')setting(properties,key,lo,hi,change);
  content.append(el('h3','Preview'));
  const redraw=()=>dirty=true;
  if(mode!==47)setting(view,'Rotation',-180,180,()=>{spinning=false;panel();redraw()});
  setting(view,'Rear LEDs',0,100,redraw);
  setting(view,'Light size',40,155,redraw);
  setting(view,'Brightness',5,100,redraw);
  if(mode!==49){
    setting(view,'Transition',0,6,change,['Instant','Crossfade','Bottom up','Rotating','Dissolve','Sphere','Spiral']);
    setting(view,'Transition (ms)',0,5000,change);
    if([1,10,11,13,14,15,16,17,22,35,36,37].includes(mode))
      setting(view,'Palette',0,15,change,['Rainbow','Stripes','Cloud','Lava','Ocean','Forest','Party','Heat','Retro','Blue white','Fairy light','Red green white','Red white','Snow','Holly','Ice']);
    button(content,'Reset effect',()=>{presets[mode]=defaults(mode);start(mode)},'restart');
  }
}

function files(){
  openSheet('Tree & shows');
  content.append(el('h3','Tree · '+count+' LEDs'),el('p',mapName));
  button(content,'Open tree map',()=>$('map').click(),'folder');
  if(mapName!=='Virtual tree')button(content,'Use virtual tree',()=>{
    positions(tree.mapTree(0));mapName='Virtual tree';sheet.close();
  });
  content.append(el('p','Use the T3D1 file from /xyz-file on your tree. Missing LEDs stay hidden.'));
  content.append(el('h3','Show Director'),el('p',showName));
  button(content,'Open show JSON',()=>$('show').click(),'folder');
  button(content,'Play Christmas demo',()=>{
    tree.loadShow(0,1,0);selectedShow=demoSteps;showName='Christmas demo';start(49);
  },'list');
  content.append(el('p','Programs, maps and tracks stay on this device. Restarting the app restores the original defaults.'));
}
function fileInput(id,open){
  $(id).onchange=async()=>{
    const f=$(id).files[0];$(id).value='';
    if(!f)return;
    try{await open(f)}catch(error){sheet.close();say(error.message)}
  };
}
fileInput('map',async file=>{
  const invalid=Error('Choose a valid 500-LED map with placed points.');
  if(file.size!==4012)throw invalid;
  const data=await file.arrayBuffer();
  new Uint8Array(tree.memory.buffer,tree.scanBuffer(),4012).set(new Uint8Array(data));
  const n=tree.mapTree(1);
  if(!n)throw invalid;
  positions(n);mapName=file.name;sheet.close();say(n+' LEDs placed');
});
fileInput('show',async file=>{
  const invalid=Error('Choose a Show Director JSON export.');
  if(file.size>32768)throw invalid;
  let p;
  try{p=JSON.parse(await file.text())}catch{throw invalid}
  if(!Array.isArray(p?.steps)||!p.steps.length||p.steps.length>20||
     typeof p.loop!=='boolean'||typeof p.shuffle!=='boolean'||
     !p.steps.every(s=>Array.isArray(s)&&s.length===22&&s.every(v=>Number.isInteger(v)&&v===(v|0))))throw invalid;
  ints(tree.showBuffer(),p.steps.length*22).set(p.steps.flat());
  if(!tree.loadShow(p.steps.length,+p.loop,+p.shuffle))throw invalid;
  showName=file.name;selectedShow=p.steps;start(49);
});

function music(){
  openSheet('Music & recordings');
  content.append(el('p',track ? track.name+' · '+track.format : 'Load a tree recording or an audio file from your phone. Playback loops while you change effects.'));
  button(content,'Choose audio file',()=>{
    audioContext ||= new AudioContext();
    audioContext.resume().catch(()=>say('Tap Play to enable audio.'));
    $('song').click();
  },'folder');
  if(track){
    button(content,'Play Music Reactor',()=>start(36),'music');
    button(content,'Replay from start',()=>{playTrack();playPause(false);sheet.close()},'restart');
    button(content,'Remove audio',()=>{
      audioSource.stop();track=audioSource=audioBuffer=null;
      $('sound').setAttribute('aria-pressed','false');sheet.close();panel();
    });
  }
  content.append(el('p','Choose a clip up to 10 minutes. Short clips use less phone memory. No microphone or internet connection is needed.'));
}
function playTrack(){
  if(audioSource)audioSource.stop();
  audioSource=audioContext.createBufferSource();audioSource.buffer=audioBuffer;
  audioSource.loop=true;audioSource.connect(audioContext.destination);
  audioStart=audioContext.currentTime;fed=0;audioSource.start(audioStart);
}
fileInput('song',async file=>{
  sheet.close();
  say('Reading audio…');
  const clip=await loadAudio(file);
  const buffer=audioContext.createBuffer(1,clip.words.length,rate);
  const samples=buffer.getChannelData(0);
  let peak=1;
  for(const word of clip.words)peak=Math.max(peak,Math.abs(word));
  for(let i=0;i<samples.length;i++)samples[i]=.76*clip.words[i]/peak;
  track=clip;audioBuffer=buffer;playTrack();
  $('sound').setAttribute('aria-pressed','true');
  start(schema[mode].audio||mode===49||presets[mode].Overlays&32?mode:36);
  say('Audio loaded');
});
function feedAudio(){
  if(!track)return;
  const until=Math.floor((audioContext.currentTime-audioStart)*rate);
  const words=track.words;
  if(until-fed>8192)fed=until-4096;
  while(fed+1024<=until){
    const block=ints(tree.audioBuffer(),1024);
    for(let i=0;i<1024;i++)block[i]=words[(fed+i)%words.length];
    tree.feed();fed+=1024;
  }
}

async function toggleSensors(){
  if(sensors){
    sensors=false;removeEventListener('devicemotion',motion);panel();return;
  }
  const fallback='Motion unavailable here. Drag the tree or use the buttons.';
  try{
    if(!window.DeviceMotionEvent)return say(fallback);
    if(DeviceMotionEvent.requestPermission && (await DeviceMotionEvent.requestPermission())!=='granted')return say(fallback);
    sign=0;sensors=true;sensorRead=0;
    addEventListener('devicemotion',motion);panel();
    setTimeout(()=>{if(sensors&&!sensorRead){toggleSensors();say(fallback)}},2000);
  }catch{say(fallback)}
}
function motion(e){
  const g=e.accelerationIncludingGravity, a=e.acceleration || {};
  if(!g||Math.hypot(g.x,g.y,g.z)<1)return;
  sensorRead=performance.now();
  if(!sign)sign=g.y>0?-1:1;
  if(paused||tilt||!(mode===45||mode===43))return;
  const k=(flipped?-sign:sign)/9.81;
  tree.motion(g.x*k,g.y*k,g.z*k,(a.x||0)/9.81,(a.y||0)/9.81,(a.z||0)/9.81,(e.rotationRate?.alpha||0)*Math.PI/180);
}
function updateFinger(e,f){
  const rect=canvas.getBoundingClientRect();
  const y=clamp((originY-e.clientY+rect.top)/scale,0,1);
  const x=clamp((e.clientX-rect.left-originX)/(scale*radius*(1-.8*y)),-1,1);
  if(e.timeStamp>f.stamp+5)f.speed=.4*f.speed+.6*(y-f.y)*1000/(e.timeStamp-f.stamp);
  Object.assign(f,{x,y,stamp:e.timeStamp});
}
canvas.onpointerdown=e=>{
  if(fingers.size>=5||!scale)return;
  if(paused&&[43,45,47].includes(mode))playPause(false);
  canvas.setPointerCapture(e.pointerId);
  let id=0;
  while([...fingers.values()].some(f=>f.id===id))id++;
  const f={id,speed:0,stamp:e.timeStamp,start:e.clientX,yaw:view.Rotation};
  updateFinger(e,f);fingers.set(e.pointerId,f);
  if(mode===47)tree.touch(f.id,0,f.x,f.y,0);
  else if(mode===43||mode===45)tilt=f;
  else{spinning=false;$('rotate').setAttribute('aria-pressed','false')}
};
canvas.onpointermove=e=>{
  const f=fingers.get(e.pointerId);
  if(!f)return;
  updateFinger(e,f);
  if(mode===47)tree.touch(f.id,1,f.x,f.y,0);
  else if(mode!==43&&mode!==45){
    view.Rotation=wrapAngle(f.yaw+(e.clientX-f.start)*240/width);dirty=true;
  }
};
canvas.onpointerup=canvas.onpointercancel=canvas.onlostpointercapture=e=>{
  const f=fingers.get(e.pointerId);if(!f)return;
  if(mode===47)tree.touch(f.id,e.type==='pointerup'?2:3,f.x,f.y,
    e.timeStamp-f.stamp>110?0:clamp(f.speed,0,8));
  if(tilt===f){tilt=null;tree.motion(0,flipped?1:-1,0,0,0,0,0)}
  fingers.delete(e.pointerId);
};
const wrapAngle=v=>((v+180)%360+360)%360-180;

// Pre-render a small atlas of colored point-spread functions. Each light gets
// a bright pin core and soft bloom without 500 blur filters on every frame.
const atlas=el('canvas'),brush=atlas.getContext('2d');
atlas.width=atlas.height=32*32;
for(let n=0;n<512;n++){
  const x=n%32*32+16,y=Math.floor(n/32)*32+16;
  const channels=[n>>6,(n>>3)&7,n&7].map(c=>Math.round(255*c/7));
  const color=channels.join(',');
  const grad=brush.createRadialGradient(x,y,0,x,y,16);
  for(const [p,a] of [[0,1],[.109,1],[.15,.53],[.26,.22],[.48,.067],[.74,.018],[1,0]])
    grad.addColorStop(p,'rgba('+color+','+a+')');
  brush.fillStyle=grad;brush.fillRect(x-16,y-16,32,32);
}
function draw(){
  if(!framePtr)return;
  if(dirty){
    const ratio=Math.min(devicePixelRatio,2.5);
    width=canvas.clientWidth;height=canvas.clientHeight;
    canvas.width=width*ratio;canvas.height=height*ratio;
    ctx.setTransform(ratio,0,0,ratio,0,0);
    scale=Math.min(width*.425/radius,height*.85/(high-low+radius*.16));
    originX=width/2;originY=height*.49+scale*(high+low)*.5;
    dirty=false;
  }
  ctx.clearRect(0,0,width,height);
  ctx.globalCompositeOperation='source-over';
  ctx.globalAlpha=1;
  const bottom=originY-low*scale;
  const rad=radius*scale;
  // Faint contact plane and reflection at the base.
  ctx.save();
  ctx.translate(originX,bottom);ctx.scale(1,.17);
  const foot=ctx.createRadialGradient(0,0,0,0,0,rad*1.2);
  foot.addColorStop(0,'#35518a5a');foot.addColorStop(1,'#20417700');
  ctx.fillStyle=foot;ctx.fillRect(-rad*1.2,-rad*1.2,rad*2.4,rad*2.4);
  ctx.lineWidth=1.6;ctx.strokeStyle='#81caff38';
  ctx.beginPath();ctx.arc(0,0,rad*1.04,0,2*Math.PI);ctx.stroke();ctx.restore();
  const a=view.Rotation*Math.PI/180,c=Math.cos(a),s=Math.sin(a),rear=view['Rear LEDs']*.01;
  const rgb=new Uint8Array(tree.memory.buffer,framePtr,1500);
  ctx.globalCompositeOperation='lighter';
  for(let i=0;i<xyz.length;i+=3){
    if(!Number.isFinite(xyz[i+1]))continue;
    const x=xyz[i]*c+xyz[i+2]*s,z=xyz[i+2]*c-xyz[i]*s,h=xyz[i+1];
    const px=originX+x*scale,py=originY-scale*(h-.151*z);
    const depth=rear+(1-rear)*clamp(.22+z/(.46*Math.hypot(x,z)||1),0,1);
    const r=rgb[i],g=rgb[i+1],b=rgb[i+2],v=Math.max(r,g,b);
    if(v<3||depth===0)continue;
    const n=Math.round(r*7/v)*64+Math.round(g*7/v)*8+Math.round(b*7/v);
    const strength=Math.pow(v/255,.78)*depth*view.Brightness*.01;
    const d=scale*.081*view['Light size']*.01*(.86+.36*strength+z*.35);
    ctx.globalAlpha=strength;
    ctx.drawImage(atlas,n%32*32,Math.floor(n/32)*32,32,32,px-d/2,py-d/2,d,d);
    if(strength>.7){
      ctx.globalAlpha=.3*(strength-.7)/.3;ctx.fillStyle='#fff';
      ctx.beginPath();ctx.arc(px,py,d*.046,0,Math.PI*2);ctx.fill();
    }
  }
  ctx.globalAlpha=1;
}
new ResizeObserver(()=>dirty=true).observe(canvas);
function frame(time){
  const dt=last?Math.min(100,Math.round(time-last)):0;
  if(!paused && (!last||dt>=15)){
    last=time;
    if(spinning)view.Rotation=wrapAngle(view.Rotation+dt*.022);
    if(mode===47)for(const f of fingers.values()){
      if(!f.sent||time-f.sent>200){tree.touch(f.id,1,f.x,f.y,0);f.sent=time}
    }
    if(mode===45||mode===43){
      if(tilt)tree.motion(.93*tilt.x,flipped?.68:-.68,tilt.y-.5,0,0,0,0);
      else if(flipped&&!sensors)tree.motion(0,1,0,0,0,0,0);
    }
    feedAudio();
    framePtr=tree.tick(dt,+!!track,+(!tilt&&!flipped&&!sensors));
    if(tree.active()!==mode){
      mode=tree.active();
      if(mode===47){spinning=false;view.Rotation=presets[47]['View angle']}
      configure();panel();
    }
    if(mode===49){
      const i=tree.stepIndex();
      $('hint').textContent='Step '+(i+1)+' of '+selectedShow.length+' · '+names[selectedShow[i][0]]+
        (tree.showEnded()?' · Finished':'');
    }
    draw();
  }else if(dirty)draw();
  requestAnimationFrame(frame);
}
document.addEventListener('visibilitychange',()=>{
  if(document.hidden){release();playPause(true)}
});
$('status').hidden=true;
positions(tree.mapTree(0));tree.loadShow(0,1,0);
start(50);
requestAnimationFrame(frame);
