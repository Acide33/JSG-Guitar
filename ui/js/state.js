// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Jérôme Soler — JSG Guitar
/*
    JSG Guitar — état de l'application : réglages, pédalier, presets (même logique que
    Source/PluginProcessor.cpp). Chaque changement part vers le moteur audio.
*/
import {
  params, paramIndex, numFixedParams, numSlots, slotsPerRow, maxPedalKnobs, slotParamIndex,
  pedals, pedalIndex, knobToPosition, factoryPresets, isBassPreset, fromPosition, toPosition,
} from './data.js';
import { localStorageGet, localStorageSet } from './audio.js';
import { defaultArps, encodeArps, decodeArps } from './arpdata.js';
import { defaultWah, encodeWah, decodeWah } from './wahdata.js';
import { defaultDist, encodeDist, decodeDist } from './distdata.js';
import { defaultOrbit, encodeOrbit, decodeOrbit } from './orbitdata.js';
import { defaultGravity, encodeGravity, decodeGravity } from './gravitydata.js';

// Réglages qu'une pédale garde en plus de ses potards (pedals[].data dans data.js), et leur texte
const formats = {
  arps: { make: defaultArps, encode: encodeArps, decode: decodeArps },
  wah: { make: defaultWah, encode: encodeWah, decode: decodeWah },
  dist: { make: defaultDist, encode: encodeDist, decode: decodeDist },
  orbit: { make: defaultOrbit, encode: encodeOrbit, decode: decodeOrbit },
  gravity: { make: defaultGravity, encode: encodeGravity, decode: decodeGravity },
};

export const numParams = numFixedParams + numSlots * (1 + maxPedalKnobs);
export const values = new Float32Array(numParams);
export const slotTypes = new Int8Array(numSlots).fill(-1);   // -1 : emplacement vide

let audio = null;
let presetName = '';
export const slotData = new Array(numSlots).fill(null);       // réglages en plus des potards (12 arpèges, wah)
const formatOf = (type) => (type >= 0 ? formats[pedals[type].data] : undefined);
const textOf = (slot) => (slotData[slot] ? formatOf(slotTypes[slot]).encode(slotData[slot]) : '');
const readData = (type, text) => formatOf(type)?.decode(text) ?? null;
const sendData = (slot) => audio?.setSlotData?.(slot, textOf(slot));
const updaters = new Set();
let refreshQueued = false;

export function connectAudio(a, push = true) {
  audio = a;
  if (!push) return;   // plug-in : les réglages viennent de lui
  audio.setAll(values);
  slotTypes.forEach((type, slot) => { if (slotData[slot]) sendData(slot); audio.setPedal(slot, type); });
}

//------------------------------------------------------------------------------
// Plug-in VST3 : réglages venus du logiciel hôte (projet rappelé, automation)
const lastLocalEdit = new Float64Array(numParams);

/** Tout l'état du plug-in (à l'ouverture de la fenêtre ou après un rappel du projet). */
export function applyRemoteState(st) {
  st.values.forEach((v, i) => { if (i < numParams) values[i] = v; });
  st.slots.forEach((t, i) => { if (i < numSlots) slotTypes[i] = t < pedals.length ? t : -1; });
  for (let i = 0; i < numSlots; i++) slotData[i] = readData(slotTypes[i], st.data?.[i]);
  presetName = st.preset || '';
  lastSentPreset = presetName;
  refresh();
}

/** Un réglage changé par le logiciel hôte (automation). Ignoré pendant qu'on tourne ce potard. */
export function applyRemoteParam(i, v) {
  if (i < 0 || i >= numParams || performance.now() - lastLocalEdit[i] < 400 || values[i] === v) return;
  values[i] = v;
  refresh();
}
let lastSentPreset = null;

/** Les éléments de l'interface s'inscrivent ici pour être remis à jour après chaque changement. */
export function onRefresh(fn) { updaters.add(fn); }
export function refreshNow() { refreshQueued = false; updaters.forEach((fn) => fn()); }
export function refresh() {
  if (refreshQueued) return;
  refreshQueued = true;
  requestAnimationFrame(refreshNow);
}

