// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Jérôme Soler — JSG Guitar
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Jérôme Soler — JSG Guitar
/*
    Fenêtre de réglage de la pédale ARPÈGE 2 : un arpège à dessiner pour chacune des 12 notes.
    En haut, les 12 notes ; au milieu, l'arpège de la note choisie ; en bas, les potards de la pédale.
*/
import { pedals, knobToReal, knobToPosition, knobFormat, slotsPerRow, numSlots } from './data.js';
import * as S from './state.js';
import { el, place, button, floatingWindow, barSlider, tapButton, showMenu, showBubble, hideBubble, toast } from './widgets.js';
import { numNotes, maxSteps, REST, lowest, highest, noteNames, divisions, chordShapes, motifs, pattern, makeArp, keyArps, copyArp, copyArps } from './arpdata.js';

const width = 1100, height = 668;
const SON = 0, TEMPO = 1, NIVEAU = 2, MIX = 3;
const rows = highest - lowest + 1, rowH = 8, colW = 50, axis = 44;
const gridX = 18, gridY = 188, gridW = axis + maxSteps * colW, gridH = rows * rowH + 20;
const laneY = gridY + gridH + 8, laneH = 46;
const sharp = (n) => noteNames[n].length > 2 && noteNames[n].endsWith('♯');
const nameAt = (root, semitones) => noteNames[(((root + semitones) % 12) + 12) % 12];

