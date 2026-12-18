import {unpack} from '../data/spatial-core.mjs';

// XYZ and RGB each have three components per LED. Preserve wire offsets
// even when a scan only placed some of the LEDs.
export function scanViews(data, count) {
  const measured = [], placed = [];
  unpack(data, count).forEach(({status}, i) => {
    if (status === 'mapped') measured.push(3 * i);
    if (status === 'mapped' || status === 'estimated') placed.push(3 * i);
  });
  return {placed, measured};
}

// Camera coordinates, positive Z toward the viewer. Use angle around
// the trunk so the narrow tip gets the same shading as the wide base.
export function ledVisibility(x, z, farSide) {
  if (x === 0 && z === 0) return 1;
  if (z <= 0) return farSide;
  // Fade in along the silhouette instead of popping on during rotation.
  const t = Math.min(1, z / (0.32 * Math.hypot(x, z)));
  return farSide + (1 - farSide) * t * t * (3 - 2 * t);
}
