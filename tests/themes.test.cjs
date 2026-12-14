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

const {test} = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');
const path = require('node:path');

const view = path.join(__dirname, '../Data/PrismaUI/views/Chronicle');
const controls = fs.readFileSync(path.join(view, 'controls.js'), 'utf8');
const css = fs.readFileSync(path.join(view, 'styles.css'), 'utf8');
const html = fs.readFileSync(path.join(view, 'index.html'), 'utf8');

function loadControls() {
  const context = vm.createContext({console: {error() {}}});
  vm.runInContext(controls, context);
  return context;
}

test('valid themes are kept and anything else falls back to Skyrim', () => {
  const context = loadControls();
  const normalize = theme => vm.runInContext(`normalizeTheme(${JSON.stringify(theme)})`, context);
  for (const theme of vm.runInContext('THEMES', context)) assert.equal(normalize(theme), theme);
  assert.equal(normalize('not-a-theme'), 'skyrim');
  assert.equal(normalize(undefined), 'skyrim');
  assert.equal(normalize(''), 'skyrim');
});

test('every theme has a settings option, and every non-default theme a style block', () => {
  const themes = vm.runInContext('THEMES', loadControls());
  for (const theme of themes) {
    assert.match(html, new RegExp(`<option value="${theme}"[ >]`), `missing <option> for ${theme}`);
    if (theme !== 'skyrim') {
      assert.match(css, new RegExp(`body\\[data-theme="${theme}"\\]\\s*\\{`), `missing style block for ${theme}`);
    }
  }
});

test('every theme colour used by the stylesheet has a default value', () => {
  const used = new Set([...css.matchAll(/var\((--theme-[a-z-]+)/g)].map(m => m[1]));
  // The default (Skyrim) theme is the body block that defines --theme-font.
  const defaults = css.match(/\nbody \{\s*--theme-font[\s\S]*?\n\}/)[0];
  for (const name of used) assert.match(defaults, new RegExp(`${name}\\s*:`), `${name} has no default`);
});

// CHRON-58: the suite's condensed face is hard to read in running text, so the
// default theme sets chat lines, the chat bar and the settings' help text and
// fields in a plain face installed with Windows. Tabs, headings and labels keep
// the suite's face, and the CJK fallbacks still follow every font.
test('running text is in a plain face; tabs, headings and labels keep the suite face', () => {
  const rule = selector => {
    const at = css.indexOf('\n' + selector + ' {');
    assert.ok(at >= 0, `no rule for ${selector}`);
    return css.slice(at, css.indexOf('}', at));
  };
  assert.match(css, /body \{ --read-font: 'Segoe UI', Tahoma, Arial, sans-serif; \}/);
  const defaults = css.match(/\nbody \{\s*--theme-font[\s\S]*?\n\}/)[0];
  assert.match(defaults, /--theme-font: var\(--dv-font\);/, 'the suite face stays the theme font');
  assert.match(defaults, /--theme-body-font: var\(--read-font\);/);
  for (const theme of ['daedric', 'dwemer', 'classic-mmo', 'modern']) {
    const block = css.match(new RegExp(`body\\[data-theme="${theme}"\\] \\{[\\s\\S]*?\\n\\}`))[0];
    assert.match(block, /--theme-body-font: var\(--theme-font\);/, `${theme} keeps its own face for chat text`);
  }
  assert.match(rule('.message'), /font-family: var\(--theme-body-font\), var\(--font-cjk\);/);
  assert.match(rule('#chat-input'), /font-family: var\(--theme-body-font\), var\(--font-cjk\);/);
  assert.match(css, /#interaction-tools #history-search \{ font-family: var\(--theme-body-font\), var\(--font-cjk\); \}/);
  assert.match(css, /\.sp-section-hint \{[^}]*font-family: var\(--read-font\), var\(--font-cjk\);/);
  assert.match(css, /#settings-panel \.dv-setting-row__label small \{ font-family: var\(--read-font\), var\(--font-cjk\);/);
  assert.match(rule('.sp-field'), /font: 400 \.95rem var\(--read-font\), var\(--font-cjk\);/);
  // The suite face stays where the look comes from.
  assert.match(rule('#chronicle-window'), /font-family: var\(--theme-font\), var\(--font-cjk\);/, 'tabs and buttons inherit the theme font');
  assert.match(rule('.tab'), /font-family: inherit;/);
  assert.match(rule('#input-bar.console-target #chat-input').replace(/^\n/, ''), /Consolas/, 'the Console target keeps its monospace face');
});
