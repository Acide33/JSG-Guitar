// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Jérôme Soler — JSG Guitar
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Jérôme Soler — JSG Guitar
/*
    Réglages de la fenêtre de GRAVITÉ (en plus des potards). Même ordre que GravitySettings dans
    moteur/pedals.h : ne pas le changer (presets, projets).
*/
export const gravityCharacters = ['Pur', 'Orgue', 'Néon', 'Verre'];
export const gravityVoices = [['down2', '−2 octaves'], ['down1', '−1 octave'], ['fifth', 'Quinte'], ['up1', '+1 octave'], ['up2', '+2 octaves']];

const f = (id, min, max, def) => ({ id, min, max, def });
export const gravityFields = [
  f('down2', 0, 100, 0), f('down1', 0, 100, 75), f('fifth', 0, 100, 0), f('up1', 0, 100, 60), f('up2', 0, 100, 0),
  f('lowOnly', 0, 100, 60), f('attack', 0, 1500, 0), f('touch', 0, 100, 0), f('width', 0, 100, 50),
  f('character', 0, 3, 0), f('tone', 500, 12000, 7000), f('lowCut', 20, 400, 30), f('volume', -12, 12, 0),
  f('launchTo', -24, 24, 12), f('launchMs', 20, 5000, 250), f('returnMs', 20, 5000, 250), f('launchMode', 0, 1, 0), f('launchAll', 0, 1, 1),
];
export const gravityField = Object.fromEntries(gravityFields.map((x) => [x.id, x]));
export const makeGravity = (changes = {}) => Object.fromEntries(gravityFields.map((x) => [x.id, changes[x.id] ?? x.def]));
export const defaultGravity = () => makeGravity();
export const encodeGravity = (g) => 'grav,' + gravityFields.map((x) => g[x.id]).join(',');

export function decodeGravity(text) {
  const v = String(text || '').split(',');
  if (v[0] !== 'grav') return defaultGravity();
  return Object.fromEntries(gravityFields.map((x, i) => {
    const n = v[i + 1] === undefined || v[i + 1] === '' ? NaN : Number(v[i + 1]);
    return [x.id, Number.isFinite(n) ? Math.min(x.max, Math.max(x.min, Math.round(n))) : x.def];
  }));
}

/** Réglages tout faits : [nom, réglages de la fenêtre, [grave, aigu, mix]]. */
export const gravityStyles = [
  ['Départ', {}, [5, 5, 5]],
  ['Bassiste fantôme', { down1: 100, up1: 0, lowOnly: 100, tone: 1800, width: 0 }, [6, 5, 5]],
  ['Orgue de cathédrale', { down2: 30, down1: 70, fifth: 40, up1: 75, up2: 45, lowOnly: 20, attack: 70, character: 1, width: 80 }, [5, 5, 7.5]],
  ['Douze cordes', { down1: 0, up1: 70, width: 90, tone: 11000, lowCut: 150 }, [5, 5, 4.5]],
  ['Néon 2084', { down2: 0, down1: 80, up1: 60, up2: 20, lowOnly: 40, character: 2, width: 70, tone: 5000 }, [5, 5, 6]],
  ['Verre céleste', { down1: 0, fifth: 25, up1: 80, up2: 60, attack: 450, character: 3, width: 100, lowCut: 200 }, [5, 5, 5.5]],
  ['Décollage', { down1: 40, up1: 40, launchTo: 24, launchMs: 1400, returnMs: 350 }, [5, 5, 5]],
  ['Plongeon', { down1: 60, up1: 0, launchTo: -12, launchMs: 500, returnMs: 200 }, [5, 5, 5]],
  ['Rebond', { down1: 50, up1: 50, launchTo: 12, launchMs: 120, returnMs: 260, launchMode: 1 }, [5, 5, 5]],
];
