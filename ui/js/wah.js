// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Jérôme Soler — JSG Guitar
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Jérôme Soler — JSG Guitar
/*
    Fenêtre de réglage de la pédale WAH AUTO : la pédale qui bouge en direct, le verrou, la courbe
    du filtre et tous les réglages fins.
*/
import { pedals, knobToReal, knobToPosition, slotsPerRow, numSlots } from './data.js';
import * as S from './state.js';
import { el, place, button, floatingWindow, barSlider, showMenu, toast } from './widgets.js';
import { characters, wahField, makeWah, wahStyles } from './wahdata.js';

const width = 960, height = 500;
const SENS = 0, POS = 1, MIX = 2, LOCK = 3;
const fr = (v, d = 1) => v.toFixed(d).replace('.', ',');
const font = '"Segoe UI", Roboto, Arial, sans-serif';

export function createWahWindow({ audio }) {
  const type = pedals.findIndex((p) => p.id === 'autowah');
  const knobs = pedals[type].knobs;
  let slot = -1, win = null, update = () => {}, drawLive = () => {};
  let live = -1;            // position en direct, 0..1000 ; -1 : pas de son

  const pos = (k) => S.slotKnob(slot, k);
  const real = (k) => knobToReal(knobs[k], pos(k));
  const set = (k, value) => { S.setSlotKnob(slot, k, knobToPosition(knobs[k], value)); update(); };
  const wah = () => S.slotData[slot];
  const change = (id, value) => {
    const f = wahField[id], w = { ...wah(), [id]: Math.min(f.max, Math.max(f.min, Math.round(value))) };
    if (id === 'low') w.high = Math.max(w.high, Math.min(wahField.high.max, Math.round(w.low * 1.25)));      // garder une course utile
    if (id === 'high') w.low = Math.min(w.low, Math.max(wahField.low.min, Math.round(w.high / 1.25)));
    S.setSlotData(slot, w);
    update();
  };
  const locked = () => real(LOCK) > 0.5;
  const shown = () => (live >= 0 ? live / 1000 : locked() ? pos(POS) : wah().reverse ? 1 : 0);

  function build() {
    const { e, subtitle } = floatingWindow({ x: (1536 - width) / 2, y: 178, w: width, h: height, title: 'WAH AUTO', onClose: close });
    win = e;
    const updates = [];
    const add = (b) => { updates.push(b.update); return b; };
    const label = (x, y, text, w = 200) => { const l = place(el('div', 'label', e), x, y, w, 16); l.textContent = text; return l; };
    const small = (o) => { const b = button(e, { h: 28, ...o }); b.e.classList.add('small'); return b; };
    const canvas = (x, y, w, h, title) => { const c = place(el('canvas', 'a2canvas', e), x, y, w, h); c.title = title; return c; };
    const context = (c, w, h) => {
      const s = (window.devicePixelRatio || 1) * 1.5;
      if (c.width !== Math.round(w * s)) { c.width = Math.round(w * s); c.height = Math.round(h * s); }
      const g = c.getContext('2d');
      g.setTransform(s, 0, 0, s, 0, 0);
      g.clearRect(0, 0, w, h);
      return g;
    };
    const gesture = (c, w, fn) => {
      let down = false;
      const at = (ev) => { const r = c.getBoundingClientRect(), s = r.width / w; return { x: (ev.clientX - r.left) / s, y: (ev.clientY - r.top) / s }; };
      c.addEventListener('pointerdown', (ev) => { if (ev.button !== 0) return; down = true; c.setPointerCapture(ev.pointerId); fn(at(ev), true); });
      c.addEventListener('pointermove', (ev) => { if (down) fn(at(ev), false); });
      c.addEventListener('pointerup', () => { down = false; });
      c.addEventListener('pointercancel', () => { down = false; });
    };

    const power = small({ x: width - 176, y: 6, w: 122, h: 24, text: '', onClick: () => S.setSlotOn(slot, !S.slotOn(slot)), toggle: () => S.slotOn(slot) });
    updates.push(() => { power.update(); power.e.textContent = S.slotOn(slot) ? 'ALLUMÉE' : 'ÉTEINTE'; });

    //--- À gauche : la pédale et le verrou
    const PW = 250, PH = 196;
    const treadle = canvas(18, 46, PW, PH, 'Glisser de haut en bas : choisir une position (la pédale se verrouille dessus)');
    treadle.style.cursor = 'ns-resize';
    const drawPedal = () => {
      const g = context(treadle, PW, PH), p = shown(), lock = locked();
      g.fillStyle = '#07090d'; g.fillRect(0, 0, PW, PH);
      // Socle
      g.fillStyle = '#2a313c'; g.beginPath(); g.roundRect(22, 148, 172, 18, 4); g.fill();
      g.fillStyle = '#12161d'; g.fillRect(30, 166, 22, 6); g.fillRect(164, 166, 22, 6);
      g.fillStyle = '#4a5462'; g.beginPath(); g.moveTo(94, 148); g.lineTo(122, 148); g.lineTo(108, 118); g.fill();
      // Plateau : talon à gauche, pointe à droite ; ouverte = pointe en bas
      g.save();
      g.translate(108, 116);
      g.rotate((p - 0.5) * 0.52);
      const grad = g.createLinearGradient(0, -16, 0, 8);
      grad.addColorStop(0, lock ? '#ffd76a' : '#e08a33'); grad.addColorStop(1, lock ? '#a8740a' : '#8a4a10');
      g.fillStyle = grad; g.beginPath(); g.roundRect(-92, -14, 184, 16, 5); g.fill();
      g.strokeStyle = 'rgba(0,0,0,0.45)'; g.lineWidth = 2;
      for (let x = -78; x <= 80; x += 12) { g.beginPath(); g.moveTo(x, -12); g.lineTo(x, 0); g.stroke(); }
      g.restore();
      // Échelle
      g.fillStyle = '#1b222c'; g.beginPath(); g.roundRect(216, 26, 10, 146, 5); g.fill();
      const y = 172 - 146 * p;
      g.fillStyle = lock ? '#ffcf4a' : '#ff9a3c'; g.beginPath(); g.roundRect(216, y, 10, 172 - y, 5); g.fill();
      const yc = 172 - 146 * pos(POS);
      g.fillStyle = lock ? '#fff3c4' : '#7d838d'; g.beginPath(); g.moveTo(213, yc); g.lineTo(205, yc - 5); g.lineTo(205, yc + 5); g.fill();
      g.font = `400 11px ${font}`; g.fillStyle = '#7d838d'; g.textAlign = 'center';
      g.fillText('ouverte', 221, 17); g.fillText('fermée', 221, 188);
      g.textAlign = 'left'; g.font = `700 24px ${font}`; g.fillStyle = '#dde1e8'; g.fillText(fr(p * 10), 18, 36);
      g.font = `700 12px ${font}`; g.fillStyle = lock ? '#ffcf4a' : '#7d838d'; g.fillText(lock ? 'VERROUILLÉE' : live < 0 ? 'EN ATTENTE' : 'SUIT VOTRE JEU', 18, 54);
    };
    gesture(treadle, PW, ({ y }) => { set(POS, Math.round(Math.min(1, Math.max(0, (172 - y) / 146)) * 100) / 10); if (!locked()) set(LOCK, 1); });

    const lockButton = button(e, { x: 18, y: 252, w: PW, h: 40, text: '', onClick: () => set(LOCK, locked() ? 0 : 1), toggle: locked });
    lockButton.e.classList.add('lockbtn');
    updates.push(() => { lockButton.update(); lockButton.e.textContent = locked() ? 'DÉVERROUILLER' : `VERROUILLER SUR ${fr(real(POS))}`; });
    small({ x: 18, y: 298, w: PW, text: 'VERROUILLER ICI, MAINTENANT', tooltip: 'Garde la position où se trouve la wah au moment du clic', onClick: () => {
      const p = Math.round(shown() * 100) / 10;
      set(POS, p); set(LOCK, 1);
      toast(`Wah verrouillée sur ${fr(p)}.`);
    } });
    const position = label(18, 338, '', PW);
    updates.push(() => { position.textContent = `POSITION DU VERROU : ${fr(real(POS))}`; });
    add(barSlider(e, { x: 18, y: 352, w: PW, tooltip: '0 : fermée (grave) ; 10 : ouverte (aigu)', get: () => pos(POS), set: (p) => set(POS, Math.round(p * 100) / 10), nudge: (d) => set(POS, real(POS) + d * 0.1), reset: () => set(POS, 5) }));

    small({ x: 18, y: 398, w: PW, text: 'RÉGLAGES TOUT FAITS ▾', onClick: (ev) => showMenu(wahStyles.map(([name, settings, sens]) => ({ text: name, onClick: () => {
      S.setSlotData(slot, makeWah(settings));
      set(SENS, sens);
    } })), ev.currentTarget) });
    const help = place(el('div', 'hint', e), 18, 434, PW, 56);
    help.style.textAlign = 'left'; help.style.fontSize = '11.5px';
    help.textContent = 'Libre : la force du médiator ouvre la wah. Verrouillée : elle reste sur la position choisie, comme une pédale coincée.';

    //--- À droite : caractère, courbe du filtre, réglages
    const X = 292, WW = width - X - 18;
    label(X, 53, 'CARACTÈRE', 90);
    characters.forEach((text, i) => add(small({ x: X + 88 + i * 100, y: 46, w: 96, text, onClick: () => change('character', i), toggle: () => wah().character === i })));

    const CH = 142;
    const curve = canvas(X, 84, WW, CH, 'Glisser les deux poignées : où commence et où finit la course de la wah');
    curve.style.cursor = 'ew-resize';
    const fMin = 100, fMax = 8000;
    const xOf = (hz) => WW * Math.log(hz / fMin) / Math.log(fMax / fMin), hzOf = (x) => fMin * Math.pow(fMax / fMin, x / WW);
    const drawCurve = () => {
      const g = context(curve, WW, CH), w = wah(), p = shown(), q = w.resonance / 10;
      g.fillStyle = '#07090d'; g.fillRect(0, 0, WW, CH);
      g.fillStyle = 'rgba(255,154,60,0.10)'; g.fillRect(xOf(w.low), 0, xOf(w.high) - xOf(w.low), CH - 18);
      g.font = `400 10.5px ${font}`; g.textAlign = 'center';
      for (const hz of [200, 500, 1000, 2000, 5000]) {
        g.fillStyle = '#1b222c'; g.fillRect(xOf(hz), 0, 1, CH - 18);
        g.fillStyle = '#7d838d'; g.fillText(hz >= 1000 ? hz / 1000 + ' kHz' : hz + ' Hz', xOf(hz), CH - 5);
      }
      // Réponse du filtre à la position actuelle (mêmes formules que le moteur)
      const centre = w.low * Math.pow(w.high / w.low, p), peaks = [[centre, q]];
      if (w.character === 1) {
        const f1 = [310, 720, 520], f2 = [780, 1180, 2050], i = p < 0.5 ? 0 : 1, t = p * 2 - i, k = (w.low / 350) * (1 - p) + (w.high / 2200) * p;
        peaks[0] = [k * f1[i] * Math.pow(f1[i + 1] / f1[i], t), q * 1.3];
        peaks.push([k * f2[i] * Math.pow(f2[i + 1] / f2[i], t), q * 1.6]);
      }
      const band = (hz, [f, qq]) => { const r = hz / f; return 1 / Math.sqrt(1 + qq * qq * (r - 1 / r) ** 2); };
      const low = (hz, [f, qq]) => { const r = hz / f; return 1 / Math.sqrt((1 - r * r) ** 2 + (r / qq) ** 2); };
      const gain = (hz) => {
        const b = w.lows / 100 * low(hz, [180, 0.6]);
        if (w.character === 1) return 2.9 * band(hz, peaks[0]) + 2.6 * band(hz, peaks[1]) + b;
        if (w.character === 2) return 4.2 * band(hz, peaks[0]) + b;
        if (w.character === 3) return low(hz, peaks[0]) * (0.55 + 0.45 / q) + b;
        return 3.4 * band(hz, peaks[0]) + 0.16 * low(hz, peaks[0]) + b;
      };
      g.beginPath();
      for (let x = 0; x <= WW; x += 2) {
        const db = 20 * Math.log10(gain(hzOf(x)) + 1e-6), y = Math.min(CH - 18, Math.max(3, 24 + (12 - db) * 2.3));
        if (x) g.lineTo(x, y); else g.moveTo(x, y);
      }
      g.strokeStyle = locked() ? '#ffcf4a' : '#ff9a3c'; g.lineWidth = 2.2; g.stroke();
      g.lineTo(WW, CH - 18); g.lineTo(0, CH - 18); g.fillStyle = 'rgba(255,154,60,0.14)'; g.fill();
      for (const [hz, left] of [[w.low, true], [w.high, false]]) {
        const x = xOf(hz);
        g.fillStyle = '#9fd4ff'; g.fillRect(x - 1, 0, 2, CH - 18);
        g.beginPath(); g.roundRect(x - 6, CH / 2 - 22, 12, 24, 4); g.fill();
        g.textAlign = left ? 'right' : 'left'; g.font = `700 11.5px ${font}`;
        g.fillText(hz + ' Hz', x + (left ? -10 : 10), 15);
      }
    };
    let handle = 'low';
    gesture(curve, WW, ({ x }, first) => {
      if (first) handle = Math.abs(x - xOf(wah().low)) < Math.abs(x - xOf(wah().high)) ? 'low' : 'high';
      change(handle, hzOf(Math.min(WW, Math.max(0, x))));
    });

    label(X, 243, 'MOUVEMENT', 90);
    [['Fort = ouverte', 0], ['Fort = fermée', 1]].forEach(([text, v], i) => add(small({ x: X + 88 + i * 124, y: 236, w: 120, text, onClick: () => change('reverse', v), toggle: () => wah().reverse === v })));
    const adapt = small({ x: X + 352, y: 236, w: WW - 352, text: '', tooltip: 'La pédale apprend votre niveau de jeu : toute la course sert, micro faible ou fort', onClick: () => change('adapt', wah().adapt ? 0 : 1), toggle: () => wah().adapt });
    updates.push(() => { adapt.update(); adapt.e.textContent = `S'ADAPTE À MON JEU : ${wah().adapt ? 'OUI' : 'NON'}`; });

    // Réglages en deux colonnes. log : course logarithmique (temps)
    const col = (WW - 30) / 2;
    const row = (i, name, tip, text, get, setPos, nudge, reset) => {
      const x = X + (i % 2) * (col + 30), y = 278 + Math.floor(i / 2) * 43;
      const l = label(x, y, '', col);
      updates.push(() => { l.textContent = `${name} : ${text()}`; });
      add(barSlider(e, { x, y: y + 13, w: col, tooltip: tip, get, set: setPos, nudge, reset }));
    };
    const knobRow = (i, k, name, tip) => row(i, name, tip, () => fr(real(k)), () => pos(k), (p) => set(k, Math.round(p * 100) / 10), (d) => set(k, real(k) + d * 0.1), () => set(k, knobs[k].def));
    const fieldRow = (i, id, name, tip, text, log = false) => {
      const f = wahField[id];
      row(i, name, tip, () => text(wah()[id]),
        () => (log ? Math.log(wah()[id] / f.min) / Math.log(f.max / f.min) : (wah()[id] - f.min) / (f.max - f.min)),
        (p) => change(id, log ? f.min * Math.pow(f.max / f.min, p) : f.min + p * (f.max - f.min)),
        (d) => change(id, log ? wah()[id] + d * Math.max(1, Math.round(wah()[id] * 0.06)) : wah()[id] + d * Math.max(1, Math.round((f.max - f.min) / 60))),
        () => change(id, f.def));
    };
    knobRow(0, SENS, 'SENSIBILITÉ', 'Plus haut : elle s’ouvre même en jouant doucement');
    fieldRow(1, 'resonance', 'RÉSONANCE', 'Largeur de la bosse : bas = doux, haut = très marqué', (v) => fr(v / 10));
    fieldRow(2, 'attack', 'OUVERTURE', 'Temps pour réagir au coup de médiator', (v) => v + ' ms', true);
    fieldRow(3, 'release', 'RETOUR', 'Temps pour revenir quand la note baisse', (v) => v + ' ms', true);
    fieldRow(4, 'curve', 'RÉPONSE', 'Bas : il faut jouer fort pour ouvrir ; haut : elle s’ouvre vite', (v) => (v < 45 ? `progressive (${v})` : v > 55 ? `rapide (${v})` : `normale (${v})`));
    fieldRow(5, 'lows', 'GRAVES GARDÉS', 'Rend le grave que la wah enlève (utile à la basse)', (v) => v + ' %');
    fieldRow(6, 'threshold', 'SEUIL DU SOUFFLE', 'En dessous de ce niveau, la wah ne bouge pas', (v) => v + ' dB');
    fieldRow(7, 'volume', 'VOLUME DE LA WAH', 'Compense la perte ou le gain de volume', (v) => (v > 0 ? '+' : '') + v + ' dB');
    knobRow(8, MIX, 'MIX', '10 : wah seule ; plus bas : la guitare directe s’ajoute');
    small({ x: X + col + 30, y: 458, w: col, text: 'PAR DÉFAUT', onClick: () => { S.setSlotData(slot, makeWah()); knobs.forEach((k, i) => set(i, k.def)); } });

    drawLive = () => { drawPedal(); drawCurve(); };
    updates.push(drawLive);
    update = () => {
      if (slot < 0 || !wah()) return;
      subtitle.textContent = `Pédale ${slot % slotsPerRow + 1}, ${slot < slotsPerRow ? "avant l'ampli" : "après l'ampli"}`;
      updates.forEach((u) => u());
    };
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
    if (slot < 0 || !wah()) return;
    const now = m.arp?.[slot] ?? -1;
    if (now !== live) { live = now; drawLive(); }
  });

  function open(index) {
    slot = index;            // avant build() : les boutons lisent déjà les réglages
    live = -1;
    if (!win) build();
    update();
    win.classList.remove('hidden');
  }
  function close() { slot = -1; win?.classList.add('hidden'); }

  document.addEventListener('keydown', (ev) => { if (ev.key === 'Escape' && slot >= 0) close(); });
  return { open, close, toggle: (index) => (slot === index ? close() : open(index)) };
}