//------------------------------------------------------------------------------
export const param = (id) => params[paramIndex[id]];
export const get = (id) => values[paramIndex[id]];
export const isOn = (id) => get(id) > 0.5;
export const isBassMode = () => get('instrument') > 0.5;

export function set(id, v, { save = true } = {}) {
  const i = paramIndex[id];
  if (i === undefined) return;
  const p = params[i];
  v = Math.min(p.max, Math.max(p.min, +v));
  if (p.kind === 'toggle' || p.kind === 'choice') v = Math.round(v);
  if (values[i] === v) return;
  values[i] = v;
  lastLocalEdit[i] = performance.now();
  audio?.setParam(i, v);
  if (save) scheduleSave();
  refresh();
}

/** Position 0..1 d'un réglage (pour les potards) et réglage par position. */
export const getPos = (id) => toPosition(param(id), get(id));
export const setPos = (id, pos) => set(id, fromPosition(param(id), pos));
export const reset = (id) => set(id, param(id).def);

export function setRaw(index, v) {
  if (values[index] === v) return;
  values[index] = v;
  lastLocalEdit[index] = performance.now();
  audio?.setParam(index, v);
  scheduleSave();
  refresh();
}

//------------------------------------------------------------------------------
// Pédalier
export const slotOn = (slot) => values[slotParamIndex(slot, 0)] > 0.5;
export const slotKnob = (slot, k) => values[slotParamIndex(slot, 1 + k)];
export const setSlotOn = (slot, on) => setRaw(slotParamIndex(slot, 0), on ? 1 : 0);
export const setSlotKnob = (slot, k, pos) => setRaw(slotParamIndex(slot, 1 + k), Math.min(1, Math.max(0, pos)));
export const slotPedal = (slot) => (slotTypes[slot] >= 0 ? pedals[slotTypes[slot]] : null);

/** Pose une pédale (identifiant ou null pour vider). resetKnobs : potards à leur valeur par défaut, pédale allumée. */
export function placePedal(slot, id, resetKnobs = true, data = null) {
  const type = id ? pedalIndex[id] ?? -1 : -1;
  slotTypes[slot] = type;
  const had = slotData[slot];
  slotData[slot] = formatOf(type) ? data || formatOf(type).make() : null;
  if (had || slotData[slot]) sendData(slot);
  audio?.setPedal(slot, type);
  if (resetKnobs) {
    setRaw(slotParamIndex(slot, 0), type >= 0 ? 1 : 0);
    const info = type >= 0 ? pedals[type] : null;
    for (let k = 0; k < maxPedalKnobs; k++)
      setRaw(slotParamIndex(slot, 1 + k), info && k < info.knobs.length ? knobToPosition(info.knobs[k], info.knobs[k].def) : 0.5);
  }
  scheduleSave();
  refresh();
}

/** Change les réglages supplémentaires d'une pédale. */
export function setSlotData(slot, data) {
  if (!formatOf(slotTypes[slot])) return;
  slotData[slot] = data;
  sendData(slot);
  scheduleSave();
  refresh();
}

export function clearAllSlots() {
  for (let slot = 0; slot < numSlots; slot++)
    if (slotTypes[slot] >= 0 || slotOn(slot)) placePedal(slot, null);
}

export function swapSlots(a, b) {
  if (a === b || a < 0 || b < 0 || a >= numSlots || b >= numSlots) return;
  const read = (s) => ({ type: slotTypes[s], data: slotData[s], p: [0, 1, 2, 3, 4].map((o) => values[slotParamIndex(s, o)]) });
  const A = read(a), B = read(b);
  const write = (s, c) => {
    slotTypes[s] = c.type;
    const had = slotData[s];
    slotData[s] = c.data;
    if (had || c.data) sendData(s);
    audio?.setPedal(s, c.type);
    c.p.forEach((v, o) => setRaw(slotParamIndex(s, o), c.type >= 0 || o > 0 ? v : 0));
  };
  write(a, B);
  write(b, A);
  refresh();
}

export function findFreeSlot(afterAmp) {
  const order = afterAmp ? [slotsPerRow, 0] : [0, slotsPerRow];
  for (const start of order)
    for (let s = start; s < start + slotsPerRow; s++) if (slotTypes[s] < 0) return s;
  return -1;
}

