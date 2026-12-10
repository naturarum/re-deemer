# RE-DEEMER for VCV Rack

The RE-DEEMER cassette tape echo as a 56 HP module for VCV Rack 2. It runs the
same engine as the desktop plug-in (`crates/te2-dsp`), bridged through the C
ABI in `crates/te2-capi`, and adds what a plug-in cannot have: the patch
points. Free, GPL-3.0-or-later.

- Downloads and the story: <https://naturarum.dev/re-deemer/>
- How to use it: [MANUAL.md](MANUAL.md)

## Install

Download the `.vcvplugin` for your platform from the
[latest release](https://github.com/naturarum/re-deemer/releases/latest) and
drop it into Rack's user plug-in folder (Rack menu: Help, Open user folder,
then `plugins-<platform>`). Restart Rack. The module is in the browser as
naturarum, RE-DEEMER.

## Build

The Rack SDK goes in `rack/Rack-SDK/` (per platform, from
<https://vcvrack.com/downloads/>; the folder is git-ignored). You also need a
Rust toolchain: the Makefile runs `cargo build -p te2-capi --release` first and
links the static library it produces.

```bash
cd rack
make RACK_DIR=Rack-SDK -j8      # plugin.dylib / .so / .dll
make RACK_DIR=Rack-SDK dist     # the .vcvplugin
make RACK_DIR=Rack-SDK install  # into the local Rack user folder
make RACK_DIR=Rack-SDK smoke    # offline engine check, no Rack needed
```

On Windows build under MSYS2 MinGW64 with
`CARGO_TARGET=x86_64-pc-windows-gnu`. The four release builds (mac arm64, mac
x64, Windows x64, Linux x64) come from `.github/workflows/rack.yml`.

## Working on it

- One file, `src/ReDeemer.cpp`: the module, its nanovg widgets (namespace
  `re`), the layout table (namespace `lay`) and the context menu.
- **Parameter, input, output and light enums are append-only.** Rack patches
  store values by index, so reordering breaks every saved patch.
- `crates/te2-capi/include/te2.h` is maintained by hand against the Rust side.
  If the parameter struct changes, bump `TE2_ABI_VERSION` on both sides; the
  module warns at load when they disagree.
- The panel SVG is generated: edit `dev/gen_panel.py`, never
  `res/ReDeemer.svg`. Rack draws SVG gradients as one flat colour and dashed
  strokes as solid, so the generator emits flat fills only.
- `dev/render.sh` builds, installs and takes a headless screenshot of the
  module (macOS, needs Rack installed).
- Defaults differ from the desktop plug-in on purpose, because a module runs
  all day: quality is Eco (2x) and tape aging is off.

## Licenses

- The module: GPL-3.0-or-later, see [LICENSE](LICENSE). The engine crates it
  links are ISC (see the repository root).
- Fonts in `res/fonts/`: Barlow and Barlow Condensed, SIL Open Font License,
  license files alongside.
- The panel screws are VCV's component-library graphics (CC BY-NC 4.0, © VCV),
  loaded from Rack itself.

VCV Rack is a trademark of VCV. This is an independent module, a tribute to a
cassette echo that was announced and never shipped; it is not affiliated with
the makers of that machine.
