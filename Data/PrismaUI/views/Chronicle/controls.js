// Chronicle — Skyrim SE/AE chat and activity log
// Copyright (C) 2026 kezc7
//
// This file is part of Chronicle.
// Chronicle is free software: you can redistribute it and/or modify it under
// the terms of the GNU General Public License as published by the Free
// Software Foundation, either version 3 of the License, or (at your option)
// any later version.
//
// Chronicle is distributed in the hope that it will be useful, but WITHOUT
// ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
// FITNESS FOR A PARTICULAR PURPOSE. See the GNU General Public License for
// more details. See LICENSE.

'use strict';

const runtime = { connected: false, loaded: false, visible: false, profile: '', character: '', gameLanguage: '', host: '',
  lineage: null, lineageKey: 'null' };
// Lines of this character the loaded save never saw (play after it, another
// branch): kept in storage, not shown. Loading the save that saw them shows them.
let foldedHistory = [];

// The loaded save's stretches of play, from the native side: [[from, to], ...,
// [from, null]] in ms. null (a save from before 1.4.17) shows every line.
function lineageShows(timestamp) {
  if (!Array.isArray(runtime.lineage)) return true;
  const ts = Number(timestamp) || 0;
  return runtime.lineage.some(range => Array.isArray(range) && ts >= Number(range[0]) &&
    (range[1] === null || ts <= Number(range[1])));
}
// Chat window themes (styles.css body[data-theme] blocks); anything else,
// including a missing value, falls back to the default Skyrim theme.
const THEMES = ['skyrim', 'daedric', 'dwemer', 'classic-mmo', 'modern', 'minimal', 'transparent', 'high-contrast'];
function normalizeTheme(theme) { return THEMES.includes(theme) ? theme : 'skyrim'; }
let interactionOpen = false;
let bootstrapTimer = null;
let searchText = '';
let speakerFilter = '';
let focusPending = false;
let settingsSaveInFlight = null;
let settingsSaveQueued = null;
const PENDING_SETTINGS_KEY = 'chronicle_pending_settings';
// Magelight cannot switch a view between click-through and interactive, so it
// runs two copies of this page: 'hud' only shows the log, 'panel' takes input
// and is the only one that saves. Every other host runs one 'full' page.
let hostRole = 'full';

function setHostRole(role) { hostRole = role === 'hud' || role === 'panel' ? role : 'full'; }
function ownsStorage() { return hostRole !== 'hud'; }

// Magelight hands the panel's view to the hud copy when an interaction ends:
// settings, the window position, the viewed tab and the filters. Never lines
// (CHRON-52): both copies get every line from native, and a Clear republishes
// native's list to both. A snapshot from another character or save (one that
// landed after a load) is refused.
function exportViewState() {
  return JSON.stringify({
    config, activeChannel, search: searchText, speaker: speakerFilter,
    profile: runtime.profile, lineage: runtime.lineageKey,
  });
}

function importViewState(state) {
  if (!state || typeof state !== 'object' || !state.config || typeof state.config !== 'object') return false;
  if (typeof state.profile === 'string' && state.profile !== runtime.profile) return false;
  if (typeof state.lineage === 'string' && state.lineage !== runtime.lineageKey) return false;
  config = deepMerge(deepMerge({}, DEFAULT_CONFIG), state.config);
  normalizeConfig();
  const known = DEFAULT_CONFIG.channels[state.activeChannel] ||
    (typeof isCustomTab === 'function' && isCustomTab(state.activeChannel) && customTab(state.activeChannel));
  if (known) activeChannel = state.activeChannel;
  applyConfig();
  refreshSpeakerOptions();
  document.getElementById('history-search').value = typeof state.search === 'string' ? state.search : '';
  document.getElementById('speaker-filter').value = typeof state.speaker === 'string' ? state.speaker : '';
  switchChannel(activeChannel);
  wakeWindow();
  return true;
}

