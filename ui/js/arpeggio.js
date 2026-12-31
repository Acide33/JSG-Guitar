// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Jérôme Soler — JSG Guitar
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Jérôme Soler — JSG Guitar
/*
    Fenêtre de réglage de la pédale ARPÈGE : les mêmes quatre réglages que les potards, en grand,
    avec le dessin des notes jouées. Elle s'ouvre avec le petit bouton de la pédale, se déplace par
    son titre, et reste ouverte pendant qu'on joue. Elle ne fait que lire et écrire les potards.
*/
import { pedals, knobToReal, knobToPosition, knobFormat, slotsPerRow, numSlots } from './data.js';
import * as S from './state.js';
import { el, place, button, floatingWindow, barSlider, tapButton } from './widgets.js';

const width = 940, height = 420;
const ACCORD = 0, MOTIF = 1, TEMPO = 2, MIX = 3;

// Noms des notes : chaque degré de l'accord garde sa lettre (Do mineur : Mi♭ et non Ré♯)
const letters = ['Do', 'Ré', 'Mi', 'Fa', 'Sol', 'La', 'Si'], naturals = [0, 2, 4, 5, 7, 9, 11];
const roots = [[0, 0], [0, 1], [1, 0], [2, -1], [2, 0], [3, 0], [3, 1], [4, 0], [5, -1], [5, 0], [6, -1], [6, 0]];   // lettre, altération
const degreeOf = { 0: 0, 2: 1, 3: 2, 4: 2, 5: 3, 6: 4, 7: 4, 10: 6, 11: 6, 12: 7 };
const sign = (n) => (n > 0 ? '♯' : '♭').repeat(Math.abs(n));
const rootName = (r) => letters[roots[r][0]] + sign(roots[r][1]);
function noteLabel(root, semitones) {
  const letter = (roots[root][0] + degreeOf[semitones]) % 7;
  let alteration = (root + semitones - naturals[letter]) % 12;
  if (alteration > 6) alteration -= 12;
  if (alteration < -6) alteration += 12;
  return letters[letter] + sign(alteration);
}

/** Indice de la note de l'accord à chaque pas (mêmes motifs que moteur/pedals.h). -1 : au hasard. */
function indexAt(pattern, step, count) {
  if (pattern === 1) return count - 1 - (step % count);
  if (pattern === 2) { const length = 2 * (count - 1), s = step % length; return s < count ? s : length - s; }
  if (pattern === 3) return step % 2 === 0 ? 0 : 1 + (Math.floor(step / 2) % (count - 1));
  if (pattern === 4) return step === 0 ? 0 : -1;
  return step % count;
}

