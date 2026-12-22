#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Stage standalone unbundled GPL-3.0+w/Font-Exception .ttf files (mere aggregation)
and generate LICENSE.GPL, LICENSE.MIT, and THIRD_PARTY_NOTICES.txt in OUT_DIR.
"""

from __future__ import annotations

import shutil
import sys
from pathlib import Path

AGGREGATED_GPL3_FONTS = [
    ("fonts/FreeSans.ttf", "fonts/FreeSans.ttf"),
    ("fonts/FreeSerif.ttf", "fonts/FreeSerif.ttf"),
    ("fonts/FreeSerifBold.ttf", "fonts/FreeSerifBold.ttf"),
    ("fonts/FreeSerifItalic.ttf", "fonts/FreeSerifItalic.ttf"),
    ("fonts/FreeSerifBoldItalic.ttf", "fonts/FreeSerifBoldItalic.ttf"),
    ("fonts/mscore/mscore.ttf", "fonts/mscore/mscore.ttf"),
]

FONT_EXCEPTION_NOTICE = """\
STANDALONE AGGREGATED FONT FILES (MERE AGGREGATION)
===================================================

The font files in this `fonts/` directory:
  - FreeSans.ttf, FreeSerif.ttf, FreeSerifBold.ttf, FreeSerifItalic.ttf,
    FreeSerifBoldItalic.ttf (GNU FreeFont, Copyright (c) 2002-2012 Free Software
    Foundation, Inc.)
  - mscore/mscore.ttf ("Emmentaler" / MScore notation font, Copyright (c)
    1997-2012 Han-Wen Nienhuys, Jan Nieuwenhuizen, et al. / 2013-2020 Werner
    Schweer, Nicolas Froment, Maurizio M. Gavioli, et al.)

are distributed as separate, unmodified font data files alongside the MuseScore
3.6.2 WebAssembly binaries ("mere aggregation" on a storage or distribution
medium under GPL-2.0 Section 2 and GPL-3.0 Section 5). They are NOT compiled or
statically linked into `mscore.wasm` or `mscore-cli.wasm`.

Each of these font files is licensed under the GNU General Public License
version 3 (or at your option any later version) WITH the FSF Font Exception:

  "As a special exception, if you create a document which uses this font, and
   embed this font or unaltered portions of this font into the document, this
   font does not by itself cause the resulting document to be covered by the
   GNU General Public License. This exception does not however invalidate any
   other reasons why the document might be covered by the GNU General Public
   License. If you modify this font, you may extend this exception to your
   version of the font, but you are not obligated to do so. If you do not wish
   to do so, delete this exception statement from your version."

Full GPL-3.0 license text is available at https://www.gnu.org/licenses/gpl-3.0.txt
and in the accompanying source archive (`fonts/edwin/COPYING.txt` / Debian
`/usr/share/common-licenses/GPL-3`).
"""


def main() -> int:
    if len(sys.argv) != 4:
        print(f"Usage: {sys.argv[0]} <musescore_src_dir> <wasm_pkg_dir> <out_dir>", file=sys.stderr)
        return 1

    src_dir = Path(sys.argv[1]).resolve()
    pkg_dir = Path(sys.argv[2]).resolve()
    out_dir = Path(sys.argv[3]).resolve()
    out_dir.mkdir(parents=True, exist_ok=True)

    # 1. Stage standalone aggregated font files into out/fonts/
    for rel_src, rel_dst in AGGREGATED_GPL3_FONTS:
        s = src_dir / rel_src
        d = out_dir / rel_dst
        if not s.is_file():
            raise FileNotFoundError(f"Missing expected upstream font file: {s}")
        d.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(s, d)

    (out_dir / "fonts" / "COPYING.FONT-EXCEPTION.txt").write_text(FONT_EXCEPTION_NOTICE, encoding="utf-8")

    # 2. Copy primary GPL-2.0 and MIT license texts
    shutil.copy2(src_dir / "LICENSE.GPL", out_dir / "LICENSE.GPL")
    shutil.copy2(pkg_dir / "LICENSE.MIT", out_dir / "LICENSE.MIT")

    # 3. Read canonical SIL OFL-1.1 text and SoundFont MIT license text from upstream tree
    ofl_text = (src_dir / "fonts" / "leland" / "LICENSE.txt").read_text(encoding="utf-8").strip()
    raw_sf3 = (src_dir / "share" / "sound" / "FluidR3Mono_License.md").read_bytes()
    try:
        sf3_license = raw_sf3.decode("utf-8").strip()
    except UnicodeDecodeError:
        sf3_license = raw_sf3.decode("latin-1").strip()

    notices = f"""\
