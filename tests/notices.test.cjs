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
// quotes its terms as they stand at that commit. Since CHRON-60 that is 7.0.0, commit
// 8b032fa, built from source in lib/commonlibsse-ng: GPL-3.0-or-later with its modding
// and linking exceptions, keeping its old MIT text for attribution. The build checks the
// copy is 7.0.0 or newer; when a build tree's copy is present, its exceptions and MIT
// text are compared with the quotes here, so a different commit sends you back to the
// notice. The vcpkg baseline is pinned here too, for the same reason.

'use strict';

const {test} = require('node:test');
const assert = require('node:assert/strict');
const crypto = require('node:crypto');
const fs = require('node:fs');
const path = require('node:path');

const ROOT = path.join(__dirname, '..');
const COMMIT = '8b032fa992750d654d6d38a33731714d8b86be1f';
const BASELINE = 'ee12231b20c95013c6638d845d04c91559a1d1ff';
const COMMONLIB = path.join(ROOT, 'lib', 'commonlibsse-ng');
const tidy = text => text.replace(/\r\n/g, '\n').split('\n').map(line => line.trimEnd()).join('\n').trim();
const read = name => fs.readFileSync(path.join(ROOT, name), 'utf8').replace(/\r\n/g, '\n');

function commonLibSection() {
  const notices = read('THIRD_PARTY_NOTICES.md');
  const start = notices.indexOf('\n## CommonLibSSE-NG\n');
  assert.ok(start >= 0, 'THIRD_PARTY_NOTICES.md has a CommonLibSSE-NG section');
  const end = notices.indexOf('\n## ', start + 1);
  return notices.slice(start, end < 0 ? undefined : end);
}

function quotes(section) {
  return [...section.matchAll(/```text\n([\s\S]*?)\n```/g)].map(match => match[1]);
}

test('the notice names the CommonLibSSE-NG commit, its licence and both exceptions, word for word', () => {
  const section = commonLibSection();
  assert.ok(section.includes(COMMIT), 'names the commit');
  assert.match(section, /GPL-3\.0-or-later WITH Modding Exception AND GPL-3\.0\s+Linking Exception/, 'names its licence');
  const [exceptions, mit, openvr] = quotes(section);
  assert.ok(exceptions && mit && openvr, 'quotes the exceptions, the MIT attribution and the OpenVR licence');
  assert.match(exceptions, /^Modding Exception$/m);
  assert.match(exceptions, /^GPL-3\.0 Linking Exception \(with Corresponding Source\)$/m);
  assert.match(mit, /^MIT License\n\nCopyright \(c\) 2018 Ryan-rsm-McKenzie\n/);
  assert.match(openvr, /^Copyright \(c\) 2015, Valve Corporation\n/);
  assert.match(section, /60eb187801956ad277f1cae6680e3a410ee0873b/, 'names the OpenVR commit');
  if (fs.existsSync(COMMONLIB)) {
    const file = name => fs.readFileSync(path.join(COMMONLIB, name), 'utf8');
    assert.equal(tidy(exceptions), tidy(file('EXCEPTIONS.md')), 'the exceptions differ from lib/commonlibsse-ng/EXCEPTIONS.md');
    assert.equal(tidy(mit), tidy(file('licenses/LICENSE-MIT')), 'the MIT text differs from lib/commonlibsse-ng/licenses/LICENSE-MIT');
    assert.equal(tidy(openvr), tidy(file('extern/openvr/LICENSE')), 'the OpenVR licence differs from its copy');
    assert.match(file('CHANGELOG.md'), /## \[7\.0\.0\]/, 'lib/commonlibsse-ng is 7.0.0');
  }
});

test('the vcpkg baseline the notice was checked against is still the one pinned', () => {
  const config = JSON.parse(read('vcpkg-configuration.json'));
  assert.equal((config.registries || []).length, 0, 'every package comes from the default registry');
  assert.equal(config['default-registry'].baseline, BASELINE,
    'the baseline moved: check each linked library\'s version and licence, and update THIRD_PARTY_NOTICES.md and this test');
  assert.ok(read('THIRD_PARTY_NOTICES.md').includes(BASELINE));
  const manifest = JSON.parse(read('vcpkg.json'));
  assert.deepEqual(manifest.overrides, [{name: 'nlohmann-json', version: '3.11.3', 'port-version': 1}]);
});

// CHRON-49: every library compiled into Chronicle.dll ships its whole licence in
// THIRD_PARTY_NOTICES.md (which both zips carry), word for word as vcpkg installs
// it (share/<package>/copyright), and so does the Magelight header's licence.
// Each text is pinned by hash; where a build tree is present the quote is also
// compared with vcpkg's own copy, and every package installed there must be named.
const LINKED = [
  {heading: '### nlohmann/json 3.11.3', share: 'nlohmann-json', sha: '62176251affdda17bece4ddd44271d68019e2448ca721d2c1af4c650f29c9898'},
  {heading: '### spdlog 1.16.0', share: 'spdlog', sha: 'c703fb8266409f5660523b307bbefd2bc8d7b92c848d0b973e6dd8640a5389f7'},
  {heading: '### {fmt} 12.1.0', share: 'fmt', sha: '07580f2a3b35709ce703d523f447b242f6dfec7582a8c0df102c7fa2849375f8'},
  {heading: '### rapidcsv 8.90', share: 'rapidcsv', sha: '8e60b029b7a16c4087af1e8dc695e4412f36f46819aa2fe1ef445e7776e40594'},
  {heading: '### DirectX Tool Kit (October 2025)', share: 'directxtk', sha: 'c2cfccb812fe482101a8f04597dfc5a9991a6b2748266c47ac91b6a5aae15383'},
  {heading: '### DirectXMath (April 2025)', share: 'directxmath', sha: 'c2cfccb812fe482101a8f04597dfc5a9991a6b2748266c47ac91b6a5aae15383'},
];
// Magelight UI's license/LICENSE.txt (MIT, Copyright (c) 2026 Severause).
const MAGELIGHT_SHA256 = '1d3bc073f6ccb5f710f2cc0990ab81ab70832d4a43b02f6703042fa355f07203';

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
    const named = new Set(LINKED.map(item => item.share));
    for (const entry of fs.readdirSync(share)) {
      if (fs.existsSync(path.join(share, entry, 'copyright'))) {
        assert.ok(named.has(entry), `${entry} is installed but THIRD_PARTY_NOTICES.md doesn't carry its licence`);
      }
    }
  }
  assert.ok(notices.includes('SKSE_SUPPORT_XBYAK'), 'says why Xbyak is not in the DLL');
  for (const share of shares) assert.ok(!fs.existsSync(path.join(share, 'xbyak')), 'Xbyak is not installed');
});
