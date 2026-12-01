// All lengths are fractions of the physical tree's height.
export const statuses = ['unmapped', 'partial', 'mapped', 'estimated'];
export function rotatePointXZ(p, degrees) {
  if (!p || p.x === null || p.z === null || !degrees) return p;
  const rad = (degrees * Math.PI) / 180;
  const c = Math.cos(rad),
    s = Math.sin(rad);
  return {
    ...p,
    x: p.x * c - p.z * s,
    z: p.x * s + p.z * c,
  };
}
export function reference([top, base, left, right]) {
  const dx = top.x - base.x,
    dy = base.y - top.y;
  const height2 = dx * dx + dy * dy;
  if (dy < 20 || left.x >= base.x || right.x <= base.x)
    throw Error('Mark the top, bottom center, left base and right base in order.');
  const project = ({ x, y }) => ({
    u: ((x - base.x) * dy + (y - base.y) * dx) / height2,
    y: ((x - base.x) * dx - (y - base.y) * dy) / height2,
  });
  const limits = [project(left).u, project(right).u];
  return { project, limits };
}

// Connected components of positive luminance change. Reuse phone-side work buffers.
export function detector(w, h) {
  const weights = new Uint16Array(w * h),
    queue = new Int32Array(w * h);
  return (off, on, threshold, minConfidence) => {
    for (let i = 0; i < weights.length; i++) {
      const j = 4 * i;
      const d = Math.round(
        (on[j] - off[j] + 2 * (on[j + 1] - off[j + 1]) + (on[j + 2] - off[j + 2])) / 4,
      );
      weights[i] = d >= threshold ? d : 0;
    }
    let best = null,
      runner = 0;
    for (let i = 0; i < weights.length; i++) {
      if (!weights[i]) continue;
      let end = 1,
        mass = 0,
        sx = 0,
        sy = 0,
        peak = 0;
      queue[0] = i;
      // Mark on enqueue; retain original weights in the low eight bits.
      weights[i] |= 256;
      function enqueue(n) {
        if (weights[n] > 0 && weights[n] < 256) {
          weights[n] |= 256;
          queue[end++] = n;
        }
      }
      for (let q = 0; q < end; q++) {
        const p = queue[q],
          x = p % w,
          y = Math.floor(p / w),
          weight = weights[p] & 255;
        weights[p] = 0;
        mass += weight;
        sx += weight * x;
        sy += weight * y;
        peak = Math.max(peak, weight);
        if (x > 0) enqueue(p - 1);
        if (x + 1 < w) enqueue(p + 1);
        if (y > 0) enqueue(p - w);
        if (y + 1 < h) enqueue(p + w);
      }
      if (end > w * h * 0.003) return null;
      if (end < 2) continue;
      if (!best || mass > best.mass) {
        runner = Math.max(runner, best?.mass || 0);
        best = { x: sx / mass, y: sy / mass, mass, peak };
      } else runner = Math.max(runner, mass);
    }
    if (!best || runner > 0.55 * best.mass) return null;
    const confidence = Math.min(1, best.peak / (threshold * 3)) * (1 - runner / best.mass);
    return confidence >= minConfidence ? { x: best.x, y: best.y, c: confidence } : null;
  };
}

export function reconstruct(n, views, rings = [], sides = []) {
  const points = Array.from({ length: n }, (_, i) => {
    let xx = 0,
      zz = 0,
      xz = 0,
      xu = 0,
      zu = 0,
      ys = 0,
      total = 0;
    const obs = [];
    for (const view of views) {
      const o = view.obs[i];
      if (!o || !(o.c > 0)) continue;
      const t = (view.angle * Math.PI) / 180,
        a = Math.cos(t),
        b = -Math.sin(t);
      xx += o.c * a * a;
      zz += o.c * b * b;
      xz += o.c * a * b;
      xu += o.c * a * o.u;
      zu += o.c * b * o.u;
      ys += o.c * o.y;
      total += o.c;
      obs.push({ a, b, ...o });
    }
    const det = xx * zz - xz * xz;
    let x = null,
      z = null,
      y = total ? ys / total : null,
      status = total ? 'partial' : 'unmapped';
    if (det > 0.015 * total * total) {
      x = (zz * xu - xz * zu) / det;
      z = (xx * zu - xz * xu) / det;
      status = 'mapped';
    } else if (xx > 0 && zz < 1e-6 * xx) x = xu / xx;
    else if (zz > 0 && xx < 1e-6 * zz) z = zu / zz;
    const error = total
      ? Math.sqrt(
          obs.reduce(
            (s, o) =>
              s +
              o.c * ((o.y - y) ** 2 + (status === 'mapped' ? (o.a * x + o.b * z - o.u) ** 2 : 0)),
            0,
          ) / total,
        )
      : 0;
    if (status === 'mapped' && error > 0.09) {
      // Conflicting projections are candidates for another scan.
      x = null;
      z = null;
      status = 'partial';
    }
    return { x, y, z, status, error, c: total ? total / obs.length / (1 + 12 * error) : 0 };
  });
  const group = (ends, i) => ends.findIndex((end) => end > i);
  for (let i = 0; i < n; i++) {
    const p = points[i];
    if (p.status === 'mapped') continue;
    const ring = group(rings, i),
      half = group(sides, i);
    if (p.y === null && ring >= 0) {
      p.y = (ring + 0.5) / rings.length;
      p.status = 'partial';
      p.c = 0;
    }
    // Only interpolate a short bracket supported by measured wrap boundaries.
    const same = (j) =>
      j >= 0 &&
      j < n &&
      (ring >= 0 || half >= 0) &&
      group(rings, j) === ring &&
      group(sides, j) === half &&
      points[j].status === 'mapped';
    let a = i - 1,
      b = i + 1;
    while (a >= 0 && i - a <= 3 && !same(a)) a--;
    while (b < n && b - i <= 3 && !same(b)) b++;
    if (i - a > 3 || b - i > 3 || !same(a) || !same(b)) continue;
    const l = points[a],
      r = points[b];
    if (Math.hypot(l.x - r.x, l.y - r.y, l.z - r.z) > 0.13) continue;
    const t = (i - a) / (b - a);
    const guess = l.x + t * (r.x - l.x);
    if (p.x === null && half >= 0 && (half % 2 ? guess < 0 : guess > 0)) continue;
    p.x ??= guess;
    p.z ??= l.z + t * (r.z - l.z);
    p.y ??= l.y + t * (r.y - l.y);
    p.status = 'estimated';
    p.c = Math.min(l.c, r.c) * 0.5;
  }
  return points;
}

