# QUADRANT2

A Max for Live multi-effects device by **Transistor Labs**: an emulation of the Alesis
QuadraVerb 2 running its own firmware. Free. Not affiliated with or endorsed by Alesis.

[ticcoross.gumroad.com](https://ticcoross.gumroad.com/) · ticcoross@gmail.com

## ROMs

It needs two files, which are **not included and can't be provided**:

| File | Size | SHA1 |
|---|---|---|
| `qv2_v201e.bin`, firmware 2.01 | 128 KB | `daaca3559326aef5af1a0982e35d7c918ec23de2` |
| `hd44780_a00.bin`, the display's characters | 4 KB | `65cf075a988cdcbb316b9afdd0529b374a1a65ec` |

The device asks for them once and keeps a copy in `~/Library/Application Support/Transistor
Labs/QUADRANT2` (macOS) or `%APPDATA%\Transistor Labs\QUADRANT2` (Windows).

## Building

```sh
git clone --recursive https://github.com/Spunkmeyer77/QUADRANT2.git && cd QUADRANT2
cmake -S . -B build && cmake --build build --config Release   # externals/quadrant2~
python3 tools/make_device.py                                  # device/QUADRANT2.amxd
```

Tests, on any platform: `cmake -S . -B build-tests -DQUAD_TESTS=ON && cmake --build build-tests &&
./build-tests/engine_test`. Give `engine_test` a folder with the ROMs to test the real firmware too.

| Path | What |
|---|---|
| `engine/` | ROM files, start-up, panel input, program selection, saved state, preset library (plain C++) |
| `tools/` | Generators for the device, the logo and the PDFs; panel preview |
| `source/quadrant2~/` | The Max external |
| `device/` | The panel script and the generated `.amxd` |
| `third_party/lemus/` | The emulation (one small change, see its README) |

## Licence and credits

GNU AGPL v3 (`LICENSE`). The emulation is [Lemus](https://github.com/lemus-dev/lemus)'s
al-fx-quad2, AGPL-3.0; its 80C31 is a port of MAME's mcs51 core, BSD-3-Clause (Steve Ellenoff,
Manuel Abadia, Couriersud). Product names are trademarks of their owners.
