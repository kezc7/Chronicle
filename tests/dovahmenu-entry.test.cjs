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

// CHRON-59: Chronicle's DovahMenu entry, checked in the source. DovahHub
// 0.99.37 and later have DovahMenu built in, so the entry must find the menu in
// DovahHub.dll too, ask again when the menu answers late, and say which DLL
// answered. The header's own pin is in dovah-headers.test.cjs.

'use strict';

const {test} = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const SRC = path.join(__dirname, '../src');
const read = file => fs.readFileSync(path.join(SRC, file), 'utf8').replace(/\r\n/g, '\n');

test('the pinned header asks DovahMenu.dll, then DovahHub.dll', () => {
  const header = read('DovahMenu_API.h');
  assert.match(header, /\{ L"DovahMenu\.dll", L"DovahHub\.dll" \}/);
  assert.match(header, /GetProcAddress\(mod, "DovahMenu_RequestApi"\)/);
});

test('the entry registers with the id the scan finds: the view folder and Magelight modId', () => {
  const module = read('DovahMenuModule.cpp');
  assert.match(module, /desc\.id = "Chronicle";/);
  assert.match(read('UiHostMagelight.cpp'), /mod\.modId = "Chronicle";/);
  assert.ok(fs.existsSync(path.join(__dirname, '../Data/PrismaUI/views/Chronicle/index.html')),
    'the PrismaUI view folder is Chronicle');
});

test('Chronicle asks again at data load and, the last time, at the first load', () => {
  const plugin = read('Plugin.cpp');
  const at = message => {
    const start = plugin.indexOf(`case SKSE::MessagingInterface::${message}:`);
    assert.ok(start >= 0, message);
    return plugin.slice(start, plugin.indexOf('break;', start));
  };
  assert.match(at('kPostPostLoad'), /DovahMenuModule::Register\(false\);/);
  assert.match(at('kDataLoaded'), /DovahMenuModule::Register\(false\);/);
  assert.match(at('kPostLoadGame'), /DovahMenuModule::Register\(true\);/);
  assert.match(at('kNewGame'), /DovahMenuModule::Register\(true\);/);
});

test('one answer ends the asking, and only the last try says no menu was found', () => {
  const module = read('DovahMenuModule.cpp');
  const register = module.slice(module.indexOf('void Register(bool a_lastTry)'), module.indexOf('void SetEnabled('));
  assert.match(register, /if \(g_menu \|\| g_gaveUp\) return;/);
  const notFound = register.indexOf('no launcher entry');
  assert.ok(notFound > register.indexOf('if (a_lastTry)'), 'the final "not found" line is for the last try only');
  assert.equal((module.match(/no launcher entry/g) || []).length, 1);
});

test('the log and the self-test name the DLL that answered', () => {
  const module = read('DovahMenuModule.cpp');
  assert.match(module, /"DovahHub \(its built-in menu\)"/);
  assert.match(module, /answered from \{\}; launcher entry/);
  assert.match(module, /" in " \+ g_host \+ " knows the entry/);
});

test('a late entry starts with the key, text and state Chronicle already asked for', () => {
  const module = read('DovahMenuModule.cpp');
  const setter = name => module.slice(module.indexOf(`void ${name}(`), module.indexOf('}', module.indexOf(`void ${name}(`)));
  // Each setter keeps the wanted value before it checks for a menu.
  for (const [name, store] of [['SetEnabled', 'g_enabled = a_enabled;'], ['SetDescription', 'g_description = '], ['SetHotkey', 'g_hotkey = ']]) {
    const body = setter(name);
    assert.ok(body.indexOf(store) >= 0 && body.indexOf(store) < body.indexOf('g_menu'), `${name} keeps its value first`);
  }
  assert.match(module, /desc\.hotkey = g_hotkey\.c_str\(\);/);
  assert.match(module, /SetEnabled\(g_enabled\);/);
});

test('the self-test skips once DovahHub has turned its list off', () => {
  const module = read('DovahMenuModule.cpp');
  const check = module.slice(module.indexOf('CheckEntry('));
  assert.ok(check.indexOf('if (!DOVAHMENU_API::RequestApi())') < check.indexOf('if (!g_entry)'));
});
