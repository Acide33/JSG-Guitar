// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Jérôme Soler — JSG Guitar
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Jérôme Soler — JSG Guitar
/*
    Les 12 arpèges de la pédale ARPÈGE 2 : un par note (Do, Do♯… Si).
    Même disposition que SlotData dans moteur/pedals.h ; ne pas changer l'ordre (presets, projets).
*/
export const numNotes = 12, maxSteps = 16, REST = -99, lowest = -12, highest = 24;
export const noteNames = ['Do', 'Do♯', 'Ré', 'Ré♯', 'Mi', 'Fa', 'Fa♯', 'Sol', 'Sol♯', 'La', 'La♯', 'Si'];
export const divisions = ['Noires', 'Croches', 'Triolets', 'Doubles', 'Sextolets'];

export const chordShapes = [
  ['Octave', [0, 12]], ['Quinte', [0, 7, 12]], ['Majeur', [0, 4, 7, 12]], ['Mineur', [0, 3, 7, 12]],
  ['Sus2', [0, 2, 7, 12]], ['Sus4', [0, 5, 7, 12]], ['7', [0, 4, 7, 10, 12]], ['Majeur 7', [0, 4, 7, 11, 12]],
  ['Mineur 7', [0, 3, 7, 10, 12]], ['Diminué', [0, 3, 6, 12]],
];
export const motifs = ['Monte', 'Descend', 'Aller-retour', 'Basse alternée', 'Deux octaves'];

/** Les pas d'un accord joué selon un motif. */
export function pattern(chord, motif) {
  const n = chord.length;
  if (motif === 1) return [...chord].reverse();
  if (motif === 2) return [...chord, ...chord.slice(1, -1).reverse()];
  if (motif === 3) return chord.slice(1).flatMap((x) => [0, x]);
  if (motif === 4) return [...chord, ...chord.slice(1, n).map((x) => x + 12)];
  return [...chord];
}

/** Un arpège : on, sound (-1 : celui de la pédale), division, length, gate (%), once, steps[16], levels[16]. */
export function makeArp(steps, division = 1) {
  const s = steps.slice(0, maxSteps);
  return { on: 1, sound: -1, division, length: Math.max(1, s.length), gate: 90, once: 0,
    steps: Array.from({ length: maxSteps }, (_, i) => s[i] ?? REST), levels: new Array(maxSteps).fill(100) };
}

/** 12 arpèges dans une tonalité : l'accord naturel sur les 7 notes de la gamme, une quinte sur les 5 autres. */
export function keyArps(root, minor, motif = 0, division = 1) {
  const scale = minor ? [0, 2, 3, 5, 7, 8, 10] : [0, 2, 4, 5, 7, 9, 11];
  const major = [0, 4, 7, 12], min = [0, 3, 7, 12], dim = [0, 3, 6, 12];
  const quality = minor ? [min, dim, major, min, min, major, major] : [major, min, min, major, major, min, dim];
  return Array.from({ length: numNotes }, (_, note) => {
    const degree = scale.indexOf((note - root + 12) % 12);
    return makeArp(pattern(degree >= 0 ? quality[degree] : [0, 7, 12], motif), division);
  });
}
export const defaultArps = () => keyArps(0, false);
export const copyArp = (a) => ({ ...a, steps: [...a.steps], levels: [...a.levels] });
export const copyArps = (list) => list.map(copyArp);

export const encodeArps = (list) => list.map((a) => [a.on, a.sound, a.division, a.length, a.gate, a.once, ...a.steps, ...a.levels].join(',')).join(',');

/** Relit le texte d'un preset ou d'un projet ; les arpèges de départ s'il est absent ou abîmé. */
export function decodeArps(text) {
  const size = 6 + 2 * maxSteps;
  const v = String(text || '').split(',').map(Number);
  if (v.length < numNotes * size || v.some((x) => !Number.isFinite(x))) return defaultArps();
  const limit = (x, lo, hi) => Math.min(hi, Math.max(lo, Math.round(x)));
  return Array.from({ length: numNotes }, (_, n) => {
    const f = v.slice(n * size, (n + 1) * size);
    return { on: limit(f[0], 0, 1), sound: limit(f[1], -1, 4), division: limit(f[2], 0, 4), length: limit(f[3], 1, maxSteps), gate: limit(f[4], 5, 100), once: limit(f[5], 0, 1),
      steps: f.slice(6, 6 + maxSteps).map((x) => (x === REST ? REST : limit(x, lowest, highest))), levels: f.slice(6 + maxSteps).map((x) => limit(x, 0, 100)) };
  });
}
