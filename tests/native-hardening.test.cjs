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

// Native fixes the test programs can't run, because they need the game's
// library (CommonLibSSE-NG) or a host: read from source, so a later change
// can't drop them quietly. The behaviour tests sit beside the code they cover
// where the harness allows (RuntimeTests, MessageBuilderTests, the page tests).

'use strict';

const {test} = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

// Line ends as git checks them out (CRLF on Windows) or as an editor saved them: one form.
const src = name => fs.readFileSync(path.join(__dirname, '../src', name), 'utf8').replace(/\r\n/g, '\n');
const body = (text, signature) => {
  const at = text.indexOf(signature);
  assert.ok(at >= 0, `${signature} exists`);
  let depth = 0;
  for (let i = text.indexOf('{', at); i < text.length; ++i) {
    if (text[i] === '{') ++depth;
    else if (text[i] === '}' && --depth === 0) return text.slice(at, i + 1);
  }
  throw new Error(`${signature} has no end`);
};

test('CHRON-35: a history read returns a save the writer is still writing, not the file it replaces', () => {
  const writer = src('HistoryWriter.cpp');
  assert.match(writer, /std::map<std::filesystem::path, std::shared_ptr<const Job>> g_inFlight;/);
  const load = body(writer, 'std::vector<ChronicleHistory::Line> Load(const std::filesystem::path& path)');
  const queued = load.indexOf('g_jobs.find(path)');
  const writing = load.indexOf('g_inFlight.find(path)');
  const disk = load.indexOf('std::filesystem::exists(path)');
  assert.ok(queued > 0 && queued < writing && writing < disk, 'queued, then being written, then the disk');
  const run = body(writer, 'void Run()');
  assert.match(run, /g_inFlight\[path\] = taken;/, 'the writer keeps the job while it writes');
  assert.match(run, /it->second == job\) g_inFlight\.erase\(it\);/, 'and lets go of it after');
});

test('CHRON-36: the subtitle poller copies the game\'s list under its lock and works on the copy', () => {
  const events = src('Events.cpp');
  const copy = events.indexOf('RE::BSSpinLockGuard locker(mgr->lock);');
  assert.ok(copy > 0, 'the manager\'s own lock');
  const block = events.slice(copy, events.indexOf('m_activeSubtitles = std::move(current);', copy));
  assert.doesNotMatch(block.slice(block.indexOf('}')), /mgr->subtitles/, 'nothing reads the list after the lock');
  assert.match(block, /for \(const auto& \[speaker, text\] : subtitles\)/);
});

test('CHRON-36: an interaction ending forgets the controller combo\'s held buttons', () => {
  const close = body(src('Chronicle.cpp'), 'void Chronicle::ForceCloseInput()');
  assert.match(close, /std::lock_guard lock\(m_padMutex\);\s*m_padGate\.Reset\(\);/);
  assert.match(close, /SetEscapeLayer\(false\);/, 'and the page\'s list (CHRON-32)');
});

