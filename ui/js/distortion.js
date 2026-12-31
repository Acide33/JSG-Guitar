// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Jérôme Soler — JSG Guitar
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Jérôme Soler — JSG Guitar
/*
    Fenêtre de réglage de la distorsion KARAMEL : forme de l'onde, boost, égaliseur à la souris et
    tous les réglages fins.
*/
import { pedals, knobToReal, knobToPosition, slotsPerRow, numSlots } from './data.js';
import * as S from './state.js';
import { el, place, button, floatingWindow, barSlider, showMenu, showBubble, hideBubble } from './widgets.js';
import { distCharacters, boostModes, distField, makeDist, distStyles } from './distdata.js';

const width = 1010, height = 520;
const DRIVE = 0, TONE = 1, LEVEL = 2, BOOST = 3;
const fr = (v, d = 1) => v.toFixed(d).replace('.', ',');
const signed = (v) => (v > 0 ? '+' : '') + v;
const font = '"Segoe UI", Roboto, Arial, sans-serif';
const lowestDb = [8, 2, 14, 22], highestDb = [48, 38, 54, 58];   // comme KaramelPedal

/** La saturation pour une valeur d'entrée (mêmes formules que le moteur). */
function shape(d, x, bend) {
  const bias = d.asym * 0.009, fold = (y, a) => y * (1 - a) + a * Math.sin(y * (Math.PI / 2 + 2.6 * a));
  let y;
  if (d.character === 1) {
    const z = x + bias;
    y = z / Math.sqrt(1 + z * z) - bias / Math.sqrt(1 + bias * bias);
    y += 0.25 * bend * Math.sin(Math.PI * y);
  } else if (d.character === 2) {
    const z = x + bias * Math.abs(x) / (1 + Math.abs(x));
    y = fold(z / Math.pow(1 + z ** 4, 0.25), bend * 0.6);
  } else if (d.character === 3) {
    y = fold(fold(Math.tanh(x * 0.8 + bias) - Math.tanh(bias), 0.35 + 0.65 * bend), 0.5 * bend);
  } else y = fold(Math.tanh(x + bias) - Math.tanh(bias), bend);
  const o = d.octave / 100;
  return y * (1 - 0.45 * o) + (Math.abs(y) - 0.5) * 1.5 * o;
}

/** Gain en dB d'une bande de l'égaliseur (formules « Audio EQ Cookbook », comme le moteur). */
function bandDb(kind, f0, db, q, hz) {
  const fs = 48000, w0 = 2 * Math.PI * f0 / fs, c = Math.cos(w0), A = Math.pow(10, db / 40);
  const alpha = Math.sin(w0) / (2 * (kind === 'peak' ? q : 0.7071)), s = 2 * Math.sqrt(A) * alpha;
  let b, a;
  if (kind === 'peak') { b = [1 + alpha * A, -2 * c, 1 - alpha * A]; a = [1 + alpha / A, -2 * c, 1 - alpha / A]; }
  else if (kind === 'low') { b = [A * (A + 1 - (A - 1) * c + s), 2 * A * (A - 1 - (A + 1) * c), A * (A + 1 - (A - 1) * c - s)]; a = [A + 1 + (A - 1) * c + s, -2 * (A - 1 + (A + 1) * c), A + 1 + (A - 1) * c - s]; }
  else { b = [A * (A + 1 + (A - 1) * c + s), -2 * A * (A - 1 + (A + 1) * c), A * (A + 1 + (A - 1) * c - s)]; a = [A + 1 - (A - 1) * c + s, 2 * (A - 1 - (A + 1) * c), A + 1 - (A - 1) * c - s]; }
  const w = 2 * Math.PI * hz / fs, m = (v) => (v[0] + v[1] * Math.cos(w) + v[2] * Math.cos(2 * w)) ** 2 + (v[1] * Math.sin(w) + v[2] * Math.sin(2 * w)) ** 2;
  return 10 * Math.log10(m(b) / m(a));
}
const bandKind = (i) => (i === 0 ? 'low' : i === 4 ? 'high' : 'peak');
const bandNames = ['Grave', 'Bas-médium', 'Médium', 'Présence', 'Aigu'];

