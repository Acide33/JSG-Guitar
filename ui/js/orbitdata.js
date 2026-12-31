// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Jérôme Soler — JSG Guitar
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Jérôme Soler — JSG Guitar
/*
    Réglages de la fenêtre d'ORBITE (en plus des potards). Même ordre que OrbitSettings dans
    moteur/pedals.h : ne pas le changer (presets, projets).
*/
export const orbitPaths = ['Fixe', 'Cercle', 'Huit', 'Errance', 'Mon jeu'];
export const orbitHarmonies = ['Unisson', 'Octaves', 'Quintes', 'Suspendu', 'Majeur', 'Mineur'];

const f = (id, min, max, def) => ({ id, min, max, def });
export const orbitFields = [
  f('path', 0, 4, 1), f('amplitude', 0, 100, 45), f('speed', 1, 200, 8),
  f('size', 0, 100, 50), f('density', 0, 100, 55), f('spread', 0, 100, 80), f('reverse', 0, 100, 15),
  f('harmony', 0, 5, 2), f('harmonyAmount', 0, 100, 30),
  f('space', 0, 100, 45), f('length', 0, 100, 65), f('memory', 0, 100, 30),
  f('duck', 0, 100, 45), f('hold', 0, 100, 50),
  f('tone', 800, 16000, 9000), f('tempo', 39, 240, 120), f('volume', -12, 12, 0),
];
export const orbitField = Object.fromEntries(orbitFields.map((x) => [x.id, x]));
export const makeOrbit = (changes = {}) => Object.fromEntries(orbitFields.map((x) => [x.id, changes[x.id] ?? x.def]));
export const defaultOrbit = () => makeOrbit();
export const encodeOrbit = (o) => 'orb,' + orbitFields.map((x) => o[x.id]).join(',');

export function decodeOrbit(text) {
  const v = String(text || '').split(',');
  if (v[0] !== 'orb') return defaultOrbit();
  return Object.fromEntries(orbitFields.map((x, i) => {
    const n = v[i + 1] === undefined || v[i + 1] === '' ? NaN : Number(v[i + 1]);
    return [x.id, Number.isFinite(n) ? Math.min(x.max, Math.max(x.min, Math.round(n))) : x.def];
  }));
}

/** Voyages tout faits : [nom, réglages de la fenêtre, [x, y, mix]]. */
export const orbitStyles = [
  ['Départ', {}, [5, 5, 5]],
  ['Nuage infini', { path: 3, amplitude: 25, speed: 5, size: 75, density: 80, reverse: 10, harmonyAmount: 20, space: 65, length: 85, memory: 40, duck: 50, hold: 85 }, [1.5, 8.5, 5]],
  ['Pluie de cristal', { path: 1, amplitude: 30, speed: 12, size: 35, density: 60, spread: 100, reverse: 20, harmony: 2, harmonyAmount: 45, space: 60, length: 80, memory: 45, duck: 40, hold: 60 }, [8.5, 8.5, 4.5]],
  ['Fosse océanique', { path: 0, size: 85, density: 70, spread: 60, reverse: 30, harmony: 1, harmonyAmount: 15, space: 70, length: 90, memory: 25, duck: 55, hold: 80, tone: 3500 }, [1, 1, 5]],
  ['Robot qui rêve', { path: 2, amplitude: 60, speed: 6, size: 60, density: 50, spread: 90, reverse: 30, harmony: 2, harmonyAmount: 25, space: 30, length: 50, memory: 20, duck: 15, hold: 40 }, [8, 2, 5]],
  ['Il danse avec moi', { path: 4, amplitude: 100, size: 45, density: 60, harmony: 1, harmonyAmount: 25, space: 40, duck: 0, hold: 45 }, [5, 5, 5]],
  ['Station orbitale', { path: 1, amplitude: 90, speed: 4, size: 65, density: 65, spread: 100, reverse: 25, harmony: 3, harmonyAmount: 35, space: 55, length: 80, memory: 50, duck: 45, hold: 70 }, [5, 5, 5]],
];

/** Un voyage au hasard, mais jouable. */
export function randomOrbit() {
  const r = (lo, hi) => Math.round(lo + Math.random() * (hi - lo));
  const harmony = [0, 1, 2, 2, 2, 3][r(0, 5)];      // ni majeur ni mineur : ils ne vont pas à toutes les notes
  return [makeOrbit({
    path: r(0, 4), amplitude: r(15, 100), speed: Math.round(Math.exp(Math.log(3) + Math.random() * Math.log(20))),
    size: r(10, 95), density: r(25, 90), spread: r(40, 100), reverse: r(0, 60), harmony, harmonyAmount: r(10, 55),
    space: r(15, 80), length: r(40, 95), memory: r(0, 60), duck: r(0, 65), hold: r(20, 90), tone: r(3500, 14000),
  }), [r(0, 100) / 10, r(0, 100) / 10, 5]];
}
