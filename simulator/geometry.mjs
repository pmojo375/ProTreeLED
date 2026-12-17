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