export function createDistWindow({ audio }) {
  const type = pedals.findIndex((p) => p.id === 'karamel');
  const knobs = pedals[type].knobs;
  let slot = -1, win = null, update = () => {}, drawWave = () => {};
  let live = -1;            // force du jeu 0..1000

  const pos = (k) => S.slotKnob(slot, k);
  const real = (k) => knobToReal(knobs[k], pos(k));
  const set = (k, value) => { S.setSlotKnob(slot, k, knobToPosition(knobs[k], value)); update(); };
  const dist = () => S.slotData[slot];
  const change = (changes) => {
    const d = { ...dist() };
    for (const [id, v] of Object.entries(changes)) d[id] = Math.min(distField[id].max, Math.max(distField[id].min, Math.round(v)));
    S.setSlotData(slot, d);
    update();
  };
  const boosted = () => real(BOOST) > 0.5;

  function build() {
    const { e, subtitle } = floatingWindow({ x: (1536 - width) / 2, y: 138, w: width, h: height, title: 'KARAMEL', onClose: close });
    win = e;
    const updates = [];
    const add = (b) => { updates.push(b.update); return b; };
    const label = (x, y, text, w = 200) => { const l = place(el('div', 'label', e), x, y, w, 16); l.textContent = text; return l; };
    const small = (o) => { const b = button(e, { h: 28, ...o }); b.e.classList.add('small'); return b; };
    const canvas = (x, y, w, h, title) => { const c = place(el('canvas', 'a2canvas', e), x, y, w, h); if (title) c.title = title; return c; };
    const context = (c, w, h) => {
      const s = (window.devicePixelRatio || 1) * 1.5;
      if (c.width !== Math.round(w * s)) { c.width = Math.round(w * s); c.height = Math.round(h * s); }
      const g = c.getContext('2d');
      g.setTransform(s, 0, 0, s, 0, 0);
      g.clearRect(0, 0, w, h);
      return g;
    };

    const power = small({ x: width - 176, y: 6, w: 122, h: 24, text: '', onClick: () => S.setSlotOn(slot, !S.slotOn(slot)), toggle: () => S.slotOn(slot) });
    updates.push(() => { power.update(); power.e.textContent = S.slotOn(slot) ? 'ALLUMÉE' : 'ÉTEINTE'; });

    //--- À gauche : la forme de l'onde, le caractère, le boost
    const L = 270, WH = 150;
    const wave = canvas(18, 46, L, WH, 'En gris : la corde. En orange : le son à l’attaque. En rose : le son quand la note tient.');
    wave.style.cursor = 'default';
    drawWave = () => {
      const g = context(wave, L, WH), d = dist(), mid = WH / 2;
      g.fillStyle = '#07090d'; g.fillRect(0, 0, L, WH);
      g.fillStyle = '#1b222c'; g.fillRect(0, mid, L, 1);
      const force = live > 30 ? Math.min(1, live / 1000) * 0.5 : 0.25;
      const boostDb = boosted() && d.boostMode ? d.boostDb : 0;
      const db = lowestDb[d.character] + (highestDb[d.character] - lowestDb[d.character]) * pos(DRIVE) + boostDb;
      const feel = 1 - d.touch / 100 * (1 - Math.min(1, Math.max(0.06, force * 5)));
      const gain = Math.pow(10, db / 20) * feel * force;
      const grain = d.grain / 100, bloom = d.bloom / 100;
      const line = (colour, w, fn) => {
        g.beginPath();
        for (let x = 0; x <= L; x++) { const y = mid - fn(Math.sin(x / L * 4 * Math.PI)) * (mid - 16); if (x) g.lineTo(x, y); else g.moveTo(x, y); }
        g.strokeStyle = colour; g.lineWidth = w; g.stroke();
      };
      line('#4a5462', 1.5, (s) => s * 0.8);
      line('#ff5fa8', 1.6, (s) => 0.85 * shape(d, s * gain * 0.35, grain * (1 - bloom) + (grain * 0.35 + 0.65) * bloom));
      line(boosted() ? '#ff6a35' : '#ffa03c', 2.2, (s) => 0.85 * shape(d, s * gain, grain * (1 - bloom)));
      g.font = `700 10.5px ${font}`; g.textAlign = 'left';
      g.fillStyle = '#ffa03c'; g.fillText('ATTAQUE', 8, 13);
      g.fillStyle = '#ff5fa8'; g.fillText('NOTE TENUE', 68, 13);
      g.fillStyle = '#1b222c'; g.fillRect(8, WH - 7, L - 16, 3);
      g.fillStyle = '#ffa03c'; g.fillRect(8, WH - 7, (L - 16) * Math.max(0, live) / 1000, 3);
    };
    updates.push(drawWave);

    distCharacters.forEach((text, i) => add(small({ x: 18 + i * 68, y: 204, w: 66, text, onClick: () => change({ character: i }), toggle: () => dist().character === i })));

    const boost = button(e, { x: 18, y: 246, w: L, h: 44, text: '', onClick: () => set(BOOST, boosted() ? 0 : 1), toggle: boosted });
    boost.e.classList.add('boostbtn');
    updates.push(() => { boost.update(); boost.e.textContent = boosted() ? 'BOOST ALLUMÉ' : 'BOOST'; });
    boostModes.forEach((text, i) => add(small({ x: 18 + i * 91, y: 296, w: 88, text, onClick: () => change({ boostMode: i }), toggle: () => dist().boostMode === i })));

    const slider = (x, y, w, name, tip, text, get, setPos, nudge, reset) => {
      const l = label(x, y, '', w);
      updates.push(() => { l.textContent = `${name} : ${text()}`; });
      add(barSlider(e, { x, y: y + 13, w, tooltip: tip, get, set: setPos, nudge, reset }));
    };
    const field = (x, y, w, id, name, tip, text = (v) => v + ' %', log = false) => {
      const f = distField[id];
      slider(x, y, w, name, tip, () => text(dist()[id]),
        () => (log ? Math.log(dist()[id] / f.min) / Math.log(f.max / f.min) : (dist()[id] - f.min) / (f.max - f.min)),
        (p) => change({ [id]: log ? f.min * Math.pow(f.max / f.min, p) : f.min + p * (f.max - f.min) }),
        (d) => change({ [id]: dist()[id] + d * Math.max(1, Math.round((log ? dist()[id] : f.max - f.min) / 50)) }),
        () => change({ [id]: f.def }));
    };
    const knob = (x, y, w, k, name, tip) => slider(x, y, w, name, tip, () => fr(real(k)), () => pos(k), (p) => set(k, Math.round(p * 100) / 10), (d) => set(k, real(k) + d * 0.1), () => set(k, knobs[k].def));
    field(18, 334, 128, 'boostDb', 'FORCE', 'Combien le boost ajoute', (v) => `+${v} dB`);
    field(160, 334, 128, 'boostMid', 'MÉDIUMS', 'Bosse de médiums du boost : le solo ressort', (v) => `+${v} dB`);
    small({ x: 18, y: 386, w: L, text: 'RÉGLAGES TOUT FAITS ▾', onClick: (ev) => showMenu(distStyles.map(([name, settings, k]) => ({ text: name, onClick: () => {
      S.setSlotData(slot, makeDist(settings));
      k.forEach((v, i) => set(i, v));
    } })), ev.currentTarget) });
    small({ x: 18, y: 420, w: L, text: 'PAR DÉFAUT', onClick: () => { S.setSlotData(slot, makeDist()); knobs.forEach((k, i) => set(i, k.def)); } });
    const help = place(el('div', 'hint', e), 18, 456, L, 54);
    help.style.textAlign = 'left'; help.style.fontSize = '11.5px';
    help.textContent = 'Volume : plus fort sans changer le grain. Saturation : plus de gain. Dans un ampli déjà saturé, le volume ajoute aussi du gain.';

    //--- À droite : l'égaliseur
    const X = 306, WW = width - X - 18, EH = 176;
    label(X, 53, 'ÉGALISEUR', 80);
    const eqOn = add(small({ x: X + 80, y: 46, w: 76, text: '', onClick: () => change({ eqOn: dist().eqOn ? 0 : 1 }), toggle: () => dist().eqOn }));
    updates.push(() => { eqOn.e.textContent = dist().eqOn ? 'ALLUMÉ' : 'ÉTEINT'; });
    [['Avant la saturation', 1], ['Après', 0]].forEach(([text, v], i) => add(small({ x: X + 168 + i * 144, y: 46, w: i ? 70 : 140, text, tooltip: i ? 'Corrige le son final' : 'Choisit ce qui sature le plus', onClick: () => change({ eqPlace: v }), toggle: () => dist().eqPlace === v })));
    small({ x: X + 394, y: 46, w: 80, text: 'À PLAT', onClick: () => change({ g0: 0, g1: 0, g2: 0, g3: 0, g4: 0 }) });
    const widthLabel = label(X + 488, 40, '', 190);
    updates.push(() => { widthLabel.textContent = `BANDES : ${dist().eqWidth < 7 ? 'LARGES' : dist().eqWidth > 15 ? 'ÉTROITES' : 'MOYENNES'}`; });
    add(barSlider(e, { x: X + 488, y: 50, w: WW - 488, get: () => 1 - Math.log(dist().eqWidth / 3) / Math.log(40 / 3), set: (p) => change({ eqWidth: 3 * Math.pow(40 / 3, 1 - p) }), nudge: (d) => change({ eqWidth: dist().eqWidth - d }), reset: () => change({ eqWidth: 9 }) }));

    const eq = canvas(X, 84, WW, EH, 'Glisser un point : hauteur = volume, largeur = fréquence. Molette : 1 dB. Double-clic : 0 dB.');
    eq.style.cursor = 'grab';
    const fMin = 30, fMax = 16000, bottom = EH - 18;
    const xOf = (hz) => WW * Math.log(hz / fMin) / Math.log(fMax / fMin), hzOf = (x) => fMin * Math.pow(fMax / fMin, x / WW);
    const yOf = (db) => bottom / 2 - db * (bottom / 2 - 8) / 16, dbOf = (y) => (bottom / 2 - y) * 16 / (bottom / 2 - 8);
    let held = -1;
    const drawEq = () => {
      const g = context(eq, WW, EH), d = dist();
      g.fillStyle = '#07090d'; g.fillRect(0, 0, WW, EH);
      g.font = `400 10.5px ${font}`;
      for (const hz of [50, 100, 200, 500, 1000, 2000, 5000, 10000]) {
        g.fillStyle = '#1b222c'; g.fillRect(xOf(hz), 0, 1, bottom);
        g.fillStyle = '#7d838d'; g.textAlign = 'center'; g.fillText(hz >= 1000 ? hz / 1000 + ' kHz' : hz + ' Hz', xOf(hz), EH - 5);
      }
      for (const db of [-12, -6, 0, 6, 12]) {
        g.fillStyle = db ? '#151b24' : '#3a4657'; g.fillRect(0, yOf(db), WW, 1);
        g.fillStyle = '#7d838d'; g.textAlign = 'left'; g.fillText(signed(db), 4, yOf(db) - 3);
      }
      g.globalAlpha = d.eqOn ? 1 : 0.35;
      g.beginPath();
      for (let x = 0; x <= WW; x += 2) {
        let db = 0;
        for (let i = 0; i < 5; i++) if (d['g' + i]) db += bandDb(bandKind(i), d['f' + i], d['g' + i], d.eqWidth / 10, hzOf(x));
        const y = Math.min(bottom, Math.max(2, yOf(db)));
        if (x) g.lineTo(x, y); else g.moveTo(x, y);
      }
      g.strokeStyle = '#ffa03c'; g.lineWidth = 2.2; g.stroke();
      g.lineTo(WW, yOf(0)); g.lineTo(0, yOf(0)); g.fillStyle = 'rgba(255,160,60,0.14)'; g.fill();
      for (let i = 0; i < 5; i++) {
        const x = xOf(d['f' + i]), y = yOf(d['g' + i]);
        g.beginPath(); g.arc(x, y, i === held ? 9 : 7.5, 0, 2 * Math.PI); g.fillStyle = i === held ? '#fff' : '#ffd9a8'; g.fill();
        g.strokeStyle = '#8a4a10'; g.lineWidth = 1.5; g.stroke();
        g.fillStyle = '#2a1500'; g.textAlign = 'center'; g.font = `700 10px ${font}`; g.fillText(i + 1, x, y + 3.5);
      }
      g.globalAlpha = 1;
    };
    updates.push(drawEq);
    const at = (ev) => { const r = eq.getBoundingClientRect(), s = r.width / WW; return { x: (ev.clientX - r.left) / s, y: (ev.clientY - r.top) / s }; };
    const nearest = ({ x, y }) => { let best = 0, far = 1e9; for (let i = 0; i < 5; i++) { const q = Math.hypot(x - xOf(dist()['f' + i]), (y - yOf(dist()['g' + i])) * 0.5); if (q < far) { far = q; best = i; } } return best; };
    const bubble = (i) => showBubble(win.offsetLeft + X + xOf(dist()['f' + i]), win.offsetTop + 84 + yOf(dist()['g' + i]) - 12, `${bandNames[i]} : ${signed(dist()['g' + i])} dB, ${dist()['f' + i]} Hz`);
    eq.addEventListener('pointerdown', (ev) => {
      if (ev.button !== 0) return;
      const p = at(ev);
      held = nearest(p);
      eq.setPointerCapture(ev.pointerId);
      eq.grab = { dx: xOf(dist()['f' + held]) - p.x, dy: yOf(dist()['g' + held]) - p.y };   // le point ne saute pas sous la souris
      drawEq(); bubble(held);
    });
    eq.addEventListener('pointermove', (ev) => {
      if (held < 0) return;
      const p = at(ev), i = held, d = dist();
      // Les bandes restent dans l'ordre, du grave à l'aigu
      const lo = i ? d['f' + (i - 1)] * 1.1 : 40, hi = i < 4 ? d['f' + (i + 1)] / 1.1 : 12000;
      change({ ['f' + i]: Math.min(hi, Math.max(lo, hzOf(p.x + eq.grab.dx))), ['g' + i]: dbOf(p.y + eq.grab.dy), eqOn: 1 });
      bubble(i);
    });
    const letGo = () => { if (held < 0) return; held = -1; hideBubble(); drawEq(); };
    eq.addEventListener('pointerup', letGo);
    eq.addEventListener('pointercancel', letGo);
    eq.addEventListener('wheel', (ev) => { ev.preventDefault(); const i = nearest(at(ev)); change({ ['g' + i]: dist()['g' + i] + (ev.deltaY < 0 ? 1 : -1), eqOn: 1 }); }, { passive: false });
    eq.addEventListener('dblclick', (ev) => change({ ['g' + nearest(at(ev))]: 0 }));

    //--- Tous les réglages, en trois colonnes
    const col = (WW - 48) / 3, cx = (i) => X + i * (col + 24), cy = (i) => 276 + i * 58;
    knob(cx(0), cy(0), col, DRIVE, 'DRIVE', 'Quantité de saturation');
    knob(cx(1), cy(0), col, TONE, 'TONE', 'Bas : sombre ; haut : brillant');
    knob(cx(2), cy(0), col, LEVEL, 'LEVEL', 'Volume de la pédale');
    field(cx(0), cy(1), col, 'grain', 'GRAIN', 'Repli de l’onde : bas = lisse, haut = rugueux et riche');
    field(cx(1), cy(1), col, 'bloom', 'ÉPANOUISSEMENT', 'Le grain apparaît pendant que la note tient, au lieu d’être là dès l’attaque');
    field(cx(2), cy(1), col, 'asym', 'CHALEUR', 'Asymétrie, comme une lampe : ajoute des harmoniques pairs');
    field(cx(0), cy(2), col, 'touch', 'TOUCHER', 'Haut : jouer doucement éclaircit le son');
    field(cx(1), cy(2), col, 'octave', 'OCTAVE', 'Ajoute l’octave du dessus (mieux au-dessus de la 7e case)');
    field(cx(2), cy(2), col, 'mix', 'MIX', '100 % : distorsion seule ; plus bas, la guitare directe s’ajoute');
    field(cx(0), cy(3), col, 'tight', 'COUPE-GRAVE', 'Grave retiré avant la saturation : plus haut = plus serré', (v) => v + ' Hz', true);
    field(cx(1), cy(3), col, 'lows', 'GRAVE À PART', 'Rend un grave ferme, presque sans saturation');
    field(cx(2), cy(3), col, 'gate', 'NOISE GATE', 'Coupe le souffle entre les notes', (v) => (v <= -80 ? 'éteint' : v + ' dB'));

    update = () => {
      if (slot < 0 || !dist()) return;
      subtitle.textContent = `Distorsion — pédale ${slot % slotsPerRow + 1}, ${slot < slotsPerRow ? "avant l'ampli" : "après l'ampli"}`;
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
    if (slot < 0 || !dist()) return;
    const now = m.arp?.[slot] ?? -1;
    if (now !== live) { live = now; drawWave(); }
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