function interactionHint() {
  return t('status.hint', {interact: config.general.interact_hotkey, settings: config.general.config_hotkey.toUpperCase()});
}

function statusText(text) {
  document.getElementById('status-text').textContent = text;
  document.getElementById('sp-status').textContent = text;
}

function beginInteraction() {
  if (!runtime.connected || !runtime.loaded || !runtime.visible) return false;
  if (interactionOpen) return true;
  interactionOpen = true;
  focusPending = true;
  pointerReported = false;
  document.body.classList.add('interacting');
  refreshSpeakerOptions();
  if (typeof renderPadPrompts === 'function') renderPadPrompts();
  statusText(t('status.requestingMouse'));
  if (!sendToGame('focusAcquired', '')) {
    focusResult(false, 'status.noConnection');
    return false;
  }
  return true;
}

function closeInteraction(release = true) {
  // An open list or channel menu goes with the window, so the next open
  // doesn't find the pad and the keys still driving it (CHRON-32).
  if (typeof window !== 'undefined' && typeof window.dovahhubCloseDropdown === 'function') window.dovahhubCloseDropdown();
  if (typeof closeChannelMenu === 'function') closeChannelMenu();
  syncEscapeLayer();
  if (settingsOpen && typeof discardSettingsPreview === 'function') discardSettingsPreview();
  focusPending = false;
  interactionOpen = false;
  inputOpen = false;
  settingsOpen = false;
  document.body.classList.remove('interacting', 'mouse-active');
  document.getElementById('input-bar').classList.add('hidden');
  document.getElementById('settings-overlay').classList.add('hidden');
  document.getElementById('copy-output').hidden = true;
  if (document.activeElement && document.activeElement.blur) document.activeElement.blur();
  statusText(interactionHint());
  if (typeof keepListBottom === 'function') keepListBottom(!userScrolledUp); // the bars just closed
  if (typeof wakeWindow === 'function') wakeWindow(); // auto-hide counts from now
  syncEscapeLayer();  // nothing is open above the game now
  if (release) sendToGame('focusReleased', '');
}

// While a list is open, Escape (and B, which Magelight types as Escape) closes
// the list alone: the page tells native, which then leaves Escape to the page
// and, on Magelight, has the panel take Escape from the host (CHRON-32).
let escapeLayer = false;
// A small layer over the chat window is open: a list (CHRON-32), the chat bar's
// channel menu or its "/" commands. Escape and B are then the page's, to close
// that layer alone. Anything else, the chat bar and Settings included, goes back
// to the game in one press (CHRON-57).
function syncEscapeLayer() {
  const list = typeof window !== 'undefined' && !!(window.DovahHubChoices && window.DovahHubChoices.isOpen());
  const open = list || (typeof channelMenuOpen === 'function' && channelMenuOpen()) ||
    (typeof completeOpen === 'function' && completeOpen());
  if (open === escapeLayer) return open;
  escapeLayer = open;
  sendToGame('escapeLayer', open ? '1' : '0');
  return open;
}
// The list is added to and removed from the body.
if (typeof MutationObserver === 'function' && typeof document !== 'undefined' && document.body) {
  new MutationObserver(syncEscapeLayer).observe(document.body, {childList: true});
}

// CHRON-56: the first mouse event of each open window is reported once, so the
// log shows whether the host hands the mouse to the page at all.
let pointerReported = false;
function reportPointer(event) {
  if (!interactionOpen || pointerReported || hostRole === 'hud') return;
  pointerReported = true;
  sendToGame('pointerSeen', event && event.type === 'mousedown' ? 'press' : 'move');
}
if (typeof document !== 'undefined' && document && typeof document.addEventListener === 'function') {
  document.addEventListener('mousemove', reportPointer, true);
  document.addEventListener('mousedown', reportPointer, true);
}

