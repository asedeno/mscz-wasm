#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Generate LICENSE.GPL, LICENSE.MIT, and THIRD_PARTY_NOTICES.txt in OUT_DIR
for MuseScore Studio 4.5.2 WebAssembly builds (`app-web` and `wasm-cli`).
"""

from __future__ import annotations

import shutil
import sys
from pathlib import Path


def read_text_fallback(path: Path) -> str:
    raw = path.read_bytes()
    try:
        return raw.decode("utf-8").strip()
    except UnicodeDecodeError:
        return raw.decode("latin-1").strip()


def main() -> int:
    if len(sys.argv) != 4:
        print(f"Usage: {sys.argv[0]} <musescore_src_dir> <wasm_pkg_dir> <out_dir>", file=sys.stderr)
        return 1

    src_dir = Path(sys.argv[1]).resolve()
    pkg_dir = Path(sys.argv[2]).resolve()
    out_dir = Path(sys.argv[3]).resolve()
    out_dir.mkdir(parents=True, exist_ok=True)

    # Copy primary GPL-3.0-only and MIT license texts
    gpl_src = src_dir / "LICENSE.txt"
    if not gpl_src.is_file():
        gpl_src = pkg_dir / "LICENSE.GPL"
    shutil.copy2(gpl_src, out_dir / "LICENSE.GPL")
    shutil.copy2(pkg_dir / "LICENSE.MIT", out_dir / "LICENSE.MIT")

    # Canonical SIL OFL-1.1 license text and MS Basic.sf3 license text from upstream tree
    ofl_text = read_text_fallback(src_dir / "fonts" / "leland" / "LICENSE.txt")
    ms_basic_license = read_text_fallback(src_dir / "share" / "sound" / "MS Basic_License.md")

    notices = f"""\
================================================================================
THIRD-PARTY & COMPONENT LICENSE NOTICES — MUSESCORE STUDIO 4.5.2 WEBASSEMBLY
================================================================================

1. COMBINED WEBASSEMBLY BINARIES (`MuseScoreStudio.wasm`, `mscore-cli.wasm`)
--------------------------------------------------------------------------------
- MuseScore Studio 4.5.2 (`v4.5.2`), patches (`patches/*.patch`), Wasm
  C++/QML modules (`wasm-src/`), shared daemon entrypoint (`shared/ms4-wasm/`),
  and `web/` host/JS bridge (`viewer.html`, `index.html`, `distr/*`, including
  `qtloader.js` Copyright (C) The Qt Company Ltd.):
  Copyright (C) 2002-2025 MuseScore Limited and contributors.
  Licensed under the GNU General Public License version 3 only (`GPL-3.0-only`).
  See `LICENSE.GPL` for full terms and warranty disclaimer.
- Complete Corresponding Source (CCS):
  Includes MuseScore Studio `v4.5.2`, Qt 6.10.2 (`wasm_singlethread` static
  libraries, elected under `GPL-3.0`), HarfBuzz 7.1.0, FreeType 2, FluidSynth
  2.3.3 (`LGPL-2.1-or-later`), Xiph `libogg` / `libvorbis` (Emscripten ports),
  Emscripten 4.0.7 runtime sysroot libraries, and the `mscz-wasm`
  build recipes, QPA plugin, Wasm sources, and patches.

2. NET-NEW STANDALONE COMPONENTS (`MIT` LICENSE)
--------------------------------------------------------------------------------
The following original standalone components authored for this build are
licensed under the MIT License (see `LICENSE.MIT`):
  - `shared/qheadless/` (Minimal Qt 6 static headless raster QPA plugin)
  - `cli/mscore-cli` (Headless Node.js CLI wrapper)
  - `build.sh`, `notices/generate_notices.py`, `verify/*.cjs`
When compiled and statically linked into `mscore-cli.wasm` or
`MuseScoreStudio.wasm`, the resulting combined binary is distributed under
`GPL-3.0-only`.

================================================================================
3. EMBEDDED SIL OPEN FONT LICENSE 1.1 (`OFL-1.1`) FONTS
================================================================================
The following fonts embedded via Qt resources in `MuseScoreStudio.wasm` and
`mscore-cli.wasm` are licensed under the SIL Open Font License, Version 1.1
(reproduced in full below per OFL-1.1 Condition 2):

- Leland & Leland Text (`Leland.otf`, `LelandText.otf`):
  Copyright (c) 2020-2025 MuseScore Limited (Martin Keary, Simon Smith) and
  Steinberg Media Technologies GmbH, with Reserved Font Name "Leland".
- Edwin (`Edwin-Roman.otf`, `Edwin-Bold.otf`, `Edwin-Italic.otf`, `Edwin-BdIta.otf`):
  Copyright (c) 2020 MuseScore BVBA (Martin Keary, Simon Smith) and URW++
  New Century Schoolbook contributors. Licensed under SIL OFL 1.1.
- Bravura & Bravura Text (`Bravura.otf`, `BravuraText.otf`):
  Copyright (c) 2013-2020 Steinberg Media Technologies GmbH, with Reserved Font
  Name "Bravura".