================================================================================
THIRD-PARTY & COMPONENT LICENSE NOTICES — MUSESCORE 3.6.2 WEBASSEMBLY BUILD
================================================================================

1. COMBINED WEBASSEMBLY BINARIES (`mscore.wasm`, `mscore-cli.wasm`, `*.data`)
--------------------------------------------------------------------------------
- MuseScore 3.6.2 (`v3.6.2`, commit `3543170`) and derivative patches
  (`patches/01..03`):
  Copyright (C) 2002-2021 Werner Schweer and Others / MuseScore BVBA.
  Licensed under the GNU General Public License version 2 only (`GPL-2.0-only`).
  See `LICENSE.GPL` for full terms and warranty disclaimer.
- Complete Corresponding Source (CCS):
  Includes MuseScore 3.6.2 (`v3.6.2`), `qtbase` 5.15.15+dfsg and `qtsvg` 5.15.15
  (with `src/plugins/platforms/wasm` removed, elected under `GPL-2.0`), Xiph
  `libogg` / `libvorbis`, Emscripten runtime sysroot libraries, and the
  `musescore-3.6.2-wasm` build scripts and patches.

2. NET-NEW STANDALONE COMPONENTS (`MIT` LICENSE)
--------------------------------------------------------------------------------
The following original standalone components authored for this port are licensed
under the MIT License (see `LICENSE.MIT`):
  - `qcanvas2d/` (Clean-room HTML5 Canvas 2D Qt5 QPA plugin)
  - `cli/mscore-cli` (Headless Node.js CLI wrapper)
  - `web/index.html` (Browser host UI)
  - `audio/drivers/wasmaudio.{{h,cpp}}` & `mscore/wasm_bridge.cpp`
  - `build.sh`, `notices/generate_notices.py`, `verify/*.cjs`
When compiled and linked into `mscore.wasm` or `mscore-cli.wasm`, the resulting
combined executable is distributed under `GPL-2.0-only`.

================================================================================
3. EMBEDDED SIL OPEN FONT LICENSE 1.1 (`OFL-1.1`) FONTS
================================================================================
The following fonts embedded in `mscore.wasm` / `mscore-cli.wasm` are licensed
under the SIL Open Font License, Version 1.1 (reproduced in full below per
OFL-1.1 Condition 2):

- Leland & Leland Text (`Leland.otf`, `LelandText.otf`):
  Copyright (c) 2020-2021 MuseScore BVBA (Martin Keary, Simon Smith) and
  Steinberg Media Technologies GmbH, with Reserved Font Name "Leland".
- Edwin (`Edwin-Roman.otf`, `Edwin-Bold.otf`, `Edwin-Italic.otf`, `Edwin-BdIta.otf`):
  Version 0.51 — Copyright (c) 2020 MuseScore BVBA (Martin Keary, Simon Smith)
  and New Century Schoolbook URW++ contributors, licensed under SIL OFL 1.1
  (note: upstream `fonts/edwin/` directory also contains historical v0.50 text
  files referencing AGPL-3.0; the distributed v0.51 `.otf` binaries carry and
  are distributed under SIL OFL 1.1 per `fonts/edwin/README.md` and `LICENSE.txt`).
- Bravura & Bravura Text (`Bravura.otf`, `BravuraText.otf`):
  Copyright (c) 2013-2020 Steinberg Media Technologies GmbH, with Reserved Font
  Name "Bravura".