function focusResult(success, reason) {
  if (hostRole === 'hud') return false;
  if (success && (!interactionOpen || !focusPending)) {
    // A grant that arrives after the interaction closed would leave Chronicle
    // holding the keyboard with nothing open; hand it straight back.
    if (!interactionOpen) sendToGame('focusReleased', '');
    return false;
  }
  focusPending = false;
  if (!success) closeInteraction(false);
  document.body.classList.toggle('mouse-active', success);
  statusText(t(reason));
  if (success && inputOpen) document.getElementById('chat-input').focus();
  return true;
}

function setVisibility(visible) {
  runtime.visible = visible;
  document.body.classList.toggle('runtime-hidden', !visible);
  if (!visible) closeInteraction(false);
}

// Called by the game side after the show/hide hotkey; the native side owns the
// visibility. Saved only when "Remember hidden state" is on.
function setUserHidden(hidden) {
  if (!config.general.remember_hidden || config.general.user_hidden === hidden) return;
  config.general.user_hidden = hidden;
  persistConfig();
}

// A line as the page keeps and hands on: no element, its history id if it has
// one, and the repeats counted on its row (CHRON-44).
function plainLine({channel, speaker, message, timestamp, id, count, last, ids, place, gameDays, gameHour}) {
  const line = {channel, speaker, message, timestamp};
  if (Number(id) > 0) line.id = Number(id);
  if (typeof place === 'string' && place) line.place = place;  // CHRON-48
  if (Number(gameDays) > 0) { line.gameDays = Number(gameDays); line.gameHour = Number(gameHour) || 0; }
  if (Number(count) > 1) {
    line.count = Number(count);
    line.last = Number(last) || timestamp;
    if (Array.isArray(ids) && ids.length > 1) line.ids = ids.slice();
  }
  return line;
}

// CHRON-41: the log is native's (Chronicle.dll's history, the loaded save's
// lines), handed over in the handshake; the page keeps no copy of its own.
// Lines it holds that native doesn't (a line queued for a page loaded again
// before its handshake, or one no history keeps) stay, in time order.
function showNativeLines(lines, extra) {
  const given = lines.filter(entry => entry && typeof entry === 'object' && typeof entry.message === 'string');
  const ids = new Set(given.map(entry => Number(entry.id) || 0).filter(id => id > 0));
  const kept = extra.filter(entry => !(Number(entry.id) > 0 && ids.has(Number(entry.id))));
  const all = given.map(plainLine).concat(kept)
    .sort((a, b) => (Number(a.timestamp) || 0) - (Number(b.timestamp) || 0));
  messages.length = 0;
  document.getElementById('message-list').replaceChildren();
  all.slice(-config.general.max_messages).forEach(entry => addMessage(entry, false));
  if (typeof refreshDividers === 'function') refreshDividers();
}

function setRuntime(data) {
  const lineageKey = JSON.stringify(Array.isArray(data.lineage) ? data.lineage : null);
  const nativeLines = Array.isArray(data.lines) ? data.lines : null;
  // Another character, or another save of this one: the log is that save's.
  if (runtime.profile !== data.profile || runtime.lineageKey !== lineageKey) {
    // A page the host loaded again (CHRON-30) may be handed lines it queued
    // while the page was gone, before it knows the character: they are this
    // character's newest and follow native's, unless native has them.
    const early = runtime.profile === '' && data.profile ? messages.map(plainLine) : [];
    messages.length = 0;
    foldedHistory = [];
    document.getElementById('message-list').replaceChildren();
    runtime.profile = data.profile;
    runtime.lineage = Array.isArray(data.lineage) ? data.lineage : null;
    runtime.lineageKey = lineageKey;
    inputHistory.length = 0;
    if (typeof inputHistoryChannel !== 'undefined') inputHistoryChannel.clear();
    inputHistoryIndex = -1;
    unreadCount = 0;
    userScrolledUp = false;
    showUnread(0);
    // A search or speaker filter belongs to the last character's (or save's) log.
    searchText = '';
    speakerFilter = '';
    document.getElementById('history-search').value = '';
    document.getElementById('speaker-filter').value = '';
    if (nativeLines) showNativeLines(nativeLines, early);
    else early.forEach(entry => addMessage(entry, false));
    // Lines from before native kept history are only in this page's old
    // storage: shown once and handed to native, which keeps them from then on.
    if (data.historyEmpty === true && runtime.profile && !messages.length) {
      const legacy = legacyHistory();
      if (legacy.length) {
        legacy.forEach(entry => addMessage(entry, false));
        sendToGame('historyImport', {profile: runtime.profile, lines: legacy});
      }
    }
    refreshSpeakerOptions();
  } else if (nativeLines) {
    // The same save published again: native's lines are still the log.
    showNativeLines(nativeLines, messages.map(plainLine).filter(entry => !entry.id));
    refreshSpeakerOptions();
  }
  runtime.loaded = data.loaded;
  runtime.character = data.character;
}