//------------------------------------------------------------------------------
// Presets
export const getPresetName = () => presetName;

// Navigateur : liste gardée dans le stockage du navigateur.
// PC et plug-in : un fichier .jsgpreset par preset dans Documents\JSG Guitar\Presets (géré par le programme).
let fileStore = null;
let filePresets = [];
let presetFolder = '';

function storedPresets() {
  try { const l = JSON.parse(localStorageGet('jsg.userPresets') || '[]'); return Array.isArray(l) ? l : []; } catch { return []; }
}
// Un preset personnel identique à un preset d'usine (même nom, mêmes réglages) n'est pas affiché deux fois.
export const userPresets = () => (fileStore ? filePresets : storedPresets()).filter((p) => {
  const same = factoryPresets.find((f) => f.values && f.name === p.name);
  return !same || presetToXml(same) !== presetToXml(p);
});
function storeUserPresets(list) { localStorageSet('jsg.userPresets', JSON.stringify(list)); }
export const presetsInFiles = () => !!fileStore;
export const getPresetFolder = () => presetFolder;

const sortByName = (list) => list.sort((a, b) => a.name.localeCompare(b.name, 'fr'));
const validPreset = (p) => p && typeof p.name === 'string' && p.name.trim() && typeof p.values === 'object' && Array.isArray(p.pedals ?? []);

function writePresetFile(preset) { fileStore.send({ t: 'presetSave', name: preset.name, xml: presetToXml(preset) }); }

/** Relit la liste des fichiers (presets ajoutés à la main dans le dossier, par exemple). */
export async function reloadFilePresets() {
  if (!fileStore) return null;
  const reply = await fileStore.request({ t: 'presetList' }, 'presets');
  presetFolder = reply.folder || '';
  filePresets = sortByName((reply.files || []).map((f) => {
    const r = parsePresetXml(f.xml, f.name);
    if (r) r.preset.name = f.name;
    return r?.preset;
  }).filter(Boolean));
  refresh();
  return reply;
}

/**
 * PC et plug-in : les presets passent en fichiers. Ceux gardés jusqu'ici dans cette fenêtre, et ceux
 * de l'ancienne fenêtre Edge (relus par le programme), deviennent des fichiers, une seule fois.
 * Un fichier qui existe déjà n'est jamais remplacé. Renvoie le nombre de presets récupérés.
 */
export async function useFilePresets(a) {
  fileStore = a;
  const reply = await reloadFilePresets();
  const known = new Set([...filePresets.map((p) => p.name), ...factoryPresets.map((p) => p.name)]);
  let moved = 0;
  const adopt = (list) => {
    for (const p of Array.isArray(list) ? list : []) {
      if (!validPreset(p) || known.has(p.name.trim())) continue;
      const preset = { name: p.name.trim(), values: p.values, pedals: p.pedals || [] };
      writePresetFile(preset);
      filePresets.push(preset);
      known.add(preset.name);
      moved++;
    }
  };
  if (localStorageGet('jsg.presetsInFiles') !== '1') {
    adopt(storedPresets());                 // l'ancienne liste reste là, par sécurité
    localStorageSet('jsg.presetsInFiles', '1');
  }
  if (reply?.recovered) { adopt(reply.recovered); a.send({ t: 'presetRecovered' }); }
  sortByName(filePresets);
  refresh();
  return moved;
}

/** Tous les presets : d'usine puis ceux de l'utilisateur. */
export const allPresets = () => [...factoryPresets.map((p) => ({ ...p, factory: true })), ...userPresets()];
export const presetIsBass = isBassPreset;

function resetToDefaults() {
  for (const p of params) if (p.inPresets) set(p.id, p.def, { save: false });
  clearAllSlots();
}

