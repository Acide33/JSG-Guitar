// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Jérôme Soler — JSG Guitar
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Jérôme Soler — JSG Guitar
/*
    Fenêtre de réglage de GRAVITÉ : les cinq voix à tirer à la souris, le saut, la matière et les
    réglages fins.
*/
import { pedals, knobToReal, knobToPosition, slotsPerRow, numSlots } from './data.js';
import * as S from './state.js';
import { el, place, button, floatingWindow, barSlider, showMenu } from './widgets.js';
import { gravityCharacters, gravityVoices, gravityField, makeGravity, gravityStyles } from './gravitydata.js';

const width = 1040, height = 506;
const LOW = 0, HIGH = 1, MIX = 2, JUMP = 3;
const fr = (v, d = 1) => v.toFixed(d).replace('.', ',');
const signed = (v) => (v > 0 ? '+' : v < 0 ? '−' : '') + Math.abs(v);
const font = '"Segoe UI", Roboto, Arial, sans-serif';
const colours = ['#ff5a5a', '#ff9a4a', '#ffd85a', '#58d8ff', '#a08cff'];     // du grave à l'aigu
const intervals = { '-24': '2 octaves dessous', '-12': '1 octave dessous', '-7': 'quinte dessous', '-5': 'quarte dessous', 0: 'aucun', 5: 'quarte dessus', 7: 'quinte dessus', 12: '1 octave dessus', 19: 'octave et quinte', 24: '2 octaves dessus' };