function historyKey() { return 'chronicle_history_' + runtime.profile; }

// The self-test (/selftest or DovahHub's Run self-test) asks which character
// the window shows, to check it is the one the game has loaded, and whether
// the page sees a controller (PrismaUI hands it the pad as a browser gamepad).
function chronicleSelfTest(token) {
  const api = typeof navigator !== 'undefined' && typeof navigator.getGamepads === 'function';
  const pads = api ? [...(navigator.getGamepads() || [])].filter(pad => pad && pad.connected !== false) : [];
  sendToGame('selfTestReply', {token: String(token), profile: runtime.profile || '', loaded: runtime.loaded === true,
    lines: messages.length, search: searchText, speaker: speakerFilter, lineage: runtime.lineageKey, folded: foldedHistory.length,
    pad: {api, connected: pads.length, id: pads.length ? String(pads[0].id || '').slice(0, 80) : ''}});
}

// The lines an old version kept in this page's storage, the loaded save's only.
function legacyHistory() {
  if (!ownsStorage() || !runtime.profile) return [];
  try {
    const saved = JSON.parse(localStorage.getItem(historyKey()) || '[]');
    if (!Array.isArray(saved)) return [];
    return saved.filter(entry => entry && typeof entry === 'object' && typeof entry.message === 'string' &&
      lineageShows(entry.timestamp)).map(plainLine).slice(-config.general.max_messages);
  } catch (_) { return []; }
}

function nativeBootstrap(data) {
  clearInterval(bootstrapTimer);
  runtime.connected = true;
  runtime.nativeHotkeys = data.nativeHotkeys === true;
  runtime.gameLanguage = data.gameLanguage || ''; // Skyrim's sLanguage, for "Auto"
  runtime.host = data.host || 'PrismaUI';
  // A host whose pages cannot fetch config.json (Magelight) sends the bundled
  // first-run defaults; the saved settings file still wins.
  if (data.defaults && typeof data.defaults === 'object' && !Array.isArray(data.defaults)) {
    config = deepMerge(config, data.defaults);
  }
  if (data.settings) config = deepMerge(deepMerge({}, DEFAULT_CONFIG), data.settings);
  normalizeConfig();
  applyConfig();
  if (typeof syncMagelightPad === 'function') syncMagelightPad();  // CHRON-43
  statusText(data.warning ? t('settings.loadFailed', {detail: data.warning})
    : t('status.version', {version: data.version, hint: interactionHint()}));
  // Migrate existing browser preferences once if no native settings file exists.
  if (!retryPendingSettings() && !data.settings && !data.warning) persistConfig();
}

