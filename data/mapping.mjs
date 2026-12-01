import {
  reference,
  detector,
  reconstruct,
  mergeRescan,
  pack,
  unpack,
  rotatePointXZ,
  statuses,
} from './spatial-core.mjs';
const $ = (id) => document.getElementById(id),
  video = $('video'),
  overlay = $('overlay'),
  cloud = $('cloud');
const note = (s) => ($('message').textContent = s),
  sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));
const owner = 1 + (crypto.getRandomValues(new Uint32Array(1))[0] % 2147483646);
let n = 0,
  rings = [],
  sides = [],
  views = [],
  points = [],
  overrides = {},
  refs = [],
  marks = [],
  stream,
  run;
let yaw = 0.55,
  pitch = 0.22,
  globalRotation = 0,
  rotationPreviewTimer = 0,
  screen = [],
  draftKey,
  storageWarning = '';
const formatDeg = (d) => (d > 0 ? '+' + d : String(d)) + '°';
const labels = ['top of tree', 'bottom center', 'left base boundary', 'right base boundary'];
async function request(url, options = {}) {
  const r = await fetch(url, { cache: 'no-store', signal: AbortSignal.timeout(6500), ...options });
  if (!r.ok) throw Error((await r.text()) || 'Controller returned ' + r.status);
  return r;
}
function action(id, fn) {
  $(id).onclick = async () => {
    try {
      await fn();
    } catch (e) {
      note(e.message);
    }
  };
}
function number(id) {
  const field = $(id);
  if (!field.reportValidity() || !Number.isFinite(field.valueAsNumber))
    throw Error('Check ' + id + '.');
  return field.valueAsNumber;
}
async function command(index) {
  const body = new URLSearchParams({
    owner,
    index,
    brightness: index < 0 ? 1 : number('brightness'),
  });
  const seq = await (await request('/xyz-command', { method: 'POST', body })).text();
  if (index === -2) return;
  for (let i = 0; i < 30; i++) {
    if ((await (await request('/xyz-ack')).text()) === seq) return;
    await sleep(12);
  }
  throw Error('Tree did not confirm the LED change.');
}
function addView(angle) {
  if (!Array.from($('view').options).some((o) => +o.value === angle))
    $('view').add(new Option(angle + '°', angle));
}
function checkpoint() {
  try {
    localStorage.setItem(draftKey, JSON.stringify({ views, points, overrides }));
  } catch {
    storageWarning = ' Browser storage is unavailable. Export before leaving.';
    note(storageWarning);
  }
}
function overlayDraw() {
  const c = overlay.getContext('2d');
  c.clearRect(0, 0, overlay.width, overlay.height);
  for (const [dots, color] of [
    [marks, '#5bfba8'],
    [refs, '#ffad54'],
  ]) {
    c.fillStyle = color;
    for (const p of dots) {
      c.beginPath();
      c.arc(p.x, p.y, 3, 0, 2 * Math.PI);
      c.fill();
    }
  }
  $('guide').textContent = stream
    ? refs.length < 4
      ? 'Tap ' + labels[refs.length] + '.'
      : 'References ready. Keep the phone still.'
    : 'Open the camera to mark references.';
}
function resetRefs() {
  refs = [];
  marks = [];
  overlayDraw();
}
async function openCamera(id) {
  if (!window.isSecureContext || !navigator.mediaDevices?.getUserMedia)
    throw Error(
      'Camera access needs a secure origin. In Android Chrome, open chrome://flags/#unsafely-treat-insecure-origin-as-secure, enter ' +
        location.origin +
        ', enable it and relaunch if the flag is available. Otherwise use a trusted HTTPS origin.',
    );
  stream?.getTracks().forEach((t) => t.stop());
  stream = null;
  resetRefs();
  try {
    stream = await navigator.mediaDevices.getUserMedia({
      audio: false,
      video: id ? { deviceId: { exact: id } } : { facingMode: { ideal: 'environment' } },
    });
    video.srcObject = stream;
    await video.play();
    await sleep(650); // Let automatic metering settle before sampling manual settings.
    const track = stream.getVideoTracks()[0],
      caps = track.getCapabilities?.() || {},
      settings = track.getSettings();
    // Hold current camera values when the browser exposes manual controls.
    for (const [mode, values] of [
      ['focusMode', ['focusDistance']],
      ['exposureMode', ['exposureTime', 'iso']],
      ['whiteBalanceMode', ['colorTemperature']],
    ]) {
      if (!caps[mode]?.includes('manual')) continue;
      const hold = Object.fromEntries(
        values.filter((k) => Number.isFinite(settings[k])).map((k) => [k, settings[k]]),
      );
      if (Object.keys(hold).length)
        await track.applyConstraints({ advanced: [{ [mode]: 'manual', ...hold }] }).catch(() => {});
    }
    $('lens').replaceChildren();
    for (const d of await navigator.mediaDevices.enumerateDevices())
      if (d.kind === 'videoinput')
        $('lens').add(
          new Option(d.label || 'Camera', d.deviceId, false, d.deviceId === settings.deviceId),
        );
    const scale = Math.min(1, 480 / Math.max(video.videoWidth, video.videoHeight));
    overlay.width = Math.round(video.videoWidth * scale);
    overlay.height = Math.round(video.videoHeight * scale);
    overlayDraw();
    note('Camera ready. Check framing and mark four references.');
  } catch (e) {
    stream?.getTracks().forEach((t) => t.stop());
    stream = null;
    throw Error(
      'Camera unavailable (' +
        e.name +
        '). Check site camera permission, lens selection and other apps using the camera.',
    );
  }
}
action('camera', () => openCamera());
$('lens').onchange = () => openCamera($('lens').value).catch((e) => note(e.message));
overlay.onpointerdown = (e) => {
  if (!stream || run || refs.length >= 4) return;
  const r = overlay.getBoundingClientRect();
  refs.push({
    x: ((e.clientX - r.left) * overlay.width) / r.width,
    y: ((e.clientY - r.top) * overlay.height) / r.height,
  });
  overlayDraw();
};
action('resetRefs', resetRefs);
$('view').onchange = resetRefs;
action('add', () => {
  const a = number('angle');
  addView(a);
  $('view').value = a;
  resetRefs();
});
async function frame(ctx, delay) {
  await sleep(delay);
  if (!stream?.active || document.hidden)
    throw Error('Camera interrupted. Return to the wizard and repeat this view.');
  // Wait for a frame presented after settling. Reject stalled video.
  await new Promise((resolve, reject) => {
    const timeout = setTimeout(() => {
      video.cancelVideoFrameCallback?.(callback);
      reject(Error('Camera frame timed out.'));
    }, 1800);
    let callback;
    const done = () => {
      clearTimeout(timeout);
      resolve();
    };
    if (video.requestVideoFrameCallback) callback = video.requestVideoFrameCallback(done);
    else {
      const last = video.currentTime,
        start = performance.now();
      const poll = () => {
        if (video.currentTime !== last) done();
        else if (performance.now() - start < 1800) setTimeout(poll, 16);
      };
      poll();
    }
  });
  ctx.drawImage(video, 0, 0, overlay.width, overlay.height);
  return ctx.getImageData(0, 0, overlay.width, overlay.height).data;
}
function busy(active) {
  $('setup').disabled = $('edit').disabled = active;
  $('pause').disabled = $('cancel').disabled = !active;
  $('pause').textContent = 'Pause';
}
async function scan(targeted, probe = false) {
  if (run) return;
  if (!stream || refs.length !== 4)
    throw Error('Open the rear camera and mark all four references.');
  const basis = reference(refs),
    angle = +$('view').value;
  const ids = probe
    ? [number('probeIndex')]
    : Array.from({ length: n }, (_, i) => i).filter(
        (i) => !targeted || points[i].status !== 'mapped' || points[i].error > 0.07,
      );
  if (!ids.length) throw Error('All LEDs are resolved.');
  const delay = number('delay'),
    threshold = number('threshold'),
    confidence = number('confidence');
  number('brightness');
  const old = views.find((v) => v.angle === angle),
    obs = targeted && old ? old.obs.slice() : Array(n).fill(null);
  const canvas = document.createElement('canvas');
  canvas.width = overlay.width;
  canvas.height = overlay.height;
  const ctx = canvas.getContext('2d', { willReadFrequently: true }),
    find = detector(canvas.width, canvas.height);
  const state = (run = { paused: false, cancel: false, refresh: true });
  busy(true);
  marks = [];
  overlayDraw();
  let off,
    visible = 0;
  try {
    $('progress').max = ids.length;
    $('progress').value = 0;
    for (let k = 0; k < ids.length; k++) {
      while (state.paused && !state.cancel) {
        if (!state.refresh) {
          await command(-2);
          state.refresh = true;
        }
        await sleep(100);
      }
      if (state.cancel) return;
      if (state.refresh || k % 40 === 0) {
        await command(-1);
        off = await frame(ctx, delay);
        state.refresh = false;
      }
      const i = ids[k];
      await command(i);
      const blob = find(off, await frame(ctx, delay), threshold, confidence);
      const p = blob && basis.project(blob);
      obs[i] = null;
      if (
        p &&
        p.y >= -0.08 &&
        p.y <= 1.08 &&
        p.u >= basis.limits[0] - 0.06 &&
        p.u <= basis.limits[1] + 0.06
      ) {
        obs[i] = { ...p, c: blob.c, ix: blob.x / canvas.width, iy: blob.y / canvas.height };
        marks.push(blob);
        visible++;
        overlayDraw();
      }
      $('progress').value = k + 1;
      $('counts').textContent =
        k +
        1 +
        ' / ' +
        ids.length +
        ' · ' +
        visible +
        ' visible · ' +
        (k + 1 - visible) +
        ' obstructed';
    }
    if (state.cancel) return;
    if (probe) {
      const hit = obs[ids[0]];
      note(
        hit
          ? 'LED ' + ids[0] + ' detected at ' + Math.round(hit.c * 100) + '% confidence.'
          : 'No reliable spot. Adjust brightness, threshold or settling time.',
      );
      return;
    }
    views = views.filter((v) => v.angle !== angle);
    views.push({ angle, obs });
    const updated = reconstruct(n, views, rings, sides);
    if (targeted) {
      for (const i of ids) {
        // Keep stronger evidence acquired before importing a map or reloading.
        points[i] = mergeRescan(points[i], updated[i]);
      }
    } else points = updated;
    for (const [i, p] of Object.entries(overrides)) points[i] = p;
    checkpoint();
    refresh();
    note(
      'View complete. Move the phone and select the next view, or inspect the map.' +
        storageWarning,
    );
  } finally {
    await command(-2).catch(() => {});
    run = null;
    busy(false);
    if (state.cancel) note('Scan canceled. Completed views are preserved.');
  }
}
action('probe', () => scan(false, true));
action('scan', () => scan(false));
action('target', () => scan(true));
action('pause', () => {
  run.paused = !run.paused;
  $('pause').textContent = run.paused ? 'Resume' : 'Pause';
});
action('cancel', () => {
  run.cancel = true;
});
document.addEventListener('visibilitychange', () => {
  if (document.hidden && run) run.cancel = true;
});
addEventListener('pagehide', () => {
  if (run) run.cancel = true;
  navigator.sendBeacon('/xyz-command', new URLSearchParams({ owner, index: -2, brightness: 1 }));
  stream?.getTracks().forEach((t) => t.stop());
});