// T3D1, uint16 count, uint16 record size, FNV-1a payload checksum, then 8-byte records.
function hash(bytes) {
  let h = 2166136261;
  for (const b of bytes.subarray(12)) h = Math.imul(h ^ b, 16777619);
  return h >>> 0;
}
export function pack(points) {
  if (!points.length || points.length > 65535) throw Error('Unsupported LED count.');
  const bytes = new Uint8Array(12 + 8 * points.length),
    d = new DataView(bytes.buffer);
  bytes.set([84, 51, 68, 49]);
  d.setUint16(4, points.length, true);
  d.setUint16(6, 8, true);
  points.forEach((p, i) => {
    const at = 12 + i * 8,
      coords = [p.x, p.y, p.z],
      s = statuses.indexOf(p.status);
    if (
      s < 0 ||
      !Number.isFinite(p.c) ||
      p.c < 0 ||
      p.c > 1 ||
      coords.some((v) => v !== null && (!Number.isFinite(v) || Math.abs(v) > 2)) ||
      (s === 0 && coords.some((v) => v !== null)) ||
      (s === 1 && (coords.every((v) => v !== null) || coords.every((v) => v === null))) ||
      (s >= 2 && coords.includes(null))
    )
      throw Error('Invalid coordinates at LED ' + i);
    coords.forEach((v, k) =>
      d.setInt16(at + 2 * k, v === null ? -32768 : Math.round(v * 10000), true),
    );
    bytes[at + 6] = s;
    bytes[at + 7] = Math.round(p.c * 255);
  });
  d.setUint32(8, hash(bytes), true);
  return bytes;
}
export function unpack(buffer, n) {
  const d = new DataView(buffer),
    bytes = new Uint8Array(buffer);
  if (
    bytes.length !== 12 + 8 * n ||
    d.getUint32(0) !== 0x54334431 ||
    d.getUint16(4, true) !== n ||
    d.getUint16(6, true) !== 8 ||
    d.getUint32(8, true) !== hash(bytes)
  )
    throw Error('Incompatible or damaged map.');
  const points = Array.from({ length: n }, (_, i) => {
    const at = 12 + 8 * i,
      coord = (k) => {
        const v = d.getInt16(at + k, true);
        return v === -32768 ? null : v / 10000;
      };
    return {
      x: coord(0),
      y: coord(2),
      z: coord(4),
      status: statuses[bytes[at + 6]],
      c: bytes[at + 7] / 255,
    };
  });
  pack(points);
  return points;
}

// An imported map has final coordinates but no source observations. Preserve
// known axes when a targeted pass supplies a complementary cardinal view.
export function mergeRescan(previous, fresh) {
  if (fresh.status === 'mapped' || fresh.error > 0.09) return fresh;
  if (previous.status === 'mapped' || fresh.status === 'unmapped') return previous;
  if (fresh.status === 'estimated' || previous.status === 'unmapped') return fresh;
  if (previous.status === 'estimated') return previous;
  const heightDifference =
    previous.c && fresh.c && previous.y !== null && fresh.y !== null
      ? Math.abs(previous.y - fresh.y)
      : 0;
  if (heightDifference > 0.09) return { ...fresh, error: heightDifference };
  const merged = { ...fresh };
  for (const axis of ['x', 'y', 'z']) merged[axis] ??= previous[axis];
  if ([merged.x, merged.y, merged.z].every(Number.isFinite)) {
    merged.status = 'mapped';
    merged.c = Math.min(previous.c, fresh.c);
  }
  return merged;
}