function nativeHotkey(action, source) {
  // The panel copy answers; a release from here would cancel its focus request.
  if (hostRole === 'hud') return false;
  // The controller combo opened it: show the pad's prompts straight away.
  if (source === 'pad' && typeof setInputDevice === 'function') setInputDevice('gamepad');
  if (!runtime.connected || !runtime.loaded || !runtime.visible) {
    sendToGame('focusReleased', '');
    return false;
  }
  const handled = action === 'settings' ? openSettings() :
    action === 'input' ? openInput() :
    action === 'interact' ? beginInteraction() : false;
  if (!handled) sendToGame('focusReleased', '');
  return handled;
}

function startHandshake() {
  const handshake = () => {
    if (!runtime.connected) sendToGame('uiReady', '');
  };
  bootstrapTimer = setInterval(handshake, 500);
  handshake();
}

// detail is a translation key (or finished text); param fills its {detail}.
function saveResult(ok, detail, param) {
  statusText(t(detail, {detail: param}));
  document.getElementById('sp-status').classList.toggle('error', !ok);
}

function savePendingSettings(serialized) {
  try {
    localStorage.setItem(PENDING_SETTINGS_KEY, serialized);
    return true;
  } catch (_) {
    return false;
  }
}

function readPendingSettings() {
  try {
    const serialized = localStorage.getItem(PENDING_SETTINGS_KEY);
    if (!serialized) return null;
    const parsed = JSON.parse(serialized);
    if (!parsed || typeof parsed !== 'object' || Array.isArray(parsed)) {
      clearPendingSettings();
      return null;
    }
    return { serialized, settings: parsed };
  } catch (_) {
    clearPendingSettings();
    return null;
  }
}

function clearPendingSettings() {
  try { localStorage.removeItem(PENDING_SETTINGS_KEY); } catch (_) {}
}

function retryPendingSettings() {
  if (!ownsStorage()) return false;
  const pending = readPendingSettings();
  if (!pending) return false;

  config = deepMerge(deepMerge({}, DEFAULT_CONFIG), pending.settings);
  normalizeConfig();
  applyConfig();
  dispatchSettingsSave(JSON.stringify(config, null, 2));
  return true;
}

function dispatchSettingsSave(serialized) {
  settingsSaveInFlight = serialized;
  statusText(t('status.savingSettings'));
  if (!sendToGame('settingsChanged', serialized)) {
    settingsSaveInFlight = null;
    const latest = settingsSaveQueued || serialized;
    settingsSaveQueued = null;
    const cached = savePendingSettings(latest);
    saveResult(false, cached ? 'status.pendingRetry' : 'status.sessionOnly');
  }
}

function persistConfig() {
  if (!ownsStorage()) return;
  const serialized = JSON.stringify(config, null, 2);
  try {
    localStorage.setItem('chronicle_config', serialized);
  } catch (_) {}

  if (settingsSaveInFlight) {
    settingsSaveQueued = serialized;
    // Kept where a page loaded again finds it, not only in this page's memory:
    // if Magelight frees this page before the earlier save answers, the newest
    // Apply is still the one that wins and reaches the file (CHRON-54).
    savePendingSettings(serialized);
    statusText(t('status.savingLatest'));
    return;
  }
  dispatchSettingsSave(serialized);
}

function settingsSaveResult(ok, detail, param) {
  if (!settingsSaveInFlight) return;
  const attempted = settingsSaveInFlight;
  const queued = settingsSaveQueued;
  settingsSaveInFlight = null;
  settingsSaveQueued = null;

  if (queued) {
    // Keep the newest payload recoverable while it waits for its own result.
    savePendingSettings(queued);
    saveResult(ok, detail, param);
    dispatchSettingsSave(queued);
  } else if (ok) {
    clearPendingSettings();
    saveResult(ok, detail, param);
  } else if (!savePendingSettings(attempted)) {
    saveResult(ok, t(detail, {detail: param}) + ' ' + t('status.notCached'));
  } else {
    saveResult(ok, detail, param);
  }
}