export function createGravityWindow({ audio }) {
  const type = pedals.findIndex((p) => p.id === 'gravite');
  const knobs = pedals[type].knobs;
  let slot = -1, win = null, update = () => {}, draw = () => {};
  let force = 0, travel = 0;          // en direct : force du jeu et avancée du saut, 0..1

  const pos = (k) => S.slotKnob(slot, k);
  const real = (k) => knobToReal(knobs[k], pos(k));
  const set = (k, value) => { S.setSlotKnob(slot, k, knobToPosition(knobs[k], value)); update(); };
  const grav = () => S.slotData[slot];
  const change = (id, v) => {
    S.setSlotData(slot, { ...grav(), [id]: Math.min(gravityField[id].max, Math.max(gravityField[id].min, Math.round(v))) });
    update();
  };
  const jumping = () => real(JUMP) > 0.5;

  function build() {
    const { e, subtitle } = floatingWindow({ x: (1536 - width) / 2, y: 146, w: width, h: height, title: 'GRAVITÉ', onClose: close });
    win = e;
    const updates = [];
    const add = (b) => { updates.push(b.update); return b; };
    const label = (x, y, text, w = 200) => { const l = place(el('div', 'label', e), x, y, w, 16); l.textContent = text; return l; };
    const small = (o) => { const b = button(e, { h: 28, ...o }); b.e.classList.add('small'); return b; };

    const power = small({ x: width - 176, y: 6, w: 122, h: 24, text: '', onClick: () => S.setSlotOn(slot, !S.slotOn(slot)), toggle: () => S.slotOn(slot) });
    updates.push(() => { power.update(); power.e.textContent = S.slotOn(slot) ? 'ALLUMÉE' : 'ÉTEINTE'; });

    //--- Les cinq voix, et la jauge du saut
    const CW = 470, CH = 250, top = 34, floor = CH - 30, colW = 78, x0 = 8;
    const tower = place(el('canvas', 'a2canvas', e), 18, 46, CW, CH);
    tower.title = 'Tirer une colonne : volume de la voix. Double-clic : 0. À droite : la hauteur du saut.';
    tower.style.cursor = 'ns-resize';
    const g = tower.getContext('2d');
    const gaugeX = x0 + 5 * colW + 40, yJump = (semitones) => (top + floor) / 2 - semitones / 24 * (floor - top) / 2;
    draw = () => {
      const s = (window.devicePixelRatio || 1) * 1.5, d = grav();
      if (tower.width !== Math.round(CW * s)) { tower.width = Math.round(CW * s); tower.height = Math.round(CH * s); }
      g.setTransform(s, 0, 0, s, 0, 0);
      g.fillStyle = '#06080d'; g.fillRect(0, 0, CW, CH);
      g.textAlign = 'center';
      gravityVoices.forEach(([id, name], i) => {
        const x = x0 + i * colW, v = d[id] / 100, h = (floor - top) * v, c = colours[i];
        g.fillStyle = '#0f141c'; g.beginPath(); g.roundRect(x + 14, top, colW - 28, floor - top, 6); g.fill();
        const scale = Math.min(1, real(i < 2 ? LOW : HIGH) / 5);      // les potards GRAVE et AIGU
        if (v > 0) {
          g.globalAlpha = 0.35 + 0.35 * scale; g.fillStyle = c;
          g.beginPath(); g.roundRect(x + 14, floor - h, colW - 28, h, 6); g.fill();
          g.globalAlpha = Math.min(1, 0.25 + force) * scale;           // ce qui sonne en ce moment
          const lit = h * Math.min(1, force * 1.4);
          g.beginPath(); g.roundRect(x + 20, floor - lit, colW - 40, lit, 5); g.fill();
          g.globalAlpha = 1;
        }
        g.fillStyle = '#fff'; g.beginPath(); g.roundRect(x + 10, floor - h - 2.5, colW - 20, 5, 2.5); g.fill();
        g.font = `700 13px ${font}`; g.fillStyle = v ? c : '#59606b'; g.fillText(d[id] + ' %', x + colW / 2, 22);
        g.font = `400 11.5px ${font}`; g.fillStyle = v ? '#dde1e8' : '#7d838d'; g.fillText(name, x + colW / 2, CH - 10);
      });
      // La jauge
      g.strokeStyle = '#2b3340'; g.lineWidth = 2; g.beginPath(); g.moveTo(gaugeX, top); g.lineTo(gaugeX, floor); g.stroke();
      for (const t of [24, 12, 0, -12, -24]) { g.fillStyle = '#4a5462'; g.fillRect(gaugeX - 7, yJump(t) - 0.5, 14, 1); }
      const target = yJump(d.launchTo), eased = travel * travel * (3 - 2 * travel), now = yJump(d.launchTo * eased);
      g.strokeStyle = 'rgba(120,220,255,0.55)'; g.setLineDash([3, 4]); g.beginPath(); g.moveTo(gaugeX, yJump(0)); g.lineTo(gaugeX, target); g.stroke(); g.setLineDash([]);
      g.strokeStyle = '#78dcff'; g.beginPath(); g.arc(gaugeX, target, 8, 0, 2 * Math.PI); g.stroke();
      const halo = g.createRadialGradient(gaugeX, now, 0, gaugeX, now, 18);
      halo.addColorStop(0, travel > 0 ? 'rgba(120,220,255,0.9)' : 'rgba(255,255,255,0.5)'); halo.addColorStop(1, 'rgba(120,220,255,0)');
      g.fillStyle = halo; g.beginPath(); g.arc(gaugeX, now, 18, 0, 2 * Math.PI); g.fill();
      g.fillStyle = '#fff'; g.beginPath(); g.arc(gaugeX, now, 5, 0, 2 * Math.PI); g.fill();
      g.font = `700 13px ${font}`; g.fillStyle = '#78dcff'; g.fillText(signed(d.launchTo), gaugeX, 22);
      g.font = `400 11.5px ${font}`; g.fillStyle = '#dde1e8'; g.fillText('Saut', gaugeX, CH - 10);
    };
    updates.push(draw);
    let held = -1;
    const at = (ev) => { const r = tower.getBoundingClientRect(), s = r.width / CW; return { x: (ev.clientX - r.left) / s, y: (ev.clientY - r.top) / s }; };
    const column = (x) => (x > x0 + 5 * colW ? 5 : Math.min(4, Math.max(0, Math.floor((x - x0) / colW))));
    const pull = (y) => {
      if (held === 5) change('launchTo', ((top + floor) / 2 - y) * 24 / ((floor - top) / 2));
      else change(gravityVoices[held][0], (floor - y) / (floor - top) * 100);
    };
    tower.addEventListener('pointerdown', (ev) => { if (ev.button !== 0) return; const p = at(ev); held = column(p.x); tower.setPointerCapture(ev.pointerId); pull(p.y); });
    tower.addEventListener('pointermove', (ev) => { if (held >= 0) pull(at(ev).y); });
    tower.addEventListener('pointerup', () => { held = -1; });
    tower.addEventListener('pointercancel', () => { held = -1; });
    tower.addEventListener('wheel', (ev) => {
      ev.preventDefault();
      const c = column(at(ev).x), d = ev.deltaY < 0 ? 1 : -1, id = c === 5 ? 'launchTo' : gravityVoices[c][0];
      change(id, grav()[id] + d * (c === 5 ? 1 : 2));
    }, { passive: false });
    tower.addEventListener('dblclick', (ev) => { const c = column(at(ev).x); change(c === 5 ? 'launchTo' : gravityVoices[c][0], c === 5 ? 12 : 0); });

    const slider = (x, y, w, name, tip, text, get, setPos, nudge, reset) => {
      const l = label(x, y, '', w);
      updates.push(() => { l.textContent = `${name} : ${text()}`; });
      add(barSlider(e, { x, y: y + 13, w, tooltip: tip, get, set: setPos, nudge, reset }));
    };
    const field = (x, y, w, id, name, tip, text = (v) => v + ' %', curve = 'line') => {
      const f = gravityField[id];
      // « log » : fréquences et temps ; « soft » : de 0 à un grand maximum, fin au début
      const toPos = (v) => (curve === 'log' ? Math.log(v / f.min) / Math.log(f.max / f.min) : curve === 'soft' ? Math.sqrt(v / f.max) : (v - f.min) / (f.max - f.min));
      const toValue = (p) => (curve === 'log' ? f.min * Math.pow(f.max / f.min, p) : curve === 'soft' ? f.max * p * p : f.min + p * (f.max - f.min));
      slider(x, y, w, name, tip, () => text(grav()[id]), () => toPos(grav()[id]), (p) => change(id, toValue(p)),
        (d) => { const v = Math.round(toValue(Math.min(1, Math.max(0, toPos(grav()[id]) + d * 0.02)))); change(id, v === grav()[id] ? v + d : v); }, () => change(id, f.def));
    };
    const knob = (x, y, w, k, name, tip, text = () => fr(real(k))) => slider(x, y, w, name, tip, text, () => pos(k), (p) => set(k, Math.round(p * 100) / 10), (d) => set(k, real(k) + d * 0.1), () => set(k, knobs[k].def));
    const time = (v) => (v >= 1000 ? fr(v / 1000) + ' s' : v + ' ms');

    //--- Le saut
    const jy = 308;
    const jump = button(e, { x: 18, y: jy, w: 196, h: 48, text: '', onClick: () => set(JUMP, jumping() ? 0 : 1), toggle: () => (grav().launchMode ? travel > 0 : jumping()) });
    jump.e.classList.add('jumpbtn');
    updates.push(() => { jump.update(); jump.e.textContent = grav().launchMode ? 'SAUTER' : jumping() ? 'REVENIR AU SOL' : 'SAUTER'; });
    [['Reste en l’air', 0], ['Aller-retour', 1]].forEach(([text, v], i) => add(small({ x: 224 + i * 133, y: jy, w: 131, h: 24, text, onClick: () => change('launchMode', v), toggle: () => grav().launchMode === v })));
    [['Toute la guitare', 1], ['Octaves seules', 0]].forEach(([text, v], i) => add(small({ x: 224 + i * 133, y: jy + 27, w: 131, h: 24, text, onClick: () => change('launchAll', v), toggle: () => grav().launchAll === v })));
    const half = (CW - 20) / 2;
    slider(18, jy + 64, CW, 'HAUTEUR DU SAUT', 'De 2 octaves dessous à 2 octaves dessus', () => { const v = grav().launchTo; return `${signed(v)} demi-tons${intervals[v] ? `, ${intervals[v]}` : ''}`; },
      () => (grav().launchTo + 24) / 48, (p) => change('launchTo', p * 48 - 24), (d) => change('launchTo', grav().launchTo + d), () => change('launchTo', 12));
    field(18, jy + 108, half, 'launchMs', 'DURÉE DU DÉPART', 'Court : saut ; long : glissade', time, 'log');
    field(18 + half + 20, jy + 108, half, 'returnMs', 'DURÉE DU RETOUR', '', time, 'log');
    const help = place(el('div', 'hint', e), 18, jy + 156, CW, 34);
    help.style.textAlign = 'left'; help.style.fontSize = '11.5px';
    help.textContent = 'Le bouton SAUT de la pédale fait la même chose. Dans un logiciel musical, il s’automatise (potard 4).';

    //--- À droite
    const X = 512, WW = width - X - 18, col = (WW - 24) / 2, cx = (i) => X + (i % 2) * (col + 24), cy = (i) => 92 + Math.floor(i / 2) * 58;
    label(X, 53, 'MATIÈRE', 70);
    gravityCharacters.forEach((text, i) => add(small({ x: X + 78 + i * 108, y: 46, w: 104, text, tooltip: ['Octaves naturelles', 'Haut-parleur tournant', 'Synthé saturé', 'Cristallin'][i], onClick: () => change('character', i), toggle: () => grav().character === i })));
    knob(cx(0), cy(0), col, LOW, 'GRAVE', 'Volume des voix du dessous');
    knob(cx(1), cy(1), col, HIGH, 'AIGU', 'Volume de la quinte et des voix du dessus');
    knob(cx(2), cy(2), col, MIX, 'MIX', '5 : guitare et octaves ; 10 : octaves seules');
    field(cx(3), cy(3), col, 'lowOnly', 'GRAVE INTELLIGENT', 'Haut : le grave ne suit que la note la plus basse, comme un bassiste');
    field(cx(4), cy(4), col, 'attack', 'APPARITION', 'Les octaves montent doucement après l’attaque, comme un orgue', (v) => (v ? time(v) : 'immédiate'), 'soft');
    field(cx(5), cy(5), col, 'touch', 'TOUCHER', 'Haut : les voix du dessus n’arrivent qu’en jouant fort');
    field(cx(6), cy(6), col, 'width', 'LARGEUR STÉRÉO', 'Pour les voix du dessus ; le grave reste au centre. Rangée du bas seulement');
    field(cx(7), cy(7), col, 'tone', 'LUMIÈRE', 'Bas : sombre ; haut : brillant', (v) => (v >= 1000 ? fr(v / 1000) + ' kHz' : v + ' Hz'), 'log');
    field(cx(8), cy(8), col, 'lowCut', 'COUPE-GRAVE', 'Retire le grave des octaves', (v) => v + ' Hz', 'log');
    field(cx(9), cy(9), col, 'volume', 'VOLUME DES OCTAVES', '', (v) => (v > 0 ? '+' : '') + v + ' dB');
    small({ x: X, y: 396, w: col, h: 32, text: 'RÉGLAGES TOUT FAITS ▾', onClick: (ev) => showMenu(gravityStyles.map(([name, settings, k]) => ({ text: name, onClick: () => {
      S.setSlotData(slot, makeGravity(settings));
      k.forEach((v, i) => set(i, v));
      set(JUMP, 0);
    } })), ev.currentTarget) });
    small({ x: X + col + 24, y: 396, w: col, h: 32, text: 'PAR DÉFAUT', onClick: () => { S.setSlotData(slot, makeGravity()); knobs.forEach((k, i) => set(i, k.def)); } });
    const note = place(el('div', 'hint', e), X, 438, WW, 54);
    note.style.textAlign = 'left'; note.style.fontSize = '11.5px';
    note.textContent = 'Les octaves suivent chaque note de l’accord. Placez la pédale avant la saturation, sur une guitare claire. Pour la stéréo, mettez-la dans la rangée du bas.';

    update = () => {
      if (slot < 0 || !grav()) return;
      subtitle.textContent = `L’octaveur du futur — pédale ${slot % slotsPerRow + 1}, ${slot < slotsPerRow ? "avant l'ampli" : "après l'ampli"}`;
      updates.forEach((u) => u());
    };
    drawLive = () => { jump.update(); draw(); };
  }
  let drawLive = () => {};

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
    if (slot < 0 || !grav()) return;
    const now = m.arp?.[slot] ?? -1;
    const a = now < 0 ? 0 : Math.floor(now / 1001) / 1000, b = now < 0 ? 0 : now % 1001 / 1000;
    if (a !== force || b !== travel) { force = a; travel = b; drawLive(); }
  });

  function open(index) {
    slot = index;            // avant build() : les boutons lisent déjà les réglages
    force = travel = 0;
    if (!win) build();
    update();
    win.classList.remove('hidden');
  }
  function close() { slot = -1; win?.classList.add('hidden'); }

  document.addEventListener('keydown', (ev) => { if (ev.key === 'Escape' && slot >= 0) close(); });
  return { open, close, toggle: (index) => (slot === index ? close() : open(index)) };
}