test('CHRON-37: Magelight\'s events and the handover answer are handled on the game-thread pump', () => {
  const host = src('UiHostMagelight.cpp');
  const onEvent = body(host, 'static void OnEvent(const EventData* ev, void* user)');
  assert.match(onEvent, /GameThread::Post\(\[self, type = ev->type, view = ev->view, detail = std::string\(/);
  assert.doesNotMatch(onEvent, /switch|m_panelActive|ReturnToHud/, 'no state changes on the callback thread');
  const onExported = body(host, 'static void OnExported(ViewId, const char* result, const char* exception, void* user)');
  const posted = onExported.indexOf('GameThread::Post(');
  assert.ok(posted > 0 && onExported.indexOf('m_panelActive') > posted, 'the swap back happens on the pump');
  assert.match(onExported, /result = std::string\(result \? result : ""\)/, 'the strings are copied before the call ends');
});

test('CHRON-32: native leaves Escape to the page while it has a list open, and Magelight lets the panel take it', () => {
  const chronicle = src('Chronicle.cpp');
  assert.match(chronicle, /RegisterListener\("escapeLayer"/);
  assert.match(chronicle, /state\.pageLayer = m_escapeLayer;/);
  assert.match(body(chronicle, 'void Chronicle::SetEscapeLayer(bool open)'), /UiHost\(\)\.CaptureEscape\(open\);/);
  assert.match(body(src('UiHostMagelight.cpp'), 'void CaptureEscape(bool capture) override'), /m_api->SetEscapeCapture\(m_panel, capture\)/);
  assert.match(fs.readFileSync(path.join(__dirname, '../Data/PrismaUI/views/Chronicle/bridge.js'), 'utf8'), /'escapeLayer'[,\]]/);
});

test('CHRON-39: a SkyrimNet name answer from before a load is dropped, and byte cuts keep whole characters', () => {
  const net = src('SkyrimNet.cpp');
  assert.match(net, /new NameReply\(text, name, crosshair, Chronicle::GetSingleton\(\)->WorldRevision\(\)\)/);
  assert.match(net, /chronicle->WorldRevision\(\) != world/);
  assert.match(src('Api.cpp'), /ChronicleUtf8::Cut\(ChronicleUtf8::ReplaceInvalid\(desc->help\)\.value, 200\)/);
  for (const name of ['Api.cpp', 'SelfTest.cpp', 'Events.cpp']) {
    assert.doesNotMatch(src(name), /ReplaceInvalid\([^;]*\)\.value\.substr\(/, `${name}: no plain cut after cleaning`);
  }
  assert.doesNotMatch(src('Chronicle.h'), /m_hideInMenus|m_hideInPhotoMode/, 'the unused copies are gone');
});

test('CHRON-50: the writer stays within what the reader takes, one line is capped, and an oversized file is kept aside', () => {
  const writer = src('HistoryWriter.cpp');
  assert.match(writer, /ChronicleHistory::SerializeWithin\(lines, ChronicleHistory::kMaxFileBytes, &kept\)/, 'the writer keeps to the limit');
  assert.match(writer, /kMaxFileSize = ChronicleHistory::kMaxFileBytes;/, 'one limit for both');
  assert.match(writer, /backup \+= L"\.bak";[\s\S]{0,200}MoveFileExW\(path\.c_str\(\), backup\.c_str\(\)/, 'an oversized file is kept as .bak');
  assert.match(src('Chronicle.cpp'), /message = ChronicleUtf8::Cut\(message, ChronicleHistory::kMaxLineBytes\);/);
});

test('CHRON-51: a mod event keeps the world it was sent in, all the way to the history', () => {
  const events = src('Events.cpp');
  const sink = body(events, 'RE::BSEventNotifyControl SkyrimNetEventSink::ProcessEvent(\n    const SKSE::ModCallbackEvent* a_event,\n    RE::BSTEventSource<SKSE::ModCallbackEvent>*)');
  assert.match(sink, /if \(!chronicle->IsGameLoaded\(\)\) return RE::BSEventNotifyControl::kContinue;/, 'no game, no line');
  assert.ok(sink.indexOf('const auto world = chronicle->WorldRevision();') < sink.indexOf('GameThread::Post('), 'captured before the post');
  assert.match(sink, /ChronicleRuntime::SameWorld\(world, self->WorldRevision\(\), self->IsGameLoaded\(\)\)/, 'checked when it runs');
  const handler = events.slice(events.indexOf('void HandleModEvent('), events.indexOf('RE::BSEventNotifyControl SkyrimNetEventSink::ProcessEvent'));
  const sends = handler.match(/SendMessage\(/g) || [];
  assert.ok(sends.length >= 7);
  assert.equal((handler.match(/, \{\}, world\);/g) || []).length, sends.length, 'every line from a mod event carries its world');
  const chronicle = src('Chronicle.cpp');
  assert.match(chronicle, /if \(!ChronicleRuntime::SameWorld\(world, m_worldRevision\.load\(\), m_gameLoaded\.load\(\)\)\) return;/);
  assert.match(chronicle, /const auto revision = world == ChronicleRuntime::kCurrentWorld \? m_worldRevision\.load\(\) : world;/, 'the line keeps the world it came with');
  for (const name of ['playerInput', 'consoleCommand']) {
    const at = chronicle.indexOf(`RegisterListener("${name}"`);
    assert.match(chronicle.slice(at, at + 400), /world = GetSingleton\(\)->WorldRevision\(\)\][\s\S]*WorldRevision\(\) != world/, `${name} keeps the world it was typed in`);
  }
});

test('CHRON-53: the input sink claims only its own events, and a menu closes the key gate at once', () => {
  const events = src('Events.cpp');
  const sink = events.slice(events.indexOf('RE::BSEventNotifyControl ChronicleInputSink::ProcessEvent'), events.indexOf('namespace\n{\n    constexpr std::array<const char*, 4> kDefaultHudSubtitlePaths'));
  assert.doesNotMatch(sink, /kStop/, 'the batch always goes on');
  assert.match(events, /void Claim\(RE::ButtonEvent\* a_button\)\s*\{\s*a_button->GetRuntimeData\(\)\.value = 0\.0F;[^\n]*\s*a_button->GetRuntimeData\(\)\.heldDownSecs = 0\.0F;/);
  assert.match(sink, /if \(claim\) Claim\(button\);/);
  const menu = body(events, 'RE::BSEventNotifyControl MenuEventSink::ProcessEvent(\n    const RE::MenuOpenCloseEvent* a_event,\n    RE::BSTEventSource<RE::MenuOpenCloseEvent>*)');
  assert.ok(menu.indexOf('NoteMenuOpening()') >= 0 && menu.indexOf('NoteMenuOpening()') < menu.indexOf('GameThread::Post('), 'noted before the post');
  assert.ok(menu.indexOf('MenuOpeningHandled()') > menu.indexOf('OnMenuOpenClose(menuName, opening)'), 'lowered once handled');
  assert.match(src('Chronicle.cpp'), /state\.menuOpening = m_menusOpening\.load\(\) > 0;/);
  assert.match(src('RuntimePolicy.h'), /const bool free = \(s\.keysFree \|\| s\.dialogueOnly\) && !s\.menuOpening;/);
});

test('CHRON-55: on a game version Chronicle isn\'t built for, it logs a line and declines before any game address is read', () => {
  const plugin = src('Plugin.cpp');
  const load = plugin.slice(plugin.indexOf('SKSEPluginLoad(const SKSE::LoadInterface* a_skse)'));
  assert.ok(load.indexOf('RunsOnThisGame(a_skse)') >= 0 && load.indexOf('RunsOnThisGame(a_skse)') < load.indexOf('SKSE::Init(a_skse)'),
    'the check comes before SKSE::Init loads the address library');
  const gate = plugin.slice(plugin.indexOf('bool RunsOnThisGame('), plugin.indexOf('SKSEPluginLoad('));
  assert.match(gate, /ChronicleRuntime::SupportedRuntime\(game\.major\(\), game\.minor\(\), game\.patch\(\), vr\)/);
  assert.doesNotMatch(gate, /log_directory|REL::ID|RELOCATION_ID|REL::Relocation|spdlog/, 'nothing in it reads a game address');
  assert.match(gate, /Chronicle\.log/);
  assert.match(gate, /return false;\s*\}\s*\}\s*$/, 'it declines rather than failing');
  assert.match(src('RuntimePolicy.h'), /if \(vr\) return major == 1 && minor == 4 && patch == 15;\s*return major == 1 && \(\(minor == 5 && patch == 97\) \|\| \(minor == 6 && patch == 1170\) \|\| \(minor == 7 && patch == 104\)\);/);
});
