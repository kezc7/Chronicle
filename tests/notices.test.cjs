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

// THIRD_PARTY_NOTICES.md names the CommonLibSSE-NG commit both builds link and
// its licence text as it stands at that commit. vcpkg builds 3.6.0, commit
// d51fa09, from the colorglass registry baseline pinned in
// vcpkg-configuration.json; that commit is MIT (upstream became GPL-3.0-or-later
// with exceptions at 12f8518). A new baseline can bring a newer commit under
// other terms, so the pin is checked here too: change it, and this test sends
// you back to the notice.

'use strict';

const {test} = require('node:test');
const assert = require('node:assert/strict');
const crypto = require('node:crypto');
const fs = require('node:fs');
const path = require('node:path');

const ROOT = path.join(__dirname, '..');
const COMMIT = 'd51fa0938bf53f829ff83a144079136f0d4a2f18';
const BASELINE = 'eb2f2bd143b8f7c52b57ef5a822163b56f7be7d6';
// CommonLibSSE-NG's LICENSE at d51fa09, LF line endings (the same text vcpkg
// installs as share/commonlibsse-ng/copyright).
const LICENSE_SHA256 = 'f8f983d0d1e2bb361f117487465f21f5f4047acca3610f7aba3482d524c83ce4';
const read = name => fs.readFileSync(path.join(ROOT, name), 'utf8').replace(/\r\n/g, '\n');

function commonLibSection() {
  const notices = read('THIRD_PARTY_NOTICES.md');
  const start = notices.indexOf('\n## CommonLibSSE-NG\n');
  assert.ok(start >= 0, 'THIRD_PARTY_NOTICES.md has a CommonLibSSE-NG section');
  const end = notices.indexOf('\n## ', start + 1);
  return notices.slice(start, end < 0 ? undefined : end);
}

test('the notice names the CommonLibSSE-NG commit and its MIT text, word for word', () => {
  const section = commonLibSection();
  assert.ok(section.includes(COMMIT), 'names the commit');
  const block = /```text\n([\s\S]*?)\n```/.exec(section);
  assert.ok(block, 'the licence text is quoted');
  assert.equal(crypto.createHash('sha256').update(block[1] + '\n', 'utf8').digest('hex'), LICENSE_SHA256,
    'the quoted licence differs from CommonLibSSE-NG\'s LICENSE at that commit');
  assert.doesNotMatch(section.replace(/relicensing to GPL-3\.0-or-later with its modding and linking\s+exceptions/, ''),
    /GPL|Modding Exception|Linking Exception/, 'an MIT copy is never described as GPL or as granting exceptions');
});

test('the vcpkg baseline the notice was checked against is still the one pinned', () => {
  const config = JSON.parse(read('vcpkg-configuration.json'));
  const colorglass = (config.registries || []).find(registry => /colorglass/.test(registry.repository || ''));
  assert.ok(colorglass && colorglass.packages.includes('commonlibsse-ng'), 'commonlibsse-ng comes from the colorglass registry');
  assert.equal(colorglass.baseline, BASELINE,
    'the baseline moved: find the CommonLibSSE-NG commit it builds, check its licence, and update THIRD_PARTY_NOTICES.md and this test');
  assert.ok(commonLibSection().includes(BASELINE));
});