- Petaluma, Petaluma Text & Petaluma Script (`Petaluma*.otf`):
  Copyright (c) 2018-2020 Steinberg Media Technologies GmbH, with Reserved Font
  Name "Petaluma".
- Finale Maestro & Finale Maestro Text (`FinaleMaestro*.otf`):
  Copyright (c) 2021 MakeMusic, Inc., with Reserved Font Name "Finale Maestro".
- Finale Broadway & Finale Broadway Text (`FinaleBroadway*.otf`):
  Copyright (c) 2021 MakeMusic, Inc., with Reserved Font Name "Finale Broadway".
- Gootville & Gootville Text (`Gootville.otf`, `GootvilleText.otf`):
  Copyright (c) Grzegorz Pruchniakowski (Gootector), based on Gonville by Simon
  Tatham and SMuFL/Bravura templates by Daniel Spreadbury (Steinberg). Licensed
  under SIL OFL 1.1.
- MuseJazz & MuseJazz Text (`MuseJazz.otf`, `MuseJazzText.otf`):
  Copyright (c) 2012-2015 Torsten Hämmerle & MuseScore contributors, with
  Reserved Font Name "MuseJazz".
- Campania (`Campania.otf`):
  Copyright (c) 2018-2020 Marc Sabatella, with Reserved Font Name "Campania".
- MScore Text (`MScoreText.ttf`):
  Copyright (c) 2014 Werner Schweer and Others, with Reserved Font Name
  "MScore Text".
- MScoreBC (`mscore-BC.ttf`) & MScoreTabulature (`mscoreTab.ttf`):
  Copyright (c) 2012-2015 Maurizio M. Gavioli.

Full SIL Open Font License 1.1 Text:
--------------------------------------------------------------------------------
{ofl_text}

================================================================================
4. EMBEDDED GPL-3.0+ WITH FONT EXCEPTION FONTS
================================================================================
The following fonts embedded in `MuseScoreStudio.wasm` / `mscore-cli.wasm` are
licensed under GNU GPL v3 (or later) WITH the FSF Font Exception (compatible
with MuseScore 4.x's `GPL-3.0-only` license):
- GNU FreeFont (`FreeSans.ttf`, `FreeSerif.ttf`, `FreeSerifBold.ttf`,
  `FreeSerifItalic.ttf`, `FreeSerifBoldItalic.ttf`):
  Copyright (C) 2002-2012 Free Software Foundation, Inc.
- MScore / Emmentaler (`mscore/mscore.ttf`):
  Copyright (C) 1997-2012 Han-Wen Nienhuys, Jan Nieuwenhuizen, et al. /
  2013-2020 Werner Schweer, Nicolas Froment, Maurizio M. Gavioli, et al.

FSF Font Exception:
  "As a special exception, if you create a document which uses this font, and
   embed this font or unaltered portions of this font into the document, this
   font does not by itself cause the resulting document to be covered by the
   GNU General Public License. This exception does not however invalidate any
   other reasons why the document might be covered by the GNU General Public
   License. If you modify this font, you may extend this exception to your
   version of the font, but you are not obligated to do so. If you do not wish
   to do so, delete this exception statement from your version."

================================================================================
5. SOUNDFONT (`sound/MS Basic.sf3` — Browser Interactive Build)
================================================================================
{ms_basic_license}

================================================================================
6. LINKED THIRD-PARTY LIBRARIES
================================================================================
- Qt 6.10.2 (`wasm_singlethread` static libraries):
  Copyright (C) The Qt Company Ltd. and other contributors.
  Used under GNU General Public License version 3 (`GPL-3.0`).
- FluidSynth 2.3.3 (`src/framework/audio/thirdparty/fluidsynth`, browser build):
  Copyright (C) 2003-2023 Peter Hanappe and others.
  Licensed under GNU LGPL v2.1 or later (`LGPL-2.1-or-later`).
- FreeType 2 (`src/framework/draw/thirdparty/freetype` & Qt bundled FreeType):
  Portions of this software are copyright (C) 1996-2024 The FreeType Project
  (www.freetype.org). All rights reserved. (FreeType License / GPLv2+).
- HarfBuzz 7.1.0 (Old MIT):
  Copyright (C) 2010-2023 Google, Inc., Behdad Esfahbod, Red Hat, Inc., et al.
- Xiph libogg & libvorbis (`BSD-3-Clause`, Emscripten ports, browser build):
  Copyright (c) 2002-2020 Xiph.org Foundation.
  Redistribution and use in source and binary forms, with or without
  modification, are permitted provided that the BSD-3-Clause conditions are met.
- libpng (libpng/zlib), zlib (Zlib), PCRE2 (BSD-3-Clause), libjpeg-turbo
  (BSD-3-Clause / IJG / Zlib) — Qt bundled static libraries.
- Emscripten 4.0.7 sysroot (`musl` MIT, LLVM `libc++`/`libc++abi`/`compiler-rt`
  Apache-2.0 WITH LLVM-exception).
"""

    (out_dir / "THIRD_PARTY_NOTICES.txt").write_text(notices, encoding="utf-8")
    print(f"Generated LICENSE.GPL, LICENSE.MIT, and THIRD_PARTY_NOTICES.txt in {out_dir}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