function diagnosticsResult(data) {
  const yesNo = value => (typeof value === 'boolean' ? t(value ? 'diag.yes' : 'diag.no') : value);
  document.getElementById('diagnostics-output').textContent = [
    'Chronicle ' + data.version + ' / ' + (data.host || 'PrismaUI') + ' API ' + data.api,
    t('diag.connection', {value: t(data.bridge ? 'diag.connected' : 'diag.missing')}),
    t('diag.state', {loaded: yesNo(data.gameLoaded), visible: yesNo(data.visible)}),
    t('diag.focus', {focus: yesNo(data.focus), poller: yesNo(data.poller)}),
    t('diag.hudPath', {value: data.hudPath || t('diag.noneResolved')}),
    t('diag.messages', {value: data.messages}),
    t('diag.lastSubtitle', {value: data.lastSubtitle || t('diag.noneYet')}),
    t('diag.history', {lines: data.historyLines ?? 0, kb: data.historyKb ?? 0, file: data.historyFile || '-'}),
    t('diag.api', {subscribers: data.subscribers ?? 0,
      commands: Array.isArray(data.commands) && data.commands.length ? data.commands.map(c => '/' + c).join(', ') : '-'}),
    t('diag.attribution', {form: data.lastSpeakerFormId || '-', quest: data.lastOwnerQuest || '-'}),
    t('diag.settings', {value: data.settingsFile}),
  ].join('\n');
}

function matchesFilters(entry) {
  return (!speakerFilter || (entry.speaker || '') === speakerFilter) &&
    (!searchText || ((entry.speaker || '') + ' ' + entry.message).toLowerCase().includes(searchText));
}

function refreshFilters() {
  searchText = document.getElementById('history-search').value.toLowerCase().trim();
  speakerFilter = document.getElementById('speaker-filter').value;
  messages.forEach(entry => entry.el.classList.toggle('hidden',
    !shouldShowMessage(entry.channel) || !matchesFilters(entry)));
}

function refreshSpeakerOptions() {
  const select = document.getElementById('speaker-filter');
  const selected = select.value;
  select.replaceChildren();
  const all = document.createElement('option');
  all.value = ''; all.textContent = t('ui.allSpeakers'); select.appendChild(all);
  if (all.dataset) all.dataset.i18n = 'ui.allSpeakers'; // re-translated on language change
  [...new Set(messages.map(entry => entry.speaker).filter(Boolean))].sort().forEach(name => {
    const option = document.createElement('option'); option.value = name; option.textContent = name;
    select.appendChild(option);
  });
  select.value = [...select.options].some(option => option.value === selected) ? selected : '';
  speakerFilter = select.value;
  if (selected !== speakerFilter) refreshFilters();
}

function visibleHistoryText() {
  return messages.filter(entry => shouldShowMessage(entry.channel) && matchesFilters(entry))
    .map(entry => '[' + formatTimestamp(entry.timestamp) + '] ' +
      (entry.speaker ? entry.speaker + ': ' : '') + entry.message +
      (entry.count > 1 ? ' (\u00d7' + entry.count + ')' : '')).join('\n');
}

function copyHistory() {
  // A selectable fallback works in Ultralight even without Clipboard API access.
  const box = document.getElementById('copy-output');
  box.hidden = false; box.value = visibleHistoryText(); box.focus(); box.select();
  let copied = false;
  try { copied = document.execCommand('copy'); } catch (_) {}
  statusText(t(copied ? 'status.copied' : 'status.pressCtrlC'));
}

function resetWindowPosition() {
  config.window.position_x = 20;
  config.window.position_y = Math.max(20, window.innerHeight - config.window.height - 40);
  config.window.anchor = 'custom';
  applyConfig();
  // In settings it's a preview like every other field there: Apply saves it,
  // B or Close puts the window back (CHRON-34).
  if (settingsOpen) {
    document.getElementById('sp-anchor').value = 'custom';
    if (typeof syncPositionControls === 'function') syncPositionControls();
    return;
  }
  persistConfig();
}
