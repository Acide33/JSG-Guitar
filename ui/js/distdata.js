// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Jérôme Soler — JSG Guitar
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Jérôme Soler — JSG Guitar
/*
    Réglages de la fenêtre de KARAMEL (en plus des potards). Même ordre que DistortionSettings dans
    moteur/pedals.h : ne pas le changer (presets, projets).
*/
export const distCharacters = ['Karamel', 'Velours', 'Acier', 'Cosmos'];
export const boostModes = ['Volume', 'Saturation', 'Les deux'];

const f = (id, min, max, def) => ({ id, min, max, def });
export const distFields = [
  f('character', 0, 3, 0), f('grain', 0, 100, 45), f('asym', 0, 100, 35), f('bloom', 0, 100, 55), f('octave', 0, 100, 0), f('touch', 0, 100, 35),
  f('tight', 30, 500, 110), f('lows', 0, 100, 35), f('gate', -80, -30, -80), f('mix', 0, 100, 100),
  f('boostMode', 0, 2, 2), f('boostDb', 1, 20, 7), f('boostMid', 0, 12, 4),
  f('eqOn', 0, 1, 1), f('eqPlace', 0, 1, 0), f('eqWidth', 3, 40, 9),
  ...[110, 300, 800, 2500, 6000].map((hz, i) => f('f' + i, 40, 12000, hz)), ...[0, 1, 2, 3, 4].map((i) => f('g' + i, -15, 15, 0)),
];
export const distField = Object.fromEntries(distFields.map((x) => [x.id, x]));
export const makeDist = (changes = {}) => Object.fromEntries(distFields.map((x) => [x.id, changes[x.id] ?? x.def]));
export const defaultDist = () => makeDist();
export const encodeDist = (d) => 'dist,' + distFields.map((x) => d[x.id]).join(',');

export function decodeDist(text) {
  const v = String(text || '').split(',');
  if (v[0] !== 'dist') return defaultDist();
  return Object.fromEntries(distFields.map((x, i) => {
    const n = v[i + 1] === undefined || v[i + 1] === '' ? NaN : Number(v[i + 1]);
    return [x.id, Number.isFinite(n) ? Math.min(x.max, Math.max(x.min, Math.round(n))) : x.def];
  }));
}

/** Réglages tout faits : [nom, réglages de la fenêtre, [drive, tone, level]]. */
export const distStyles = [
  ['Départ', {}, [5, 6, 5]],
  ['Riff serré', { grain: 30, asym: 25, bloom: 25, touch: 20, tight: 170, lows: 50, gate: -58, g0: 2, g1: -3, g2: 1, g3: 2 }, [6.5, 6, 5]],
  ['Solo qui s’épanouit', { grain: 60, asym: 45, bloom: 85, touch: 25, tight: 130, lows: 20, boostDb: 6, boostMid: 5, g1: -1, g2: 3, g3: 1 }, [6.5, 6, 5]],
  ['Blues au toucher', { character: 1, grain: 25, asym: 60, bloom: 40, touch: 85, tight: 80, lows: 25, g2: 2, g4: -1 }, [5.5, 5.5, 5.5]],
  ['Mur d’acier', { character: 2, grain: 20, asym: 15, bloom: 15, touch: 0, tight: 200, lows: 60, gate: -52, g0: 4, g2: -5, g3: 3, g4: 2 }, [7.5, 6.5, 5]],
  ['Fuzz du cosmos', { character: 3, grain: 60, asym: 40, bloom: 80, octave: 15, touch: 30, tight: 70, lows: 30, g1: 1, g4: -2 }, [6, 5, 5]],
  ['Octave folle', { character: 0, grain: 50, asym: 20, bloom: 50, octave: 85, touch: 10, tight: 150, lows: 15, g2: 2 }, [7, 6, 5]],
  ['Basse sale', { character: 1, grain: 35, asym: 40, bloom: 35, touch: 20, tight: 250, lows: 100, mix: 75, f0: 80, g0: 3, g2: 2 }, [6, 5, 5]],
];
