// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Jérôme Soler — JSG Guitar
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Jérôme Soler — JSG Guitar
/*
    Réglages de la fenêtre de WAH AUTO (en plus des potards). Même ordre que WahSettings dans
    moteur/pedals.h : ne pas le changer (presets, projets).
*/
export const characters = ['Classique', 'Vocale', 'Funk', 'Synthé'];

export const wahFields = [
  { id: 'character', min: 0, max: 3, def: 0 },
  { id: 'low', min: 150, max: 1200, def: 350 },
  { id: 'high', min: 600, max: 5000, def: 2200 },
  { id: 'resonance', min: 10, max: 150, def: 45 },     // Q x 10
  { id: 'attack', min: 1, max: 300, def: 12 },
  { id: 'release', min: 20, max: 2000, def: 220 },
  { id: 'curve', min: 0, max: 100, def: 50 },
  { id: 'threshold', min: -80, max: -20, def: -58 },
  { id: 'lows', min: 0, max: 100, def: 20 },
  { id: 'volume', min: -12, max: 12, def: 0 },
  { id: 'reverse', min: 0, max: 1, def: 0 },
  { id: 'adapt', min: 0, max: 1, def: 1 },
];
export const wahField = Object.fromEntries(wahFields.map((f) => [f.id, f]));
export const makeWah = (changes = {}) => Object.fromEntries(wahFields.map((f) => [f.id, changes[f.id] ?? f.def]));
export const defaultWah = () => makeWah();
export const encodeWah = (w) => 'wah,' + wahFields.map((f) => w[f.id]).join(',');

export function decodeWah(text) {
  const v = String(text || '').split(',');
  if (v[0] !== 'wah') return defaultWah();
  return Object.fromEntries(wahFields.map((f, i) => {
    const x = v[i + 1] === undefined || v[i + 1] === '' ? NaN : Number(v[i + 1]);
    return [f.id, Number.isFinite(x) ? Math.min(f.max, Math.max(f.min, Math.round(x))) : f.def];
  }));
}

/** Réglages tout faits : [nom, réglages de la fenêtre, sensibilité]. */
export const wahStyles = [
  ['Départ', {}, 5],
  ['Funk rapide', { character: 2, low: 420, high: 2400, resonance: 55, attack: 5, release: 120, curve: 45, lows: 15 }, 6],
  ['Rock expressif', { character: 0, low: 380, high: 2000, resonance: 40, attack: 25, release: 350, lows: 20 }, 5],
  ['Solo qui parle', { character: 1, low: 350, high: 2200, resonance: 60, attack: 40, release: 450, curve: 50, lows: 10 }, 5],
  ['Synthé liquide', { character: 3, low: 250, high: 3200, resonance: 90, attack: 8, release: 600, curve: 40, lows: 0 }, 6],
  ['Wah à l’envers', { character: 0, low: 350, high: 2400, attack: 10, release: 300, reverse: 1 }, 5],
  ['Basse ronde', { character: 3, low: 180, high: 1500, resonance: 50, attack: 12, release: 220, lows: 55 }, 5],
];
