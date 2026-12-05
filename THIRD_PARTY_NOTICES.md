# Third-party notices

Chronicle's original native code, web UI, tests, build scripts, and documentation
are licensed under the GNU General Public License, version 3 or any later version.
See `LICENSE`.

The following third-party components are used by the build or distribution. Their
notices and license terms remain separate from Chronicle's license.

## PrismaUI API header

`src/PrismaUI_API.h` is copied from the [PrismaUI SKSE example plugin](https://github.com/PrismaUI-SKSE/example-skse-plugin).
The upstream header includes this permission notice: “For modders: Copy this file
into your own project if you wish to use this API.” The header is retained as a
separately identified interface artifact and is not relicensed by Chronicle's GPL
notice.

## Magelight UI API header

`src/MagelightUI_API.h` is copied from [Magelight UI](https://github.com/Severause/MagelightUI)
(`api/MagelightUI_API.h`, release 1.7.1), Copyright (c) 2026 Severause, MIT License. It is used
only by the Magelight build variant and is retained under its upstream terms;
it is not relicensed by Chronicle's GPL notice. Chronicle's release archives do
not redistribute the Magelight runtime.

Magelight UI's licence, as its release publishes it (`license/LICENSE.txt`):

```text
MIT License

Copyright (c) 2026 Severause

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## DovahHub API header

`src/DovahHub_API.h` is copied unchanged from [DovahHub](https://github.com/kezc7/DovahHub)
(`src/api/DovahHub_API.h`), by the same author and under the same GNU GPL, version 3.
Chronicle reaches DovahHub.dll through it at runtime only when DovahHub is installed.

## DovahHub list control

`dropdowns.js` and `dropdowns.css` in the chat window's folder are copied unchanged from
[DovahHub](https://github.com/kezc7/DovahHub) (`web/dropdowns.js` and `web/dropdowns.css`
at commit 8210744), by the same author and under the same GNU GPL, version 3. They draw
the settings' lists and the speaker filter, with or without DovahHub installed.

## DovahMenu API header

`src/DovahMenu_API.h` is copied unchanged from [DovahMenu](https://github.com/kezc7/DovahMenu)
(`include/DovahMenu_API.h`), by the same author and under the same GNU GPL, version 3.
Chronicle reaches DovahMenu.dll through it at runtime only when DovahMenu is installed.

## Build and link dependencies

`Chronicle.dll` is statically linked with the libraries below, built by vcpkg from the
baselines pinned in `vcpkg-configuration.json`. Each one's licence follows in full, as
vcpkg installs it (`share/<package>/copyright`).

- CommonLibSSE-NG 3.6.0: see its own section below.
- [nlohmann/json](https://github.com/nlohmann/json) 3.11.3: used directly by Chronicle. MIT License.
- [spdlog](https://github.com/gabime/spdlog) 1.15.1: Chronicle's log, linked through CommonLibSSE-NG. MIT License.
- [{fmt}](https://github.com/fmtlib/fmt) 11.0.2: used by spdlog and CommonLibSSE-NG. MIT License.
- [rapidcsv](https://github.com/d99dc/rapidcsv) 8.84: compiled into CommonLibSSE-NG's address-library loading. BSD 3-Clause License.
- [Xbyak](https://github.com/herumi/xbyak) 7.24.2: compiled into CommonLibSSE-NG's trampoline (its build sets `SKSE_SUPPORT_XBYAK`). BSD 3-Clause License.

### nlohmann/json 3.11.3

```text
MIT License

Copyright (c) 2013-2022 Niels Lohmann

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

### spdlog 1.15.1

```text
The MIT License (MIT)

Copyright (c) 2016 Gabi Melman.

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in
all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
THE SOFTWARE.

-- NOTE: Third party dependency used by this software --
This software depends on the fmt lib (MIT License),
and users must comply to its license: https://raw.githubusercontent.com/fmtlib/fmt/master/LICENSE
```

### {fmt} 11.0.2

```text
Copyright (c) 2012 - present, Victor Zverovich and {fmt} contributors

Permission is hereby granted, free of charge, to any person obtaining
a copy of this software and associated documentation files (the
"Software"), to deal in the Software without restriction, including
without limitation the rights to use, copy, modify, merge, publish,
distribute, sublicense, and/or sell copies of the Software, and to
permit persons to whom the Software is furnished to do so, subject to
the following conditions:

The above copyright notice and this permission notice shall be
included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE
LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION
OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION
WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

--- Optional exception to the license ---

As an exception, if, as a result of your compiling your source code, portions
of this Software are embedded into a machine-executable object form of such
source code, you may redistribute such embedded portions in such object form
without including the above copyright and permission notices.
```

### rapidcsv 8.84

```text
BSD 3-Clause License

Copyright (c) 2017, Kristofer Berggren
All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:

* Redistributions of source code must retain the above copyright notice, this
  list of conditions and the following disclaimer.

* Redistributions in binary form must reproduce the above copyright notice,
  this list of conditions and the following disclaimer in the documentation
  and/or other materials provided with the distribution.

* Neither the name of the copyright holder nor the names of its
  contributors may be used to endorse or promote products derived from
  this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE
FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```

### Xbyak 7.24.2

```text
Copyright (c) 2007 MITSUNARI Shigeo
All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:

Redistributions of source code must retain the above copyright notice, this
list of conditions and the following disclaimer.
Redistributions in binary form must reproduce the above copyright notice,
this list of conditions and the following disclaimer in the documentation
and/or other materials provided with the distribution.
Neither the name of the copyright owner nor the names of its contributors may
be used to endorse or promote products derived from this software without
specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT OWNER OR CONTRIBUTORS BE
LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
THE POSSIBILITY OF SUCH DAMAGE.
```

## CommonLibSSE-NG

Both builds (PrismaUI and Magelight) link CommonLibSSE-NG 3.6.0, built by vcpkg from
the colorglass registry pinned in `vcpkg-configuration.json` (baseline
`eb2f2bd143b8f7c52b57ef5a822163b56f7be7d6`). The source it builds is commit
`d51fa0938bf53f829ff83a144079136f0d4a2f18` ("Bump version numbers for 3.6.0 release.",
20 Nov 2022) of [CommonLibSSE-NG](https://github.com/alandtse/CommonLibSSE-NG). That
commit predates upstream's relicensing to GPL-3.0-or-later with its modding and linking
exceptions (commit `12f8518`, 25 Jul 2026), so the code Chronicle links is under the
MIT License, as it stands at that commit:

```text
MIT License

Copyright (c) 2018 Ryan-rsm-McKenzie

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

A change to the vcpkg baseline can move CommonLibSSE-NG to a newer commit under other
terms; this notice is checked again whenever the baseline changes.

## Theme kit, fonts and the build tree

The settings window uses the Dovah suite theme kit (`theme/dovah-theme.css`, from
DovahHub) with the [Barlow Condensed](https://github.com/jpt/barlow) font, which ships
beside it under the SIL Open Font License 1.1 (`theme/fonts/OFL-BarlowCondensed.txt`).

The exact notices for the resolved packages are available in the vcpkg install
tree under `share/<package>/copyright`. Chronicle's release archive does not
redistribute that build tree or the Skyrim, SKSE, Address Library, or PrismaUI
runtime files; those must be obtained under their own terms.