export function createArpeggio2Window({ plugin, audio }) {
  const type = pedals.findIndex((p) => p.id === 'arpeggio2');
  const knobs = pedals[type].knobs, sounds = knobs[SON].choices;
  let slot = -1, win = null, update = () => {}, drawLive = () => {};
  let note = 0, clipboard = null, live = -1, history = [];

  const pos = (k) => S.slotKnob(slot, k);
  const real = (k) => knobToReal(knobs[k], pos(k));
  const set = (k, value) => { S.setSlotKnob(slot, k, knobToPosition(knobs[k], value)); update(); };
  const arps = () => S.slotData[slot];
  const arp = () => arps()[note];

  /** À appeler avant une modification (une fois par geste) : permet ANNULER. */
  const remember = () => { history.push(copyArps(arps())); if (history.length > 50) history.shift(); };
  const commit = (list) => { S.setSlotData(slot, list); update(); };
  const change = (fn, keep = true) => {
    if (keep) remember();
    const list = copyArps(arps());
    fn(list[note], list);
    commit(list);
  };

  function build() {
    const { e, subtitle } = floatingWindow({ x: (1536 - width) / 2, y: 178, w: width, h: height, title: 'ARPÈGE 2', onClose: close });
    win = e;
    const updates = [];
    const add = (b) => { updates.push(b.update); return b; };
    const label = (x, y, text, w = 200) => { const l = place(el('div', 'label', e), x, y, w, 16); l.textContent = text; return l; };
    const small = (o) => { const b = button(e, { h: 28, ...o }); b.e.classList.add('small'); return b; };

    const power = small({ x: width - 176, y: 6, w: 122, h: 24, text: '', onClick: () => S.setSlotOn(slot, !S.slotOn(slot)), toggle: () => S.slotOn(slot) });
    updates.push(() => { power.update(); power.e.textContent = S.slotOn(slot) ? 'ALLUMÉE' : 'ÉTEINTE'; });

    //--- Les 12 notes
    const keys = noteNames.map((name, n) => {
      const k = place(el('div', 'a2key' + (sharp(n) ? ' sharp' : ''), e), 18 + n * 88.8, 44, 84, 44);
      el('span', '', k).textContent = name;
      const info = el('small', '', k);
      k.title = `Régler l'arpège de ${name}. Le point s'allume quand la pédale reconnaît cette note.`;
      k.addEventListener('click', () => { note = n; update(); });
      return { k, info };
    });
    updates.push(() => keys.forEach(({ k, info }, n) => {
      const a = arps()[n];
      k.classList.toggle('selected', n === note);
      k.classList.toggle('mute', !a.on);
      info.textContent = a.on ? `${a.length} pas` : 'sans arpège';
    }));

    //--- L'arpège de la note choisie
    const on = small({ x: 18, y: 104, w: 168, text: '', onClick: () => change((a) => { a.on = a.on ? 0 : 1; }), toggle: () => arp().on });
    on.e.title = "Éteint : la guitare passe seule sur cette note";
    updates.push(() => { on.update(); on.e.textContent = `ARPÈGE DE ${noteNames[note].toUpperCase()} : ${arp().on ? 'OUI' : 'NON'}`; });
    label(204, 111, 'SON', 40);
    ['Celui de la pédale', ...sounds].forEach((text, i) =>
      add(small({ x: i ? 372 + (i - 1) * 82 : 236, y: 104, w: i ? 78 : 132, text, onClick: () => change((a) => { a.sound = i - 1; }), toggle: () => arp().sound === i - 1 })));
    label(18, 147, 'VITESSE', 60);
    divisions.forEach((text, i) => add(small({ x: 80 + i * 86, y: 140, w: 82, text, onClick: () => change((a) => { a.division = i; }), toggle: () => arp().division === i })));
    label(530, 147, 'JOUER', 50);
    ['En boucle', 'Une fois'].forEach((text, i) => add(small({ x: 582 + i * 100, y: 140, w: 96, text, onClick: () => change((a) => { a.once = i; }), toggle: () => arp().once === i })));

    //--- Le dessin : un clic pose une note, un clic sur une note la remplace par un silence
    const canvas = (x, y, w, h, title) => { const c = place(el('canvas', 'a2canvas', e), x, y, w, h); c.title = title; return c; };
    const grid = canvas(gridX, gridY, gridW, gridH, '');
    const lane = canvas(gridX, laneY, gridW, laneH, 'Volume de chaque pas : cliquer ou glisser');
    const context = (c, w, h) => {
      const s = (window.devicePixelRatio || 1) * 1.5;
      if (c.width !== Math.round(w * s)) { c.width = Math.round(w * s); c.height = Math.round(h * s); }
      const g = c.getContext('2d');
      g.setTransform(s, 0, 0, s, 0, 0);
      g.clearRect(0, 0, w, h);
      return g;
    };
    const font = '"Segoe UI", Roboto, Arial, sans-serif';

    const draw = () => {
      const a = arp(), g = context(grid, gridW, gridH), playing = live >= 0 && live >> 5 === note ? live & 31 : -1;
      g.fillStyle = '#07090d'; g.fillRect(0, 0, gridW, gridH);
      for (let r = 0; r < rows; r++) {
        const semitones = highest - r, y = r * rowH;
        g.fillStyle = semitones % 12 === 0 ? '#14263b' : sharp((note + semitones + 24) % 12) ? '#0a0d12' : '#10151c';
        g.fillRect(axis, y, gridW - axis, rowH - 1);
        if ([24, 19, 12, 7, 0, -5, -12].includes(semitones)) {
          g.fillStyle = semitones % 12 === 0 ? '#9fd4ff' : '#7d838d';
          g.font = `${semitones % 12 === 0 ? 700 : 400} 10.5px ${font}`; g.textAlign = 'right'; g.textBaseline = 'middle';
          g.fillText(nameAt(note, semitones), axis - 7, y + rowH / 2);
        }
      }
      for (let i = 0; i < maxSteps; i++) {
        const x = axis + i * colW, outside = i >= a.length;
        g.fillStyle = i % 4 === 0 ? '#3a4657' : '#1b222c'; g.fillRect(x, 0, 1, gridH);
        if (i === playing) { g.fillStyle = 'rgba(255,79,160,0.20)'; g.fillRect(x + 1, 0, colW - 1, gridH); }
        const v = a.steps[i];
        if (v !== REST) {
          g.globalAlpha = (outside ? 0.25 : 1) * (a.on ? 1 : 0.4) * (0.35 + 0.65 * a.levels[i] / 100);
          g.fillStyle = i === playing ? '#ff4fa0' : v % 12 === 0 ? '#2f9bff' : '#8b6cff';
          g.beginPath(); g.roundRect(x + 2, (highest - v) * rowH - 1, Math.max(6, (colW - 3) * a.gate / 100), rowH + 1, 3); g.fill();
          g.globalAlpha = 1;
        }
        g.fillStyle = outside ? '#3a3f47' : v === REST ? '#7d838d' : '#dde1e8';
        g.font = `700 11.5px ${font}`; g.textAlign = 'center'; g.textBaseline = 'middle';
        g.fillText(v === REST ? '–' : nameAt(note, v), x + colW / 2, gridH - 9);
        if (outside) { g.fillStyle = 'rgba(0,0,0,0.45)'; g.fillRect(x, 0, colW, gridH); }
      }

      const l = context(lane, gridW, laneH);
      l.fillStyle = '#07090d'; l.fillRect(0, 0, gridW, laneH);
      l.fillStyle = '#7d838d'; l.font = `700 9.5px ${font}`; l.textAlign = 'right'; l.textBaseline = 'middle'; l.fillText('VOL.', axis - 7, laneH / 2);
      for (let i = 0; i < maxSteps; i++) {
        const x = axis + i * colW, h = (laneH - 6) * a.levels[i] / 100, off = i >= a.length || a.steps[i] === REST;
        l.fillStyle = i % 4 === 0 ? '#3a4657' : '#1b222c'; l.fillRect(x, 0, 1, laneH);
        l.fillStyle = off ? '#1d2632' : '#3b7fc0'; l.fillRect(x + 4, laneH - 3 - h, colW - 7, h);
      }
    };
    updates.push(draw);
    drawLive = () => { keys.forEach(({ k }, n) => k.classList.toggle('live', live >= 0 && live >> 5 === n)); draw(); };

    /** Position de la souris dans un dessin : colonne et hauteur en pixels du dessin. */
    const at = (c, ev, w) => {
      const r = c.getBoundingClientRect(), s = r.width / w;
      return { col: Math.floor(((ev.clientX - r.left) / s - axis) / colW), y: (ev.clientY - r.top) / s, inside: (ev.clientX - r.left) / s >= axis };
    };
    let mode = null, lastCell = '', eraseCol = 0;
    const paint = (ev) => {
      const p = at(grid, ev, gridW);
      const col = Math.min(maxSteps - 1, Math.max(0, p.col));
      const semitones = Math.min(highest, Math.max(lowest, highest - Math.floor(p.y / rowH)));
      const cell = col + ':' + semitones;
      if (mode && cell === lastCell) return;
      if (!mode) {
        remember();
        mode = arp().steps[col] === semitones && col < arp().length ? 'erase' : 'draw';
        if (mode === 'erase') { eraseCol = col; lastCell = cell; return; }   // silence au relâchement, sauf si on glisse
      }
      mode = 'draw';
      lastCell = cell;
      change((a) => {
        if (col >= a.length) { for (let i = a.length; i < col; i++) a.steps[i] = REST; a.length = col + 1; }   // cliquer plus loin allonge l'arpège
        a.steps[col] = semitones;
      }, false);
      showBubble(win.offsetLeft + gridX + axis + (col + 0.5) * colW, win.offsetTop + gridY + (highest - semitones) * rowH - 4,
          `${nameAt(note, semitones)}  (${semitones > 0 ? '+' : ''}${semitones})`);
    };
    const gesture = (c, start, move) => {
      let down = false;
      c.addEventListener('pointerdown', (ev) => { if (ev.button !== 0) return; down = true; c.setPointerCapture(ev.pointerId); start(ev); });
      c.addEventListener('pointermove', (ev) => { if (down) move(ev); });
      const end = () => {
        if (mode === 'erase') change((a) => { a.steps[eraseCol] = REST; }, false);
        down = false; mode = null; lastCell = ''; hideBubble();
      };
      c.addEventListener('pointerup', end);
      c.addEventListener('pointercancel', end);
    };
    gesture(grid, (ev) => { if (at(grid, ev, gridW).inside) paint(ev); }, (ev) => { if (mode) paint(ev); });
    const paintLevel = (ev) => {
      const p = at(lane, ev, gridW), col = Math.min(maxSteps - 1, Math.max(0, p.col));
      const v = Math.min(100, Math.max(0, Math.round((laneH - 3 - p.y) / (laneH - 6) * 20) * 5));
      change((a) => { a.levels[col] = v; }, false);
      showBubble(win.offsetLeft + gridX + axis + (col + 0.5) * colW, win.offsetTop + laneY - 2, v + ' %');
    };
    gesture(lane, (ev) => { if (at(lane, ev, gridW).inside) { remember(); mode = 'level'; paintLevel(ev); } }, (ev) => { if (mode) paintLevel(ev); });

    //--- Outils, à droite
    const tx = gridX + gridW + 16, tw = width - tx - 18, half = (tw - 6) / 2;
    label(tx, gridY, 'NOMBRE DE PAS');
    small({ x: tx, y: gridY + 18, w: 40, text: '−', onClick: () => change((a) => { a.length = Math.max(1, a.length - 1); }) });
    const count = place(el('div', 'arpvalue', e), tx + 44, gridY + 16, tw - 88, 32);
    count.style.justifyContent = 'center';
    updates.push(() => { count.textContent = arp().length; });
    small({ x: tx + tw - 40, y: gridY + 18, w: 40, text: '+', onClick: () => change((a) => { a.length = Math.min(maxSteps, a.length + 1); }) });
    const gateLabel = label(tx, gridY + 56, '');
    updates.push(() => { gateLabel.textContent = `DURÉE DES NOTES : ${arp().gate} %`; });
    const gate = add(barSlider(e, { x: tx, y: gridY + 70, w: tw, tooltip: 'Court : notes piquées ; long : notes liées',
      get: () => (arp().gate - 5) / 95, set: (p) => change((a) => { a.gate = Math.round(5 + p * 95); }, false),
      nudge: (d) => change((a) => { a.gate = Math.min(100, Math.max(5, a.gate + d * 5)); }) }));
    gate.e.addEventListener('pointerdown', remember, true);

    const ty = gridY + 108;
    const fillMenu = (anchor) => showMenu(chordShapes.map(([name, chord]) => ({ text: name, submenu: motifs.map((m, i) => ({ text: `${name} — ${m}`, onClick: () => change((a) => {
      const made = makeArp(pattern(chord, i));
      a.steps = made.steps; a.length = made.length; a.on = 1;
    }) })) })), anchor);
    small({ x: tx, y: ty, w: tw, text: 'REMPLIR AVEC UN ACCORD ▾', tooltip: 'Remplit l’arpège de cette note', onClick: (ev) => fillMenu(ev.currentTarget) });
    small({ x: tx, y: ty + 34, w: tw, text: 'TOUT RÉGLER : TONALITÉ ▾', tooltip: 'Règle les 12 notes d’un coup avec les accords de la tonalité', onClick: (ev) => showMenu(
      [['majeur', false], ['mineur', true]].map(([word, minor]) => ({ text: `Tonalités ${word === 'majeur' ? 'majeures' : 'mineures'}`, submenu: noteNames.map((n, root) => ({ text: `${n} ${word}`, onClick: () => {
        remember();
        const made = keyArps(root, minor);
        commit(arps().map((a, i) => ({ ...copyArp(a), on: 1, length: made[i].length, steps: made[i].steps })));   // garde sons, vitesses et volumes
        toast(`Les 12 arpèges sont réglés en ${n} ${word}. ANNULER pour revenir en arrière.`);
      } })) })), ev.currentTarget) });
    small({ x: tx, y: ty + 76, w: half, text: 'COPIER', onClick: () => { clipboard = copyArp(arp()); update(); toast(`Arpège de ${noteNames[note]} copié. Choisissez une autre note, puis COLLER.`); } });
    const paste = small({ x: tx + half + 6, y: ty + 76, w: half, text: 'COLLER', onClick: () => { if (clipboard) change((a, list) => { list[note] = copyArp(clipboard); }); } });
    updates.push(() => { paste.e.disabled = !clipboard; });
    small({ x: tx, y: ty + 110, w: tw, text: 'COPIER SUR LES 12 NOTES', tooltip: 'Le même arpège partout, à partir de chaque note', onClick: () => change((a, list) => { for (let n = 0; n < numNotes; n++) list[n] = copyArp(a); }) });
    small({ x: tx, y: ty + 144, w: half, text: 'VIDER', tooltip: 'Que des silences', onClick: () => change((a) => { a.steps.fill(REST); a.levels.fill(100); }) });
    const undo = small({ x: tx + half + 6, y: ty + 144, w: half, text: 'ANNULER', onClick: () => { const last = history.pop(); if (last) commit(last); } });
    updates.push(() => { undo.e.disabled = !history.length; });
    const help = place(el('div', 'hint', e), tx, ty + 182, tw, 84);
    help.style.textAlign = 'left'; help.style.fontSize = '11.5px';
    help.textContent = 'Clic : poser une note. Clic sur une note : silence. Clic plus loin : allonger. Les hauteurs sont celles de la note jouée.';

    //--- La pédale : son, tempo, niveau, mix
    const by = laneY + laneH + 14;
    place(el('div', 'sep', e), 16, by - 6, width - 32, 1);
    label(18, by + 11, 'SON DE LA PÉDALE', 130);
    sounds.forEach((text, i) => add(small({ x: 146 + i * 84, y: by + 4, w: 80, text, onClick: () => set(SON, i), toggle: () => real(SON) === i })));
    const mini = (x, k, name, unit) => {
      const l = label(x, by + 2, '', 160);
      updates.push(() => { l.textContent = `${name} : ${unit(k)}`; });
      add(barSlider(e, { x, y: by + 12, w: 180, get: () => pos(k), set: (p) => { S.setSlotKnob(slot, k, Math.round(p * 100) / 100); update(); },
        nudge: (d) => { S.setSlotKnob(slot, k, pos(k) + d * 0.01); update(); }, reset: () => set(k, knobs[k].def) }));
    };
    const plain = (k) => knobFormat(knobs[k], pos(k));
    mini(596, NIVEAU, "NIVEAU DE L'ARPÈGE", plain);
    mini(808, MIX, 'MIX (5 = LES DEUX)', plain);

    const nudge = (d) => set(TEMPO, real(TEMPO) < 40 ? 120 : Math.min(240, Math.max(40, real(TEMPO) + d)));
    const yy = by + 42;
    label(18, yy + 11, 'TEMPO', 60);
    const tempo = place(el('div', 'arpvalue', e), 74, yy, 130, 36);
    updates.push(() => { tempo.textContent = knobFormat(knobs[TEMPO], pos(TEMPO)) + (real(TEMPO) < 40 && !plugin ? ' (120)' : ''); });
    add(barSlider(e, { x: 214, y: yy + 4, w: 350, get: () => (real(TEMPO) - 40) / 200, set: (p) => set(TEMPO, Math.round(40 + p * 200)), nudge, reset: () => set(TEMPO, 120), off: () => real(TEMPO) < 40 }));
    small({ x: 580, y: yy + 4, w: 34, text: '−', onClick: () => nudge(-1) });
    small({ x: 620, y: yy + 4, w: 34, text: '+', onClick: () => nudge(1) });
    tapButton(e, { x: 666, y: yy + 4, w: 130, h: 28 }, (bpm) => set(TEMPO, bpm)).e.classList.add('small');
    if (plugin) add(small({ x: 808, y: yy + 4, w: 180, text: 'SYNC : TEMPO DU PROJET', onClick: () => set(TEMPO, real(TEMPO) < 40 ? 120 : 39), toggle: () => real(TEMPO) < 40 }));

    update = () => {
      if (slot < 0 || !arps()) return;
      subtitle.textContent = `Pédale ${slot % slotsPerRow + 1}, ${slot < slotsPerRow ? "avant l'ampli" : "après l'ampli"} — jouez une note : son arpège démarre`;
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
    if (slot < 0) return;
    const now = m.arp?.[slot] ?? -1;
    if (now !== live) { live = now; drawLive(); }
  });

  function open(index) {
    if (index !== slot) history = [];
    slot = index;            // avant build() : les boutons lisent déjà les réglages
    if (!win) build();
    live = -1;
    update();
    drawLive();
    win.classList.remove('hidden');
  }
  function close() { slot = -1; win?.classList.add('hidden'); }

  document.addEventListener('keydown', (ev) => {
    if (slot < 0) return;
    if (ev.key === 'Escape') close();
    if ((ev.ctrlKey || ev.metaKey) && ev.key.toLowerCase() === 'z' && !ev.target.closest('input, textarea') && history.length) { ev.preventDefault(); commit(history.pop()); }
  });
  return { open, close, toggle: (index) => (slot === index ? close() : open(index)) };
}