export function loadPreset(preset) {
  resetToDefaults();

  if (preset.settings) {
    for (const [id, v] of Object.entries(preset.settings)) set(id, v, { save: false });
    for (const [slot, id, knobs, data] of preset.pedals) {
      placePedal(slot, id, true, data ? data() : null);
      const info = pedals[pedalIndex[id]];
      knobs.forEach((v, k) => { if (k < info.knobs.length) setSlotKnob(slot, k, knobToPosition(info.knobs[k], v)); });
    }
  } else {
    for (const [id, v] of Object.entries(preset.values || {})) if (param(id)?.inPresets) set(id, v, { save: false });
    for (const ped of preset.pedals || []) {
      if (pedalIndex[ped.id] === undefined) continue;
      placePedal(ped.slot, ped.id, false, ped.data ? readData(pedalIndex[ped.id], ped.data) : null);
      setSlotOn(ped.slot, ped.on);
      ped.k.forEach((v, k) => setSlotKnob(ped.slot, k, v));
    }
  }

  presetName = preset.name;
  presetIsFactory = !!preset.factory;
  scheduleSave();
  refresh();
}

let presetIsFactory = true;   // pour distinguer un preset personnel qui porte le nom d'un preset d'usine
export function stepPreset(delta) {
  const list = allPresets();
  const bass = isBassMode();
  let i = list.findIndex((p) => p.name === presetName && !!p.factory === presetIsFactory);
  if (i < 0) i = list.findIndex((p) => p.name === presetName);
  for (let tries = 0; tries < list.length; tries++) {
    i = ((i < 0 ? (delta > 0 ? -1 : 0) : i) + (delta >= 0 ? 1 : -1) + list.length) % list.length;
    if (presetIsBass(list[i]) === bass) { loadPreset(list[i]); return; }
  }
}

export const firstPresetFor = (bass) => allPresets().find((p) => presetIsBass(p) === bass);

/** Instantané des réglages courants (format des presets de l'utilisateur). */
export function snapshot(name) {
  const v = {};
  for (const p of params) if (p.inPresets) v[p.id] = get(p.id);
  const peds = [];
  for (let slot = 0; slot < numSlots; slot++)
    if (slotTypes[slot] >= 0)
      peds.push({ slot, id: pedals[slotTypes[slot]].id, on: slotOn(slot), k: [0, 1, 2, 3].map((k) => slotKnob(slot, k)),
        ...(slotData[slot] ? { data: textOf(slot) } : {}) });
  return { name, values: v, pedals: peds };
}

function keepUserPreset(preset) {
  if (fileStore) {
    filePresets = sortByName([...filePresets.filter((p) => p.name !== preset.name), preset]);
    writePresetFile(preset);
  } else {
    storeUserPresets(sortByName([...storedPresets().filter((p) => p.name !== preset.name), preset]));
  }
}

export function saveUserPreset(name) {
  name = name.trim();
  if (!name || factoryPresets.some((p) => p.name === name)) return false;
  keepUserPreset(snapshot(name));
  presetName = name;
  scheduleSave();
  refresh();
  return true;
}

export function deleteUserPreset(name) {
  if (fileStore) {
    filePresets = filePresets.filter((p) => p.name !== name);
    fileStore.send({ t: 'presetDelete', name });
  } else {
    storeUserPresets(storedPresets().filter((p) => p.name !== name));
  }
  refresh();
}

/** GUITARE / BASSE (comme chooseInstrument du plug-in) : premier preset de l'instrument, sauf s'il y est déjà. */
export function chooseInstrument(bass) {
  const current = allPresets().find((p) => p.name === presetName);
  if (isBassMode() === bass && current && presetIsBass(current) === bass) return;
  loadPreset(firstPresetFor(bass));
  set('instrument', bass ? 1 : 0);
  const lowCut = get('lowCut');
  if (bass && lowCut > 30) set('lowCut', 25);
  else if (!bass && lowCut < 40) set('lowCut', 60);
}