function draw() {
  const c = cloud.getContext('2d'),
    w = cloud.width,
    h = cloud.height;
  c.clearRect(0, 0, w, h);
  screen = [];
  const cy = Math.cos(yaw),
    sy = Math.sin(yaw),
    ct = Math.cos(pitch),
    st = Math.sin(pitch);
  const project = (x, y, z) => {
    const side = x * cy - z * sy,
      depth = x * sy + z * cy,
      up = y - 0.5;
    const d = depth * ct + up * st,
      scale = (h * 0.8 * +$('zoom').value) / (1 - d * 0.28);
    return { d, x: w / 2 + side * scale, y: h / 2 - (up * ct - depth * st) * scale };
  };
  const origin = project(0, 0, 0),
    front = project(0, 0, 0.36);
  c.strokeStyle = '#90eac4';
  c.lineWidth = 1.5;
  c.beginPath();
  c.moveTo(origin.x, origin.y);
  c.lineTo(front.x, front.y);
  c.stroke();
  c.fillStyle = '#90eac4';
  c.beginPath();
  c.arc(front.x, front.y, 4, 0, Math.PI * 2);
  c.fill();
  c.font = '12px system-ui, sans-serif';
  c.fillText('Front 0°', front.x + 6, front.y + 4);
  points.forEach((p, i) => {
    if (p.x === null || p.y === null || p.z === null) return;
    const u = rotatePointXZ(p, globalRotation);
    screen.push({ i, ...project(u.x, u.y, u.z) });
  });
  screen.sort((a, b) => a.d - b.d);
  for (const { i, x, y } of screen) {
    const p = points[i],
      selected = i === +$('led').value;
    c.fillStyle =
      p.status === 'estimated' ? '#ffae49' : 'hsl(' + Math.round(125 * p.c) + ' 76% 56%)';
    c.beginPath();
    c.arc(x, y, selected ? 6 : 3, 0, Math.PI * 2);
    c.fill();
    if (selected) {
      c.strokeStyle = 'white';
      c.stroke();
    }
  }
}
function detail() {
  const p = points[+$('led').value];
  if (!p) return;
  for (const k of ['x', 'y', 'z']) $(k).value = p[k] === null ? '' : p[k].toFixed(4);
  $('detail').textContent =
    'LED ' +
    $('led').value +
    ' · ' +
    p.status +
    ' · ' +
    Math.round(100 * p.c) +
    '% confidence' +
    (p.error !== undefined
      ? ' · disagreement ' + (100 * p.error).toFixed(1) + '% of tree height'
      : '');
  draw();
}
function refresh() {
  $('coverage').textContent = statuses
    .map((s) => points.filter((p) => p.status === s).length + ' ' + s)
    .join(' · ');
  $('completed').textContent =
    'Completed views · ' +
    (views.map((v) => v.angle + '° (' + v.obs.filter(Boolean).length + ' visible)').join(', ') ||
      'none');
  $('missing').replaceChildren(new Option('Choose LED', ''));
  points.forEach((p, i) => {
    if (p.status !== 'mapped' || p.error > 0.07)
      $('missing').add(new Option(i + ' · ' + p.status, i));
  });
  detail();
}
let drag;
cloud.onpointerdown = (e) => {
  cloud.setPointerCapture(e.pointerId);
  drag = { x: e.clientX, y: e.clientY, yaw, pitch };
};
cloud.onpointermove = (e) => {
  if (!drag) return;
  yaw = drag.yaw + (e.clientX - drag.x) * 0.012;
  pitch = Math.max(-1.57, Math.min(1.57, drag.pitch + (e.clientY - drag.y) * 0.012));
  draw();
};
cloud.onpointercancel = () => (drag = null);
cloud.onpointerup = (e) => {
  if (drag && Math.hypot(e.clientX - drag.x, e.clientY - drag.y) < 5) {
    const r = cloud.getBoundingClientRect(),
      x = ((e.clientX - r.left) * cloud.width) / r.width,
      y = ((e.clientY - r.top) * cloud.height) / r.height;
    let nearest = 14;
    for (const p of screen) {
      const d = Math.hypot(p.x - x, p.y - y);
      if (d <= nearest) {
        nearest = d;
        $('led').value = p.i;
      }
    }
    detail();
  }
  drag = null;
};
$('pose').onchange = () => {
  [yaw, pitch] = {
    Perspective: [0.55, 0.22],
    Front: [0, 0],
    Side: [Math.PI / 2, 0],
    Top: [0, Math.PI / 2],
  }[$('pose').value];
  draw();
};
$('zoom').oninput = draw;
function updateGlobalRotationUi(deg) {
  globalRotation = Math.max(-180, Math.min(180, Math.round(deg)));
  $('globalRotation').value = String(globalRotation);
  $('globalRotationValue').textContent = formatDeg(globalRotation);
  draw();
}
async function sendGlobalRotation(deg, persist) {
  const body = new URLSearchParams({
    rotation: String(Math.max(-180, Math.min(180, Math.round(deg)))),
    persist: persist ? '1' : '0',
  });
  const res = await (await request('/xyz-rotation', { method: 'POST', body })).json();
  if (persist && Number.isFinite(res.rotation)) {
    updateGlobalRotationUi(res.rotation);
    note('Global front offset saved (' + formatDeg(res.rotation) + ').');
  }
}
$('globalRotation').oninput = () => {
  updateGlobalRotationUi(+$('globalRotation').value);
  clearTimeout(rotationPreviewTimer);
  rotationPreviewTimer = setTimeout(() => {
    sendGlobalRotation(globalRotation, false).catch(() => {});
  }, 120);
};
$('globalRotation').onchange = () => {
  clearTimeout(rotationPreviewTimer);
  updateGlobalRotationUi(+$('globalRotation').value);
  sendGlobalRotation(globalRotation, true).catch((e) => note(e.message));
};
$('globalRotationPresets').onclick = (e) => {
  const btn = e.target.closest('button[data-rot]');
  if (!btn) return;
  clearTimeout(rotationPreviewTimer);
  updateGlobalRotationUi(+btn.dataset.rot);
  sendGlobalRotation(globalRotation, true).catch((e) => note(e.message));
};
$('led').oninput = detail;
$('missing').onchange = () => {
  if ($('missing').value !== '') {
    $('led').value = $('missing').value;
    detail();
  }
};
action('verify', () => command(number('led')));
action('correct', () => {
  const i = number('led'),
    p = { x: number('x'), y: number('y'), z: number('z'), status: 'estimated', c: 0.5 };
  pack([p]);
  overrides[i] = points[i] = p;
  checkpoint();
  refresh();
  note('Manual position applied to the draft.');
});
function replaceDraft(records) {
  points = records;
  views = [];
  overrides = {};
  resetRefs();
  checkpoint();
  refresh();
}
action('restart', () => {
  if (
    confirm(
      'Discard the scans and corrections in this phone draft? Your saved tree map stays available.',
    )
  ) {
    replaceDraft(reconstruct(n, []));
    note('New draft ready.');
  }
});
action('load', async () => {
  if (confirm('Replace the phone draft with the saved tree map?')) {
    const state = await (await request('/xyz-state')).json();
    if (!state.valid) throw Error('There is no compatible saved map on this tree.');
    replaceDraft(unpack(await (await request('/xyz-file')).arrayBuffer(), n));
    note('Loaded saved map.');
  }
});
action('save', async () => {
  if (!points.some((p) => p.status === 'mapped' || p.status === 'estimated'))
    throw Error('Map at least one complete LED before saving.');
  if (!confirm('Save this draft as the active map on the tree?')) return;
  const form = new FormData();
  form.append('map', new Blob([pack(points)]), 'map.t3d');
  await request('/xyz-save', { method: 'POST', body: form });
  note('Saved to the tree.');
});
action('clear', async () => {
  if (!confirm('Clear the saved XYZ map on the tree? The phone draft stays available.')) return;
  await request('/xyz-clear', { method: 'POST' });
  note('Cleared saved map. Phone draft retained.');
});
action('export', () => {
  const a = document.createElement('a');
  a.href = URL.createObjectURL(new Blob([pack(points)]));
  a.download = 'tree-' + n + '.t3d';
  a.click();
  setTimeout(() => URL.revokeObjectURL(a.href), 2000);
});
$('import').onchange = async (e) => {
  try {
    const file = e.target.files[0];
    if (!file) return;
    if (file.size !== 12 + 8 * n) throw Error('Map size does not match this tree.');
    const imported = unpack(await file.arrayBuffer(), n);
    if (!confirm('Replace this phone draft with the imported map?')) return;
    replaceDraft(imported);
    note('Imported into draft. Inspect before saving.');
  } catch (err) {
    note(err.message);
  } finally {
    e.target.value = '';
  }
};
async function init() {
  busy(true);
  $('pause').disabled = $('cancel').disabled = true;
  const [state, ring, side] = await Promise.all(
    ['/xyz-state', '/rings/state', '/sides/state'].map(async (u) => (await request(u)).json()),
  );
  n = state.pixels;
  rings = ring.ends;
  sides = side.ends;
  updateGlobalRotationUi(Number.isFinite(state.rotation) ? state.rotation : 0);
  $('probeIndex').max = $('led').max = n - 1;
  draftKey = 'TreeLED-xyz-v1-' + (state.device || location.host) + '-' + n;
  let draft;
  try {
    draft = JSON.parse(localStorage.getItem(draftKey));
    if (draft) {
      if (draft.points.length !== n) throw Error();
      pack(draft.points);
    }
  } catch {
    draft = null;
  }
  if (draft) {
    ({ views, points, overrides } = draft);
    views.forEach((v) => addView(v.angle));
  } else
    points = state.valid
      ? unpack(await (await request('/xyz-file')).arrayBuffer(), n)
      : reconstruct(n, []);
  busy(false);
  refresh();
  note(
    draft
      ? 'Restored your phone draft.'
      : state.valid
        ? 'Showing the saved tree map.'
        : 'Ready for the first view.',
  );
}
init().catch((e) => note(e.message));
