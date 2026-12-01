import test from 'node:test';
import assert from 'node:assert/strict';
import {
  reference,
  detector,
  reconstruct,
  mergeRescan,
  pack,
  unpack,
  rotatePointXZ,
} from '../data/spatial-core.mjs';

const tree = Array.from({ length: 500 }, (_, i) => {
  const y = i / 499,
    r = (1 - y) * 0.28 + 0.012,
    t = i * 0.19;
  return { x: r * Math.cos(t), y, z: r * Math.sin(t) };
});
function simulate(angles, error = 0, perspective = 0) {
  return angles.map((angle, k) => {
    const t = ((angle + error * (k % 2 ? 1 : -1)) * Math.PI) / 180;
    const scale = 210 + k * 37,
      base = { x: 270, y: 410 },
      top = { x: 270, y: 410 - scale };
    const { project } = reference([
      top,
      base,
      { x: 270 - 0.3 * scale, y: 410 },
      { x: 270 + 0.3 * scale, y: 410 },
    ]);
    const obs = tree.map(({ x, y, z }) => {
      const depth = z * Math.cos(t) + x * Math.sin(t),
        f = 1 / (1 - perspective * depth);
      return {
        ...project({
          x: base.x + scale * f * (x * Math.cos(t) - z * Math.sin(t)),
          y: base.y - scale * y * f,
        }),
        c: 0.91,
      };
    });
    return { angle, obs };
  });
}
for (const [title, error, perspective, tolerance] of [
  ['four signed axes, unequal camera distances and one common scale', 0, 0, 1e-8],
  ['camera heading errors of 6 degrees', 6, 0, 0.04],
  ['moderate perspective distortion', 0, 0.6, 0.035],
])
  test(title, () => {
    const p = reconstruct(500, simulate([0, 90, 180, 270], error, perspective));
    p.forEach((v, i) => {
      assert.equal(v.status, 'mapped');
      assert.ok(Math.hypot(v.x - tree[i].x, v.y - tree[i].y, v.z - tree[i].z) < tolerance);
    });
  });
test('missing axes, supplementary angle, disagreement and weak observations', () => {
  const v = simulate([0, 180, 45]);
  v[2].obs[0] = null;
  v.forEach((w) => (w.obs[1] = null));
  v[1].obs[3].u += 0.5;
  v[1].obs[3].c = 0.2;
  const p = reconstruct(500, v);
  assert.equal(p[0].status, 'partial');
  assert.equal(p[0].z, null);
  assert.equal(p[1].status, 'unmapped');
  assert.equal(p[2].status, 'mapped');
  assert.equal(p[3].status, 'partial');
  assert.ok(p[3].error > 0.09 && p[3].c < p[2].c);
});
test('measured wrap and half constrain short estimates; solitary gaps remain partial', () => {
  const views = simulate([0, 90]);
  views.forEach((v) => (v.obs[400] = null));
  const a = reconstruct(500, views, [400, 500], [400, 500]);
  assert.equal(a[400].status, 'partial');
  views.forEach((v) => (v.obs[402] = null));
  const b = reconstruct(500, views, [500]);
  assert.equal(b[402].status, 'estimated');
});
test('weighted centroid, weak, oversized and ambiguous changes', () => {
  const w = 160,
    h = 100,
    off = new Uint8Array(w * h * 4),
    on = off.slice(),
    find = detector(w, h);
  function square(x, y, size, level) {
    for (let a = x; a < x + size; a++)
      for (let b = y; b < y + size; b++) on.fill(level, (b * w + a) * 4, (b * w + a) * 4 + 3);
  }
  assert.equal(find(off, on, 20, 0.5), null);
  square(9, 11, 3, 30);
  assert.equal(find(off, on, 20, 0.7), null);
  square(9, 11, 3, 180);
  assert.deepEqual(find(off, on, 20, 0.7), { x: 10, y: 12, c: 1 });
  square(30, 10, 3, 180);
  assert.equal(find(off, on, 20, 0.5), null);
  square(70, 40, 12, 220);
  assert.equal(find(off, on, 20, 0.5), null);
});
test('version, count, integrity, unknown axes and status survive persistence', () => {
  for (const n of [1, 37, 500, 777]) {
    const points = reconstruct(n, []);
    points[0] = { x: null, y: 0.1234, z: null, c: 0, status: 'partial' };
    const buf = pack(points);
    assert.equal(buf.length, 12 + n * 8);
    assert.equal(unpack(buf.buffer, n)[0].y, 0.1234);
    assert.equal(unpack(buf.buffer, n)[0].x, null);
    assert.throws(() => unpack(buf.buffer, n + 1));
    buf[0] ^= 1;
    assert.throws(() => unpack(buf.buffer, n));
    buf[0] ^= 1;
    buf[13] ^= 1;
    assert.throws(() => unpack(buf.buffer, n));
  }
  assert.throws(() => pack([{ x: 0, y: 0, z: null, c: 1, status: 'mapped' }]));
});

test('targeted scan after importing a partial map keeps measured axes', () => {
  const prior = { x: 0.21, y: 0.6, z: null, status: 'partial', c: 0.7 };
  const fresh = { x: null, y: 0.61, z: 0.13, status: 'partial', c: 0.85 };
  assert.deepEqual(mergeRescan(prior, fresh), {
    x: 0.21,
    y: 0.61,
    z: 0.13,
    status: 'mapped',
    c: 0.7,
  });
  assert.deepEqual(mergeRescan(prior, reconstruct(1, [])[0]), prior);
});

test('global mapping rotation aligns offset scans to user-frame front', () => {
  const s = Math.SQRT1_2 * 0.3;
  // Raw point captured 45 deg right of camera 0 deg becomes user-frame front (x=0, z=+r) at +45 deg offset.
  const raw45 = { x: s, y: 0.42, z: s, status: 'mapped', c: 0.9 };
  const aligned = rotatePointXZ(raw45, 45);
  assert.ok(Math.abs(aligned.x) < 1e-12);
  assert.equal(aligned.y, 0.42);
  assert.ok(Math.abs(aligned.z - 0.3) < 1e-12);

  // +90 deg moves raw right (0.3, y, 0) to front (0, y, 0.3) and raw front (0, y, 0.3) to left (-0.3, y, 0).
  const fromRight = rotatePointXZ({ x: 0.3, y: 0.5, z: 0, status: 'mapped', c: 1 }, 90);
  assert.ok(Math.abs(fromRight.x) < 1e-12);
  assert.ok(Math.abs(fromRight.z - 0.3) < 1e-12);
  const fromFront = rotatePointXZ({ x: 0, y: 0.5, z: 0.3, status: 'mapped', c: 1 }, 90);
  assert.ok(Math.abs(fromFront.x + 0.3) < 1e-12);
  assert.ok(Math.abs(fromFront.z) < 1e-12);

  // Inverse composition restores original coordinates.
  const roundTrip = rotatePointXZ(rotatePointXZ({ x: 0.17, y: 0.73, z: -0.24, status: 'mapped', c: 0.8 }, 45), -45);
  assert.ok(Math.abs(roundTrip.x - 0.17) < 1e-12);
  assert.equal(roundTrip.y, 0.73);
  assert.ok(Math.abs(roundTrip.z + 0.24) < 1e-12);

  // 0 deg and partial/missing axes are preserved safely.
  const partial = { x: null, y: 0.5, z: 0.2, status: 'partial', c: 0.3 };
  assert.equal(rotatePointXZ(partial, 45), partial);
  assert.equal(rotatePointXZ(raw45, 0), raw45);
});