- Petaluma, Petaluma Text & Petaluma Script (`Petaluma*.otf`):
  Copyright (c) 2018-2020 Steinberg Media Technologies GmbH, with Reserved Font
  Name "Petaluma".
- Gootville & Gootville Text (`Gootville.otf`, `GootvilleText.otf`):
  Copyright (c) Grzegorz Pruchniakowski (Gootector), based on Gonville by Simon
  Tatham and SMuFL/Bravura templates by Daniel Spreadbury (Steinberg). Licensed
  under the SIL Open Font License, Version 1.1.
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
4. STANDALONE AGGREGATED FONTS (`fonts/*.ttf`)
================================================================================
{FONT_EXCEPTION_NOTICE.strip()}

================================================================================
5. SOUNDFONT (`sound/MuseScore_General.sf3` — FluidR3Mono_GM.sf3, MIT License)
================================================================================
{sf3_license}

================================================================================
6. LINKED THIRD-PARTY LIBRARIES (`GPL-2` / `LGPL` / `BSD` / `MIT` / `FTL`)
================================================================================
- Qt 5.15.15 (`qtbase` 5.15.15+dfsg, `qtsvg` 5.15.15):
  Copyright (C) 2020 The Qt Company Ltd. and other contributors.
  Used under GNU General Public License version 2 (`GPL-2.0`).
- FreeType 2 (`qtbase/src/3rdparty/freetype`):
  Portions of this software are copyright (C) 1996-2020 The FreeType Project
  (www.freetype.org). All rights reserved. (Used under FreeType License / GPLv2).
- HarfBuzz (`qtbase/src/3rdparty/harfbuzz-ng`, Old MIT):
  Copyright (C) 2010-2020 Google, Inc., Behdad Esfahbod, Red Hat, Inc., et al.
- libjpeg-turbo (`qtbase/src/3rdparty/libjpeg`, BSD-3-Clause / IJG / Zlib):
  This software is based in part on the work of the Independent JPEG Group.
  Copyright (C) 2009-2020 D. R. Commander, 1991-2016 Thomas G. Lane, Guido Vollbeding.
- libpng (`qtbase/src/3rdparty/libpng`, libpng/zlib) & zlib (`Zlib`):
  Copyright (C) 1995-2019 Jean-loup Gailly, Mark Adler, Glenn Randers-Pehrson, et al.
- PCRE2 (`qtbase/src/3rdparty/pcre2`, BSD-3-Clause):
  Copyright (c) 1997-2020 University of Cambridge, Philip Hazel, Zoltan Herczeg.
- Xiph libogg & libvorbis (`BSD-3-Clause`):
  Copyright (c) 2002-2020 Xiph.org Foundation.
  Redistribution and use in source and binary forms, with or without modification,
  are permitted provided that the BSD-3-Clause conditions (retention of copyright
  notice, conditions, and disclaimer) are met.
- dtl — Diff Template Library (`thirdparty/dtl`, BSD-3-Clause):
  Copyright (c) 2015 Tatsuhiko Kubo <cubicdaiya@gmail.com>. All rights reserved.
- QtSingleApplication (`thirdparty/singleapp`, BSD-3-Clause):
  Copyright (C) 2013 Digia Plc and/or its subsidiary(-ies).
- IntervalTree (`thirdparty/intervaltree`, MIT):
  Copyright (c) 2011 Erik Garrison.
- Fluid Lite / FluidSynth derivative (`audio/midi/fluid`, LGPL-2.0+) &
  Zita-Reverb (`effects/zita1`, GPL-2.0+, Copyright (C) 2003-2010 Fons Adriaensen) &
  BeatRoot (`importexport/beatroot`, GPL-2.0) & rtf2html (`LGPL-2.1+`).
- Emscripten sysroot (`musl` MIT, LLVM `libc++`/`libc++abi`/`compiler-rt`
  Apache-2.0 WITH LLVM-exception).
"""

    (out_dir / "THIRD_PARTY_NOTICES.txt").write_text(notices, encoding="utf-8")
    print(f"Staged 6 standalone fonts + LICENSE.GPL + LICENSE.MIT + THIRD_PARTY_NOTICES.txt into {out_dir}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
