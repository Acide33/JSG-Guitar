// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Jérôme Soler — JSG Guitar
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Jérôme Soler — JSG Guitar
/*
    Fenêtre de réglage d'ORBITE : la carte des quatre mondes, où le point voyage en direct, le gel,
    et tous les réglages fins.
*/
import { pedals, knobToReal, knobToPosition, slotsPerRow, numSlots } from './data.js';
import * as S from './state.js';
import { el, place, button, floatingWindow, barSlider, tapButton, showMenu } from './widgets.js';
import { orbitPaths, orbitHarmonies, orbitField, makeOrbit, orbitStyles, randomOrbit } from './orbitdata.js';

const width = 1080, height = 512;
const PX = 0, PY = 1, MIX = 2, FREEZE = 3;
const fr = (v, d = 1) => v.toFixed(d).replace('.', ',');
const font = '"Segoe UI", Roboto, Arial, sans-serif';
const worlds = [      // nom, coin (x, y), couleur
  ['NUAGE', 0, 1, [122, 178, 255], 'nappes'], ['CRISTAL', 1, 1, [150, 255, 236], 'éclats à l’octave'],
  ['ABYSSE', 0, 0, [120, 92, 255], 'profondeurs'], ['MACHINE', 1, 0, [255, 110, 170], 'fragments en rythme'],
];
const mixColour = (x, y) => [0, 1, 2].map((k) => Math.round(worlds.reduce((s, w) => s + w[3][k] * (w[1] ? x : 1 - x) * (w[2] ? y : 1 - y), 0)));