export function createArpeggioWindow({ plugin }) {
  const type = pedals.findIndex((p) => p.id === 'arpeggio');
  const knobs = pedals[type].knobs;
  let slot = -1, win = null, update = () => {}, root = 9;   // exemple en La

  const pos = (k) => S.slotKnob(slot, k);
  const real = (k) => knobToReal(knobs[k], pos(k));
  const set = (k, value) => { S.setSlotKnob(slot, k, knobToPosition(knobs[k], value)); update(); };

  function build() {
    const { e, subtitle: where } = floatingWindow({ x: (1536 - width) / 2, y: 196, w: width, h: height, title: 'ARPÈGE', onClose: close });
    win = e;
    const updates = [];
    const add = (b) => { updates.push(b.update); return b; };
    const heading = (x, y, text) => { const l = place(el('div', 'label', e), x, y, 200, 16); l.textContent = text; return l; };

    const power = button(e, { x: width - 176, y: 6, w: 122, h: 24, text: '', onClick: () => S.setSlotOn(slot, !S.slotOn(slot)), toggle: () => S.slotOn(slot) });
    power.e.style.fontSize = '12.5px';
    updates.push(() => { power.update(); power.e.textContent = S.slotOn(slot) ? 'ALLUMÉE' : 'ÉTEINTE'; });

    // ACCORD et MOTIF : un bouton par choix
    const choices = (k, x, y, w, perRow) => knobs[k].choices.forEach((name, i) => {
      const b = add(button(e, { x: x + (i % perRow) * (w + 6), y: y + Math.floor(i / perRow) * 36, w, h: 30, text: name, onClick: () => set(k, i), toggle: () => real(k) === i }));
      b.e.style.fontSize = '13px';
    });
    heading(18, 46, 'ACCORD');
    choices(ACCORD, 18, 64, 82, 5);
    heading(18, 144, 'MOTIF');
    choices(MOTIF, 18, 162, 140, 3);

    // Dessin : les notes jouées, pas à pas
    heading(480, 46, 'NOTES JOUÉES');
    const example = place(el('div', 'arpexample', e), 660, 42, 262, 20);
    const previous = el('span', 'arr', example), name = el('span', '', example), next = el('span', 'arr', example);
    previous.textContent = '‹'; next.textContent = '›';
    example.title = "Seulement pour le dessin : la pédale part toujours de la note que vous jouez.";
    previous.addEventListener('click', () => { root = (root + 11) % 12; update(); });
    next.addEventListener('click', () => { root = (root + 1) % 12; update(); });
    const graph = place(el('div', 'arpgraph', e), 480, 64, 442, 166);
    const cells = Array.from({ length: 12 }, () => { const c = el('div', 'cell', graph); return { c, bar: el('i', '', c), text: el('span', '', c) }; });
    updates.push(() => {
      name.textContent = 'si vous jouez ' + rootName(root);
      const notes = knobs[ACCORD].notes[real(ACCORD)];
      cells.forEach(({ c, bar, text }, step) => {
        const i = indexAt(real(MOTIF), step, notes.length);
        c.classList.toggle('root', i === 0);
        c.classList.toggle('random', i < 0);
        bar.style.bottom = (i < 0 ? 68 : 26 + notes[i] * 8.6) + 'px';
        text.textContent = i < 0 ? '?' : noteLabel(root, notes[i]);
      });
    });

    // Curseurs TEMPO et MIX
    const slider = (x, y, w, k) => add(barSlider(e, { x, y, w,
      get: () => (k === TEMPO ? (real(k) - 40) / 200 : pos(k)),
      set: (p) => { if (k === TEMPO) set(k, Math.round(40 + p * 200)); else { S.setSlotKnob(slot, k, Math.round(p * 100) / 100); update(); } },
      nudge: (d) => { if (k === TEMPO) nudge(d); else { S.setSlotKnob(slot, k, pos(k) + d * 0.01); update(); } },
      reset: () => set(k, knobs[k].def),
      off: () => k === TEMPO && real(k) < 40 }));
    const nudge = (d) => set(TEMPO, real(TEMPO) < 40 ? 120 : Math.min(240, Math.max(40, real(TEMPO) + d)));

    heading(18, 252, 'TEMPO');
    const tempo = place(el('div', 'arpvalue', e), 18, 272, 196, 40);
    updates.push(() => { tempo.textContent = knobFormat(knobs[TEMPO], pos(TEMPO)) + (real(TEMPO) < 40 && !plugin ? ' (120)' : ''); });
    slider(216, 278, 420, TEMPO);
    button(e, { x: 650, y: 276, w: 36, h: 32, text: '−', tooltip: '1 BPM de moins', onClick: () => nudge(-1) });
    button(e, { x: 692, y: 276, w: 36, h: 32, text: '+', tooltip: '1 BPM de plus', onClick: () => nudge(1) });

    tapButton(e, { x: 742, y: 276, w: 180, h: 32 }, (bpm) => set(TEMPO, bpm));

    const note = place(el('div', 'hint', e), 18, 322, 620, 18);
    note.style.textAlign = 'left';
    note.textContent = plugin ? 'La pédale joue des croches. SYNC : suivre le tempo du projet.' : 'La pédale joue des croches : deux notes par temps. Pour des doubles croches, doublez le tempo.';
    if (plugin)   // le tempo du projet n'existe que dans un logiciel musical
      [['1/8', 39], ['TRIOLETS', 38], ['1/16', 37]].forEach(([text, value], i) => {
        const b = add(button(e, { x: 650 + i * 92, y: 316, w: 88, h: 28, text: (i === 1 ? '' : 'SYNC ') + text, tooltip: 'Suivre le tempo du projet', onClick: () => set(TEMPO, value), toggle: () => real(TEMPO) === value }));
        b.e.style.fontSize = '12.5px';
      });

    heading(18, 352, 'MIX');
    const mix = place(el('div', 'arpvalue', e), 18, 368, 196, 40);
    updates.push(() => { mix.textContent = knobFormat(knobs[MIX], pos(MIX)); });
    slider(216, 374, 420, MIX);
    const left = place(el('div', 'hint', e), 216, 356, 200, 16); left.style.textAlign = 'left'; left.textContent = 'Guitare directe';
    const right = place(el('div', 'hint', e), 436, 356, 200, 16); right.style.textAlign = 'right'; right.textContent = 'Arpège seul';
    button(e, { x: 742, y: 372, w: 180, h: 32, text: 'PAR DÉFAUT', tooltip: 'Remettre les quatre réglages de départ', onClick: () => knobs.forEach((k, i) => set(i, k.def)) }).e.style.fontSize = '13px';

    update = () => {
      if (slot < 0) return;
      where.textContent = `Pédale ${slot % slotsPerRow + 1}, ${slot < slotsPerRow ? "avant l'ampli" : "après l'ampli"}`;
      updates.forEach((u) => u());
    };
  }

  /** La pédale a pu être déplacée ou retirée : la fenêtre la suit, ou se ferme. */
  S.onRefresh(() => {
    if (slot < 0) return;
    if (S.slotTypes[slot] !== type) {
      const others = [];
      for (let i = 0; i < numSlots; i++) if (S.slotTypes[i] === type) others.push(i);
      if (others.length !== 1) { close(); return; }
      slot = others[0];
    }
    update();
  });

  function open(index) {
    if (!win) build();
    slot = index;
    update();
    win.classList.remove('hidden');
  }
  function close() { slot = -1; win?.classList.add('hidden'); }

  document.addEventListener('keydown', (ev) => { if (ev.key === 'Escape' && slot >= 0) close(); });
  return { open, close, toggle: (index) => (slot === index ? close() : open(index)) };
}
