const $ = id => document.getElementById(id);
const el = (tag, text) => {
  const node = document.createElement(tag);
  if (text !== undefined) node.textContent = text;
  return node;
};
const say = text => $('message').textContent = text;
const {desktop, modes, demo} = await (await fetch('/show-schema')).json();
const wand = location.pathname === '/wand';
const live = !desktop && location.hash.startsWith('#live');
const timeline = !wand && !live;
const names = modes.map(([name]) => name);
const transitions = ['Instant','Crossfade','Bottom-up wipe','Rotating wipe','Dissolve','Expanding sphere','Spiral reveal'];
const layers = ['Golden sparkles','Falling snow','Shooting stars','Rising embers','Floating bubbles','Audio shockwaves'];
const colors = n => '#' + n.toString(16).padStart(6,'0');
const pad = n => String(n).padStart(2,'0');
const clock = n => Math.floor(n/60) + ':' + pad(Math.floor(n%60));
const fields = m => modes[m][1].length ? modes[m][1] : modes[0][1];
function defaults(m) {
  const s = Array(22).fill(0);
  fields(m).forEach((f,i) => s[i] = f[3]);
  s[0] = m;
  return s;
}
function validShow(show) {
  return show && typeof show.loop==='boolean' && typeof show.shuffle==='boolean' &&
    Array.isArray(show.steps) && show.steps.length>0 && show.steps.length<=20 &&
    show.steps.every(s => Array.isArray(s) && s.length===22 && s[0]!==49 && modes[s[0]] &&
      !(s[0]===46 && s[15]===46) && s.every((v,i) => {
        const f=fields(s[0])[i];
        return Number.isInteger(v) && (f ? v>=f[1] && v<=f[2] : v===0);
      }));
}
let steps=structuredCopy(demo), selected=0, socket, active=-1, playing=-1;
let target=location.hash.length>5 ? Number(location.hash.slice(5)) : 45;
if (!modes[target] || target===49) target=45;
if (wand) target=47;
let profile=defaults(target);
function structuredCopy(rows) { return rows.map(row=>row.slice()); }
function program() { return {steps, loop:$('loop').checked, shuffle:$('shuffle').checked}; }
function install(show) {
  if (!validShow(show)) return say('This file does not contain a compatible show.');
  steps=structuredCopy(show.steps);
  $('loop').checked=show.loop;
  $('shuffle').checked=show.shuffle;
  selected=0;
  render();
}
function send(op,fields={}) {
  if(socket?.readyState!==1) return say('Waiting for the tree to connect.');
  socket.send(JSON.stringify({type:'Stage',op,...fields}));
}
function connect() {
  socket=new WebSocket((location.protocol==='https:'?'wss://':'ws://')+location.host+'/ws_control');
  socket.onopen=()=>{
    $('connection').textContent='Tree connected';
    if(!timeline) send('profile',{mode:target});
    send('status');
  };
  socket.onclose=()=>{
    $('connection').textContent='Reconnecting…';
    setTimeout(connect,1500);
  };
  socket.onmessage=event=>{
    let m;
    try { m=JSON.parse(event.data); } catch { return; }
    if(m.type!=='Stage') return;
    if(m.error) return say(m.error);
    active=m.mode;
    if(m.op==='profile' && m.step[0]===target) {
      profile=m.step; $('boot').checked=m.boot;
      if(live) render();
    }
    if(m.op==='load') install(m);
    if(m.op==='save') say('Saved on the tree. Load retrieves this sequence.');
    if(m.op==='boot') say('Startup settings saved on the tree.');
    if(m.op==='mix' || m.op==='live') say('Settings applied to the tree.');
    if(wand) $('arm').textContent=active===47?'Wand active':'Activate wand';
    if(!timeline) return;
    const running=active===49;
    $('playhead').textContent=running ?
      (m.finished?'Finished':m.paused?'Paused':'Playing')+' · Step '+(m.index+1)+' · '+clock(m.elapsed/1000) :
      (names[active] || 'Ready');
    const pause=document.querySelector('[data-op=pause],[data-op=resume]');
    pause.dataset.op=m.paused?'resume':'pause';
    pause.textContent=m.paused?'Resume':'Pause';
    document.querySelectorAll('[data-op]').forEach(b=>b.disabled=!running);
    if(playing!==(running?m.index:-1)) { playing=running?m.index:-1; list(); }
  };
}
function list() {
  if(!timeline) return;
  const rows=$('steps'), ribbon=$('ribbon');
  rows.replaceChildren(); ribbon.replaceChildren();
  $('total').textContent=steps.length+' / 20 steps · '+clock(steps.reduce((a,s)=>a+s[1],0));
  steps.forEach((s,i)=>{
    const bar=el('button',pad(i+1)), row=el('button');
    const swatch=el('i');
    swatch.style.background=bar.style.background='linear-gradient(145deg,'+colors(s[2])+','+colors(s[3])+')';
    bar.style.flex=s[1]+' 1 0';
    bar.title=names[s[0]]+' · '+s[1]+' seconds';
    row.append(el('span',pad(i+1)),swatch,el('strong',names[s[0]]),el('span',clock(s[1])));
    if(i===selected) [bar,row].forEach(b=>b.setAttribute('aria-current','step'));
    if(i===playing) row.className='playing';
    row.onclick=bar.onclick=()=>{ selected=i; render(); };
    ribbon.append(bar); rows.append(row);
  });
  $('up').disabled=!selected; $('down').disabled=selected===steps.length-1;
  $('add').disabled=$('duplicate').disabled=steps.length>=20;
  $('remove').disabled=steps.length===1;
}
function render() {
  list();
  const root=$('fields'), s=live?profile:steps[selected], m=s[0], specs=fields(m);
  root.replaceChildren();
  $('heading').textContent=live?'Live effects':'Step '+pad(selected+1);
  const group=parent=>{
    const g=el('div'); g.className='group'; parent.append(g); return g;
  };
  const section=(name,open=false)=>{
    const d=el('details'); d.open=open; d.append(el('summary',name)); root.append(d); return group(d);
  };
  function control(g,i,options,label=specs[i][0]) {
    const [,low,high]=specs[i];
    const l=el('label',label), box=el(options?'select':'input');
    box.id='param'+i;
    if(options) {
      options.forEach((v,index)=>{
        if(v!=null) box.add(new Option(v,index));
      });
      box.value=s[i];
    } else if(high===0xffffff) {
      box.type='color'; box.value=colors(s[i]);
    } else if(i===1 || i===7) {
      box.type='number'; box.min=low; box.max=high; box.value=s[i];
      box.onchange=()=>box.value=s[i];
    } else if(high===1) {
      box.type='checkbox'; box.checked=!!s[i];
    } else {
      box.type='range'; box.min=low; box.max=high; box.value=s[i];
      const out=el('output',s[i]);
      l.prepend(out);
      box.oninput=()=>out.textContent=box.value;
    }
    box.addEventListener('input',()=>{
      s[i]=box.type==='color'?parseInt(box.value.slice(1),16):
        box.type==='checkbox'?+box.checked:Math.max(low,Math.min(high,Math.round(+box.value)));
      if(i===0) {
        if(live) {
          target=s[0]; profile=defaults(target);
          history.replaceState(null,'','#live'+target);
          send('profile',{mode:target});
        } else {
          const next=defaults(s[0]);
          for(let k=4;k<14;k++) next[k]=s[k];
          steps[selected]=next;
        }
        render();
      } else if(i<=3) list();
    });
    l.append(box); g.append(l);
    if(!i) l.className='wide';
  }
  const basic=group(root);
  control(basic,0,names.map((name,id)=>id===49?null:name));
  if(!live) { control(basic,1); control(basic,4); }
  const extended=m===50 || m===41 || (m>=45 && m<=48);
  if(!live || extended) {
    control(basic,2); control(basic,3);
    control(basic,5);
  }
  if(live && !extended) root.append(el('p','Use Tree controls for this effect’s native settings. Transitions and overlay choices here apply across live modes.'));
  if(extended || !live) {
    const params=section('Effect settings',extended);
    for(let i=14;i<specs.length;i++) {
      if(m===46 && i===15) {
        if(live) control(params,i,names.map((n,j)=>j===46?null:n));
        continue;
      }
      if(m===36 && i===17) control(params,i,['Stage Show','BPM Orbitals','Fireworks','Spectral Fountain','Club Beat Sync','Auto Mood']);
      else if(m===43 && i===17) control(params,i,['Ocean','Champagne','Neon','Lava','Custom']);
      else control(params,i);
    }
    if(!live && m===46) params.append(el('p','The next step is the destination. Match step duration to sequence length for a complete ignition.'));
  }
  const reveal=section('Transition',true);
  control(reveal,6,transitions); control(reveal,7);
  const fx=section('Overlays',!!s[8]);
  const layersBox=el('div'); layersBox.className='layers'; fx.append(layersBox);
  layers.forEach((name,i)=>{
    const box=el('input'), label=el('label');
    box.type='checkbox'; box.checked=!!(s[8]&(1<<i));
    box.onchange=()=>s[8]=box.checked?s[8]|(1<<i):s[8]&~(1<<i);
    label.append(box,' '+name); layersBox.append(label);
  });
  for(let i=9;i<=13;i++) control(fx,i);
  $('startup').hidden=!(live && m===46);
  $('interactive').hidden=m!==45 && m!==47;
  $('interactive').href=m===45?'/slosh#snow':'/wand';
  $('interactive').textContent=m===45?'Motion controls →':'Wand pad →';
}
function reorder(offset) {
  const i=selected+offset;
  [steps[i],steps[selected]]=[steps[selected],steps[i]];
  selected=i; render();
}
$('up').onclick=()=>reorder(-1);
$('down').onclick=()=>reorder(1);
$('add').onclick=()=>{ steps.push(defaults(45)); selected=steps.length-1; render(); };
$('duplicate').onclick=()=>{ steps.splice(selected+1,0,steps[selected].slice()); selected++; render(); };
$('remove').onclick=()=>{ steps.splice(selected,1); selected=Math.min(selected,steps.length-1); render(); };
$('demo').onclick=()=>install({steps:demo,loop:true,shuffle:false});
$('download').onclick=()=>{
  const a=el('a'); a.href=URL.createObjectURL(new Blob([JSON.stringify(program())],{type:'application/json'}));
  a.download='ProTreeLED-show.json'; a.click(); setTimeout(()=>URL.revokeObjectURL(a.href),1500);
};
$('upload').onclick=()=>$('file').click();
$('file').onchange=async()=>{
  const f=$('file').files[0]; $('file').value='';
  if(!f) return;
  try { if(f.size>32768) throw Error(); install(JSON.parse(await f.text())); }
  catch { say('Choose a Show Director JSON export.'); }
};
$('save').onclick=()=>{
  if(!desktop) return send('save',program());
  localStorage.setItem('tree-show-v1',JSON.stringify(program())); say('Saved in this browser.');
};
$('load').onclick=()=>{
  if(!desktop) return send('load');
  const data=localStorage.getItem('tree-show-v1');
  if(data) { try { install(JSON.parse(data)); } catch { say('Could not read saved sequence.'); } } else say('No sequence saved in this browser yet.');
};
$('play').onclick=()=>{
  if(!desktop) return send('play',program());
  localStorage.setItem('tree-preview-v1',JSON.stringify(program())); location.href='/#director';
};
document.querySelectorAll('[data-op]').forEach(b=>b.onclick=()=>send(b.dataset.op));
$('live').onclick=()=>send('live',{step:profile});
$('apply').onclick=()=>send('mix',{step:profile});
$('saveBoot').onclick=()=>send('boot',{step:profile,enabled:$('boot').checked});
$('arm').onclick=()=>send('live',{step:profile});
$('wand').hidden=!wand;
$('sequence').hidden=$('queue').hidden=$('tools').hidden=!timeline;
$('actions').hidden=!live;
$('workspace').hidden=wand;
$('workspace').classList.toggle('live',live);
$('loop').checked=true;
$(wand?'wandLink':live?'liveLink':'timelineLink').setAttribute('aria-current','page');
$('storage').textContent=desktop?'Preview opens in Effect Studio. Export the file and import it on the tree to play it there.':'Play sends a copy to the tree. Changes take effect on the next Play. Save keeps one show across restarts. Export for more copies.';
if(desktop) {
  $('connection').textContent='Effect Studio';
  $('play').textContent='Preview show';
  $('liveLink').hidden=$('wandLink').hidden=true;
  document.querySelectorAll('[data-op]').forEach(b=>b.hidden=true);
  const preview=localStorage.getItem('tree-preview-v1');
  if(preview) try { install(JSON.parse(preview)); } catch { say('Could not read the last preview.'); }
} else {
  addEventListener('hashchange',()=>location.reload());
  connect();
  setInterval(()=>{ if(!document.hidden && socket?.readyState===1) send('status'); },800);
}
if(wand) startPad(); else render();