export function createOrbitWindow({ plugin, audio }) {
  const type = pedals.findIndex((p) => p.id === 'orbite');
  const knobs = pedals[type].knobs;
  let slot = -1, win = null, update = () => {}, drawMap = () => {};
  let live = null;            // [x, y] du point en direct
  let level = 0, frame = 0, history = [];
  const point = [0.5, 0.5], trail = [], dust = [];

  const pos = (k) => S.slotKnob(slot, k);
  const real = (k) => knobToReal(knobs[k], pos(k));
  const set = (k, value) => { S.setSlotKnob(slot, k, knobToPosition(knobs[k], value)); update(); };
  const orbit = () => S.slotData[slot];
  const change = (id, v) => {
    S.setSlotData(slot, { ...orbit(), [id]: Math.min(orbitField[id].max, Math.max(orbitField[id].min, Math.round(v))) });
    update();
  };
  const frozen = () => real(FREEZE) > 0.5;
  /** Change tout d'un coup ; REVENIR retrouve l'état d'avant. */
  const travel = ([settings, k]) => {
    history.push([{ ...orbit() }, [real(PX), real(PY), real(MIX)]]);
    if (history.length > 30) history.shift();
    apply(settings, k);
  };
  const apply = (settings, k) => { S.setSlotData(slot, settings); k.forEach((v, i) => set(i, v)); };

  function build() {
    const { e, subtitle } = floatingWindow({ x: (1536 - width) / 2, y: 142, w: width, h: height, title: 'ORBITE', onClose: close });
    win = e;
    const updates = [];
    const add = (b) => { updates.push(b.update); return b; };
    const label = (x, y, text, w = 200) => { const l = place(el('div', 'label', e), x, y, w, 16); l.textContent = text; return l; };
    const small = (o) => { const b = button(e, { h: 28, ...o }); b.e.classList.add('small'); return b; };

    const power = small({ x: width - 176, y: 6, w: 122, h: 24, text: '', onClick: () => S.setSlotOn(slot, !S.slotOn(slot)), toggle: () => S.slotOn(slot) });
    updates.push(() => { power.update(); power.e.textContent = S.slotOn(slot) ? 'ALLUMÉE' : 'ÉTEINTE'; });

    //--- La carte des mondes
    const M = 404;
    const map = place(el('canvas', 'a2canvas', e), 18, 46, M, M);
    map.title = 'Cliquer ou glisser : le centre du voyage';
    const g = map.getContext('2d');
    drawMap = () => {
      const s = (window.devicePixelRatio || 1) * 1.25;
      if (map.width !== Math.round(M * s)) map.width = map.height = Math.round(M * s);
      g.setTransform(s, 0, 0, s, 0, 0);
      const o = orbit(), cold = frozen();
      g.fillStyle = '#05060a'; g.fillRect(0, 0, M, M);
      for (const [name, wx, wy, c, hint] of worlds) {
        const cx = wx * M, cy = (1 - wy) * M, near = (wx ? point[0] : 1 - point[0]) * (wy ? point[1] : 1 - point[1]);
        const glow = g.createRadialGradient(cx, cy, 0, cx, cy, M * 0.72);
        glow.addColorStop(0, `rgba(${c},${0.34 + 0.5 * near})`); glow.addColorStop(1, `rgba(${c},0)`);
        g.fillStyle = glow; g.fillRect(0, 0, M, M);
        g.textAlign = wx ? 'right' : 'left';
        const tx = wx ? M - 14 : 14, ty = wy ? 24 : M - 26;
        g.font = `700 14px ${font}`; g.fillStyle = `rgba(${c},${0.65 + 0.35 * near})`; g.fillText(name, tx, ty);
        g.font = `400 11px ${font}`; g.fillStyle = 'rgba(221,225,232,0.6)'; g.fillText(hint, tx, ty + 15);
      }
      // Le trajet prévu
      const cx = pos(PX) * M, cy = (1 - pos(PY)) * M, r = o.amplitude * 0.005 * M;
      g.strokeStyle = 'rgba(255,255,255,0.22)'; g.lineWidth = 1.2; g.setLineDash([3, 5]); g.beginPath();
      if (o.path === 1) g.arc(cx, cy, r, 0, 2 * Math.PI);
      else if (o.path === 2) for (let i = 0; i <= 80; i++) { const t = i / 80 * 2 * Math.PI, x = cx + r * Math.sin(t), y = cy - r * 0.7 * Math.sin(2 * t); if (i) g.lineTo(x, y); else g.moveTo(x, y); }
      else if (o.path === 3) g.rect(cx - r, cy - r, 2 * r, 2 * r);
      else if (o.path === 4) { g.moveTo(cx - r * 0.6, cy + r * 0.6); g.lineTo(cx + r, cy - r); }
      g.stroke(); g.setLineDash([]);
      g.strokeStyle = 'rgba(255,255,255,0.5)'; g.beginPath(); g.moveTo(cx - 6, cy); g.lineTo(cx + 6, cy); g.moveTo(cx, cy - 6); g.lineTo(cx, cy + 6); g.stroke();
      // La poussière d'étoiles : un éclat par grain, ou presque
      for (const d of dust) { g.fillStyle = `rgba(${d.c},${Math.min(1, d.life * 1.2)})`; g.beginPath(); g.arc(d.x, d.y, d.r * (0.5 + d.life * 0.5), 0, 2 * Math.PI); g.fill(); }
      for (let i = 1; i < trail.length; i++) {
        g.strokeStyle = `rgba(255,255,255,${0.55 * i / trail.length})`; g.lineWidth = 3 * i / trail.length;
        g.beginPath(); g.moveTo(trail[i - 1][0] * M, (1 - trail[i - 1][1]) * M); g.lineTo(trail[i][0] * M, (1 - trail[i][1]) * M); g.stroke();
      }
      // Le point
      const x = point[0] * M, y = (1 - point[1]) * M, c = cold ? [190, 240, 255] : mixColour(point[0], point[1]);
      const halo = g.createRadialGradient(x, y, 0, x, y, 34 + 30 * level);
      halo.addColorStop(0, `rgba(${c},0.9)`); halo.addColorStop(0.25, `rgba(${c},0.4)`); halo.addColorStop(1, `rgba(${c},0)`);
      g.fillStyle = halo; g.beginPath(); g.arc(x, y, 34 + 30 * level, 0, 2 * Math.PI); g.fill();
      g.fillStyle = '#fff'; g.beginPath(); g.arc(x, y, 6.5, 0, 2 * Math.PI); g.fill();
      if (cold) {
        g.strokeStyle = 'rgba(190,240,255,0.9)'; g.lineWidth = 2; g.beginPath();
        for (let i = 0; i < 6; i++) { const a = i * Math.PI / 3; g.moveTo(x + 11 * Math.cos(a), y + 11 * Math.sin(a)); g.lineTo(x + 20 * Math.cos(a), y + 20 * Math.sin(a)); }
        g.stroke();
        g.strokeStyle = 'rgba(190,240,255,0.55)'; g.lineWidth = 3; g.strokeRect(2, 2, M - 4, M - 4);
      }
    };
    updates.push(() => { if (!frame) drawMap(); });
    const aim = (ev) => {
      const r = map.getBoundingClientRect();
      const x = Math.min(1, Math.max(0, (ev.clientX - r.left) / r.width)), y = Math.min(1, Math.max(0, 1 - (ev.clientY - r.top) / r.height));
      S.setSlotKnob(slot, PX, Math.round(x * 100) / 100);
      S.setSlotKnob(slot, PY, Math.round(y * 100) / 100);
      update();
    };
    let down = false;
    map.addEventListener('pointerdown', (ev) => { if (ev.button !== 0) return; down = true; map.setPointerCapture(ev.pointerId); aim(ev); });
    map.addEventListener('pointermove', (ev) => { if (down) aim(ev); });
    map.addEventListener('pointerup', () => { down = false; });
    map.addEventListener('pointercancel', () => { down = false; });

    small({ x: 18, y: 466, w: 148, text: 'VOYAGES ▾', tooltip: 'Réglages tout faits', onClick: (ev) => showMenu(orbitStyles.map(([name, settings, k]) => ({ text: name, onClick: () => travel([makeOrbit(settings), k]) })), ev.currentTarget) });
    small({ x: 172, y: 466, w: 140, text: 'ÉTONNE-MOI', tooltip: 'Un voyage au hasard, mais jouable', onClick: () => travel(randomOrbit()) });
    const back = small({ x: 318, y: 466, w: 104, text: 'REVENIR', tooltip: 'Retrouver le réglage d’avant', onClick: () => { const last = history.pop(); if (last) apply(...last); update(); } });
    updates.push(() => { back.e.disabled = !history.length; });

    //--- À droite
    const X = 442, WW = width - X - 18, col = (WW - 40) / 3, cx = (i) => X + i * (col + 20);
    const freeze = button(e, { x: X, y: 46, w: 212, h: 44, text: '', tooltip: 'Fige l’instant sans fin : jouez par-dessus', onClick: () => set(FREEZE, frozen() ? 0 : 1), toggle: frozen });
    freeze.e.classList.add('gelbtn');
    updates.push(() => { freeze.update(); freeze.e.textContent = frozen() ? 'INSTANT GELÉ' : 'GELER L’INSTANT'; });
    const help = place(el('div', 'hint', e), X + 226, 46, WW - 226, 44);
    help.style.textAlign = 'left'; help.style.fontSize = '12px';
    help.textContent = 'La pédale capture votre guitare et la reconstruit en fragments. Le point choisit le monde. Jouez un accord, gelez-le, puis jouez votre solo par-dessus.';

    label(X, 108, 'TRAJET', 60);
    orbitPaths.forEach((text, i) => add(small({ x: X + 84 + i * 107, y: 101, w: 103, text, tooltip: i === 4 ? 'Le point bouge avec la force du jeu' : '', onClick: () => change('path', i), toggle: () => orbit().path === i })));
    label(X, 142, 'HARMONIE', 80);
    orbitHarmonies.forEach((text, i) => add(small({ x: X + 84 + i * 89, y: 135, w: 86, text, tooltip: i > 3 ? 'Pour des notes seules qui vont avec cet accord' : '', onClick: () => change('harmony', i), toggle: () => orbit().harmony === i })));

    const slider = (i, name, tip, text, get, setPos, nudge, reset) => {
      const x = cx(i % 3), y = 178 + Math.floor(i / 3) * 47, l = label(x, y, '', col);
      updates.push(() => { l.textContent = `${name} : ${text()}`; });
      return add(barSlider(e, { x, y: y + 13, w: col, tooltip: tip, get, set: setPos, nudge, reset }));
    };
    const field = (i, id, name, tip, text = (v) => v + ' %', log = false) => {
      const f = orbitField[id];
      slider(i, name, tip, () => text(orbit()[id]),
        () => (log ? Math.log(orbit()[id] / f.min) / Math.log(f.max / f.min) : (orbit()[id] - f.min) / (f.max - f.min)),
        (p) => change(id, log ? f.min * Math.pow(f.max / f.min, p) : f.min + p * (f.max - f.min)),
        (d) => change(id, orbit()[id] + d * Math.max(1, Math.round((log ? orbit()[id] : f.max - f.min) / 40))),
        () => change(id, f.def));
    };
    slider(0, 'MIX', '5 : guitare et effet ; 10 : effet seul', () => fr(real(MIX)), () => pos(MIX), (p) => set(MIX, Math.round(p * 100) / 10), (d) => set(MIX, real(MIX) + d * 0.1), () => set(MIX, knobs[MIX].def));
    field(1, 'amplitude', 'TAILLE DU TRAJET', 'Jusqu’où le point s’éloigne du centre');
    field(2, 'speed', 'DURÉE D’UN TOUR', 'Vers la droite : plus rapide', (v) => fr(100 / v, v > 20 ? 1 : 0) + ' s', true);
    field(3, 'size', 'TAILLE DES GRAINS', 'Petit : poussière ; grand : nappe');
    field(4, 'density', 'DENSITÉ', 'Combien de grains en même temps');
    field(5, 'reverse', 'À L’ENVERS', 'Part des grains joués à l’envers');
    field(6, 'harmonyAmount', 'DOSE D’HARMONIE', 'Part des grains transposés selon HARMONIE');
    field(7, 'spread', 'LARGEUR STÉRÉO', 'Dispersion à gauche et à droite');
    field(8, 'memory', 'MÉMOIRE', 'Le son repasse dans la pédale et se transforme encore');
    field(9, 'space', 'ESPACE', 'Quantité de réverbération');
    field(10, 'length', 'PROFONDEUR', 'Durée de la réverbération');
    field(11, 'tone', 'LUMIÈRE', 'Bas : sombre ; haut : brillant', (v) => (v >= 1000 ? fr(v / 1000) + ' kHz' : v + ' Hz'), true);
    field(12, 'duck', 'S’EFFACE QUAND JE JOUE', 'Laisse la place à la guitare, puis revient');
    field(13, 'hold', 'PROLONGE LA NOTE', 'Continue de jouer quand la corde s’éteint', (v) => (v ? v + ' %' : 'non'));
    field(14, 'volume', 'VOLUME DE L’EFFET', '', (v) => (v > 0 ? '+' : '') + v + ' dB');

    const ty = 420, tempoLabel = label(cx(0), ty, '', col + 60);
    updates.push(() => { tempoLabel.textContent = `TEMPO DE MACHINE : ${orbit().tempo < 40 ? 'SYNC' + (plugin ? '' : ' (120)') : orbit().tempo + ' BPM'}`; });
    add(barSlider(e, { x: cx(0), y: ty + 13, w: col, get: () => (orbit().tempo - 40) / 200, set: (p) => change('tempo', 40 + p * 200), nudge: (d) => change('tempo', Math.max(40, orbit().tempo + d)), reset: () => change('tempo', 120), off: () => orbit().tempo < 40 }));
    tapButton(e, { x: cx(1), y: ty + 9, w: plugin ? (col - 6) / 2 : col, h: 28 }, (bpm) => change('tempo', bpm)).e.classList.add('small');
    if (plugin) add(small({ x: cx(1) + (col + 6) / 2, y: ty + 9, w: (col - 6) / 2, text: 'SYNC', tooltip: 'Suivre le tempo du projet', onClick: () => change('tempo', orbit().tempo < 40 ? 120 : 39), toggle: () => orbit().tempo < 40 }));
    small({ x: cx(2), y: ty + 9, w: col, text: 'PAR DÉFAUT', onClick: () => { travel([makeOrbit(), knobs.slice(0, 3).map((k) => k.def)]); set(FREEZE, 0); } });

    update = () => {
      if (slot < 0 || !orbit()) return;
      subtitle.textContent = `La guitare du futur — pédale ${slot % slotsPerRow + 1}, ${slot < slotsPerRow ? "avant l'ampli" : "après l'ampli"}`;
      updates.forEach((u) => u());
    };
  }

  /** Une image : le point glisse vers sa vraie place, la poussière naît autour et s'éteint. */
  function animate() {
    if (slot < 0 || !orbit()) { frame = 0; return; }
    frame = requestAnimationFrame(animate);
    const target = live || [pos(PX), pos(PY)];
    for (const k of [0, 1]) point[k] += (target[k] - point[k]) * 0.2;
    trail.push([...point]);
    if (trail.length > 260) trail.shift();
    const M = 404, o = orbit(), busy = live && (level > 0.03 || frozen());
    if (busy && dust.length < 140 && Math.random() < 0.25 + o.density / 130) {
      const a = Math.random() * 2 * Math.PI, d = (18 + 60 * Math.random()) * (0.5 + o.spread / 130), w = worlds[Math.floor(Math.random() * 4)];
      const near = (w[1] ? point[0] : 1 - point[0]) * (w[2] ? point[1] : 1 - point[1]);
      dust.push({ x: point[0] * M, y: (1 - point[1]) * M, vx: Math.cos(a) * d / 55, vy: Math.sin(a) * d / 55, r: 1.2 + o.size / 28 * Math.random(), life: 1, fade: 0.008 + 0.02 * (1 - o.size / 110),
        c: Math.random() < near * 1.5 ? w[3] : mixColour(point[0], point[1]) });
    }
    for (let i = dust.length - 1; i >= 0; i--) { const d = dust[i]; d.x += d.vx; d.y += d.vy; d.life -= d.fade; if (d.life <= 0) dust.splice(i, 1); }
    drawMap();
  }

  S.onRefresh(() => {
    if (slot < 0) return;
    if (S.slotTypes[slot] !== type) {      // pédale déplacée : la fenêtre la suit ; retirée : elle se ferme
      const others = [];
      for (let i = 0; i < numSlots; i++) if (S.slotTypes[i] === type) others.push(i);
      if (others.length !== 1) { close(); return; }
      slot = others[0];
    }
    update();
  });

  audio.on('m', (m) => {
    if (slot < 0) return;
    const now = m.arp?.[slot] ?? -1;
    live = now >= 0 ? [Math.floor(now / 1001) / 1000, now % 1001 / 1000] : null;
    level += (Math.min(1, Math.max(m.inPeak ?? 0, 0) * 1.5) - level) * 0.4;
  });

  function open(index) {
    if (index !== slot) history = [];
    slot = index;            // avant build() : les boutons lisent déjà les réglages
    live = null; trail.length = dust.length = 0;
    point[0] = pos(PX); point[1] = pos(PY);
    if (!win) build();
    update();
    win.classList.remove('hidden');
    if (!frame) frame = requestAnimationFrame(animate);
  }
  function close() { slot = -1; win?.classList.add('hidden'); }

  document.addEventListener('keydown', (ev) => { if (ev.key === 'Escape' && slot >= 0) close(); });
  return { open, close, toggle: (index) => (slot === index ? close() : open(index)) };
}