// CHRON-49: every library compiled into Chronicle.dll ships its whole licence in
// THIRD_PARTY_NOTICES.md (which both zips carry), word for word as vcpkg installs
// it (share/<package>/copyright), and so does the Magelight header's licence.
// Each text is pinned by hash; where a build tree is present the quote is also
// compared with vcpkg's own copy, and every package installed there must be named.
const LINKED = [
  {heading: '### nlohmann/json 3.11.3', share: 'nlohmann-json', sha: '62176251affdda17bece4ddd44271d68019e2448ca721d2c1af4c650f29c9898'},
  {heading: '### spdlog 1.15.1', share: 'spdlog', sha: 'c703fb8266409f5660523b307bbefd2bc8d7b92c848d0b973e6dd8640a5389f7'},
  {heading: '### {fmt} 11.0.2', share: 'fmt', sha: '07580f2a3b35709ce703d523f447b242f6dfec7582a8c0df102c7fa2849375f8'},
  {heading: '### rapidcsv 8.84', share: 'rapidcsv', sha: '8e60b029b7a16c4087af1e8dc695e4412f36f46819aa2fe1ef445e7776e40594'},
  {heading: '### Xbyak 7.24.2', share: 'xbyak', sha: 'd1627e1e8ddec41c429e333b5c4c5e117bee9043770003c8cf05dde87cb8ba09'},
];
// Magelight UI's license/LICENSE.txt (MIT, Copyright (c) 2026 Severause).
const MAGELIGHT_SHA256 = '1d3bc073f6ccb5f710f2cc0990ab81ab70832d4a43b02f6703042fa355f07203';
const tidy = text => text.replace(/\r\n/g, '\n').split('\n').map(line => line.trimEnd()).join('\n').trim();

function quoted(heading) {
  const notices = read('THIRD_PARTY_NOTICES.md');
  const at = notices.indexOf('\n' + heading + '\n');
  assert.ok(at >= 0, `THIRD_PARTY_NOTICES.md has "${heading}"`);
  const block = /```text\n([\s\S]*?)\n```/.exec(notices.slice(at));
  assert.ok(block, `"${heading}" quotes its licence`);
  return block[1];
}

test('each linked library\'s licence is quoted whole, word for word', () => {
  for (const {heading, sha} of LINKED) {
    assert.equal(crypto.createHash('sha256').update(quoted(heading) + '\n', 'utf8').digest('hex'), sha,
      `${heading}: the quoted licence changed or is cut short`);
  }
  assert.equal(crypto.createHash('sha256').update(quoted('## Magelight UI API header') + '\n', 'utf8').digest('hex'),
    MAGELIGHT_SHA256, 'the Magelight header\'s MIT text');
  // Shared phrases a cut copy would lose.
  for (const {heading} of LINKED) {
    const text = quoted(heading);
    assert.match(text, /Copyright \(c\)/, `${heading} keeps its copyright line`);
    assert.match(text, /Permission is hereby granted|Redistribution and use in source and binary forms/, `${heading} keeps its permission text`);
    assert.match(text, /WITHOUT WARRANTY|AS IS/, `${heading} keeps its warranty disclaimer`);
  }
});

test('the quotes match vcpkg\'s own copies, and every installed package is named', t => {
  const shares = ['x64-Release', 'x64-Release-Magelight', 'x64-RelWithDebInfo', 'x64-RelWithDebInfo-Magelight']
    .map(folder => path.join(ROOT, 'out', 'build', folder, 'vcpkg_installed', 'x64-windows-static', 'share'))
    .filter(folder => fs.existsSync(folder));
  if (!shares.length) { t.skip('no build tree here'); return; }
  const notices = read('THIRD_PARTY_NOTICES.md');
  for (const share of shares) {
    for (const {heading, share: name} of LINKED) {
      const file = path.join(share, name, 'copyright');
      assert.ok(fs.existsSync(file), `${name} is installed in ${share}`);
      assert.equal(tidy(quoted(heading)), tidy(fs.readFileSync(file, 'utf8')), `${heading} differs from ${file}`);
    }
    const named = new Set(LINKED.map(item => item.share).concat(['commonlibsse-ng']));
    for (const entry of fs.readdirSync(share)) {
      if (fs.existsSync(path.join(share, entry, 'copyright'))) {
        assert.ok(named.has(entry), `${entry} is installed but THIRD_PARTY_NOTICES.md doesn't carry its licence`);
      }
    }
  }
  assert.ok(notices.includes('SKSE_SUPPORT_XBYAK'), 'says why Xbyak is in the DLL');
});