//------------------------------------------------------------------------------
// Fichiers .jsgpreset : même format XML que le plug-in (échange possible entre les deux)
/** Un preset (format des presets de l'utilisateur) en fichier .jsgpreset. */
export function presetToXml(preset) {
  const esc = (s) => String(s).replace(/&/g, '&amp;').replace(/"/g, '&quot;').replace(/</g, '&lt;');
  let xml = `<?xml version="1.0" encoding="UTF-8"?>\n\n<JSGPRESET name="${esc(preset.name)}" version="3">\n`;
  for (const p of params) {
    const v = preset.values?.[p.id];
    if (p.inPresets && Number.isFinite(+v)) xml += `  <PARAM id="${p.id}" value="${+(+v).toFixed(4)}"/>\n`;
  }
  for (const ped of preset.pedals || []) {
    const info = pedals[pedalIndex[ped.id]];
    xml += `  <PEDAL slot="${ped.slot}" id="${esc(ped.id)}" name="${esc(info?.name ?? ped.id)}" on="${ped.on ? 1 : 0}"`;
    for (let k = 0; k < 4; k++) xml += ` k${k + 1}="${+(+(ped.k?.[k] ?? 0.5)).toFixed(5)}"`;
    if (ped.data) xml += ` data="${esc(ped.data)}"`;
    xml += '/>\n';
  }
  return xml + '</JSGPRESET>\n';
}

/** Réglages en cours, pour « Exporter ». */
export const exportPresetXml = () => presetToXml(snapshot(presetName || 'Mon preset'));

/** Lit un preset du plug-in ou de la version web. Renvoie { preset, skipped } ou null. */
export function parsePresetXml(text, fallbackName) {
  const doc = new DOMParser().parseFromString(text, 'application/xml');
  const root = doc.documentElement;
  if (!root || root.nodeName !== 'JSGPRESET') return null;
  const v = {};
  for (const e of root.getElementsByTagName('PARAM')) {
    const id = e.getAttribute('id');
    if (param(id)) v[id] = parseFloat(e.getAttribute('value'));
  }
  const peds = [], skipped = [];
  for (const e of root.getElementsByTagName('PEDAL')) {
    const id = e.getAttribute('id');
    if (pedalIndex[id] === undefined) { skipped.push(e.getAttribute('name') || id); continue; }
    peds.push({ slot: +e.getAttribute('slot'), id, on: e.getAttribute('on') !== '0',
      k: [1, 2, 3, 4].map((k) => parseFloat(e.getAttribute('k' + k) ?? '0.5')),
      ...(e.getAttribute('data') ? { data: e.getAttribute('data') } : {}) });
  }
  return { preset: { name: root.getAttribute('name') || fallbackName, values: v, pedals: peds }, skipped };
}

export function importPreset(preset) {
  keepUserPreset(preset);
  loadPreset(preset);
}

//------------------------------------------------------------------------------
// Mémorisation de la session dans le navigateur (réglages retrouvés au prochain lancement)
let saveTimer = null;
function scheduleSave() {
  clearTimeout(saveTimer);
  saveTimer = setTimeout(saveSession, 400);
}

export function saveSession() {
  if (audio?.plugin) {
    // Plug-in : la session est dans le projet du logiciel hôte ; seul le nom du preset reste à lui donner
    if (presetName !== lastSentPreset) { lastSentPreset = presetName; audio.send({ t: 'presetName', name: presetName }); }
    return;
  }
  localStorageSet('jsg.session', JSON.stringify({ values: Array.from(values), slots: Array.from(slotTypes), data: slotData.map((_, i) => textOf(i)), presetName }));
}

export function restoreSession() {
  for (const p of params) values[paramIndex[p.id]] = p.def;
  for (let s = 0; s < numSlots; s++) for (let k = 0; k < maxPedalKnobs; k++) values[slotParamIndex(s, 1 + k)] = 0.5;

  try {
    const data = JSON.parse(localStorageGet('jsg.session') || 'null');
    if (data && data.values?.length === numParams) {
      data.values.forEach((v, i) => (values[i] = v));
      data.slots.forEach((t, i) => (slotTypes[i] = t < pedals.length ? t : -1));
      for (let i = 0; i < numSlots; i++) slotData[i] = readData(slotTypes[i], data.data?.[i]);
      presetName = data.presetName || '';
      if (keepsLastSession()) return true;
    }
  } catch { /* session illisible : on repart du premier preset */ }

  // Le logiciel s'ouvre sur le premier preset ; les réglages hors presets (volumes…) restent ceux de la dernière fois
  loadPreset({ ...factoryPresets[0], factory: true });
  return false;
}

/** Au démarrage : premier preset d'usine (par défaut), ou réglages de la dernière fois. */
export const keepsLastSession = () => localStorageGet('jsg.keepSession') === '1';
export const setKeepsLastSession = (on) => localStorageSet('jsg.keepSession', on ? '1' : '0');