function startPad() {
  const pad=$('pad'), ctx=pad.getContext('2d'), fingers=new Map();
  const tell=(f,action)=>send('touch',{id:f.id,action,x:f.x,h:f.h,velocity:Math.max(0,Math.min(8,f.velocity||0))});
  function update(event,f) {
    const rect=pad.getBoundingClientRect();
    const h=Math.min(1,Math.max(0,(.94-(event.clientY-rect.top)/rect.height)/.88));
    const x=Math.min(1,Math.max(-1,((event.clientX-rect.left)/rect.width-.5)/(.44*(1-.8*h))));
    const dt=event.timeStamp-f.stamp;
    if(dt>5) f.velocity=.34*f.velocity+.66*(h-f.h)*1000/dt;
    Object.assign(f,{x,h,stamp:event.timeStamp});
  }
  pad.onpointerdown=e=>{
    if(active!==47) { say('Activate the wand to start painting.'); return; }
    if(fingers.size===5) return;
    let id=0;
    while([...fingers.values()].some(f=>f.id===id)) id++;
    pad.setPointerCapture(e.pointerId);
    const f={id,velocity:0,stamp:e.timeStamp,sent:performance.now(),born:performance.now()};
    update(e,f); fingers.set(e.pointerId,f); tell(f,0);
  };
  pad.onpointermove=e=>{
    const f=fingers.get(e.pointerId);
    if(!f) return;
    update(e,f); f.dirty=true;
  };
  pad.onpointerup=pad.onpointercancel=pad.onlostpointercapture=e=>{
    const f=fingers.get(e.pointerId);
    if(!f) return;
    if(e.timeStamp-f.stamp>110) f.velocity=0;
    tell(f,e.type==='pointerup'?2:3); fingers.delete(e.pointerId);
  };
  function example(velocity) {
    if(active!==47) return say('Activate the wand first.');
    const f={id:0,x:0,h:velocity?.1:.55,velocity};
    tell(f,0); tell(f,2);
  }
  $('firework').onclick=()=>example(2.4);
  $('pulse').onclick=()=>example(0);
  function draw(now) {
    const dpr=Math.min(devicePixelRatio,2), w=Math.round(pad.clientWidth*dpr), h=Math.round(pad.clientHeight*dpr);
    if(pad.width!==w || pad.height!==h) { pad.width=w; pad.height=h; }
    ctx.clearRect(0,0,w,h);
    for(let j=0;j<32;j++) {
      const y=j/31, r=.44*w*(1-.8*y);
      for(let k=0;k<2+Math.round(r/(7*dpr));k++) {
        const x=w/2-r+2*r*k/(1+Math.round(r/(7*dpr)));
        ctx.fillStyle=j%5?'#3a6279':'#60cab4';
        ctx.beginPath(); ctx.arc(x,h*(.94-.88*y),1.65*dpr,0,Math.PI*2);ctx.fill();
      }
    }
    for(const f of fingers.values()) {
      if(now-f.sent>(f.dirty?28:240) && socket?.readyState===1 && socket.bufferedAmount<4096) {
        tell(f,1); f.sent=now; f.dirty=false;
      }
      const x=w*(.5+.44*(1-.8*f.h)*f.x), y=h*(.94-.88*f.h);
      const r=dpr*(36+Math.min(55,(now-f.born)*.035));
      const halo=ctx.createRadialGradient(x,y,0,x,y,r);
      halo.addColorStop(0,'white');halo.addColorStop(.23,colors(profile[2+f.id%2]));halo.addColorStop(1,'transparent');
      ctx.fillStyle=halo; ctx.fillRect(x-r,y-r,2*r,2*r);
    }
    requestAnimationFrame(draw);
  }
  requestAnimationFrame(draw);
}
