#!/usr/bin/env python3
# Regenerate rack/res/ReDeemer.svg in full.
#
#   python3 rack/dev/gen_panel.py
#
# The panel is the PRINT GROUND PLANE: a full-bleed near-black faceplate with
# the static silkscreen structure — section rules, the cycle-section box, the
# jack-field plates, footer marks. Everything typographic (labels, wordmark,
# chips) is runtime text in SilkWidget; the cassette/VU are runtime widgets.
#
# Print discipline (the redesign contract):
#   - flat fills only — Rack's svgDraw flattens gradients to one stop
#   - no stroke-dasharray — Rack renders dashes solid; emit real segments
#   - rule weight >= 0.35mm (~1px at 1x zoom; thinner dies at browse scale)
#   - <text> never (nanosvg drops it)
import os

PANEL_W, PANEL_H = 284.48, 128.5
SVG = os.path.join(os.path.dirname(__file__), "..", "res", "ReDeemer.svg")

PANEL = "#121213"      # re::PANEL_BG
SILK = "#d8d4cc"       # re::INK — printed hairlines are silkscreen ink
PLATE = "#1a1a1c"      # jack plates: one step above the panel
PLATE_EDGE = "#2a2a2c"  # re::PANEL_EDGE

# [LAYOUT-SYNC] Mirrors `namespace lay` in src/ReDeemer.cpp (jack-field
# constants) — keep both in step when either moves.
# Plates carry >=1mm side margin around their jacks (the IN plate used to hug
# its jacks at 0.2mm — the "cramped bay" tell). Left/right ends keep a visible
# ~0.7mm channel to the bottom screws (x<10.16 and x>274.32 are screw
# territory; grazing the screw edge reads as a draft error at browse scale).
JACK_INSET_Y, JACK_INSET_H = 106.0, 22.0
JACK_INSETS = [(11.0, 20.0), (35, 69.0), (108.5, 50.0),
               (164.5, 40.5), (209, 40.5), (253.9, 19.7)]

# Horizontal section rules: (x0, x1, y). One rule fences the sequencer machine
# (faders / positions / cycle) off from the echo controls (knob rows A+B).
RULES = [
    (8.0, 276.5, 69.0),
]

# The cycle/clock tower gets a printed box (the classic "section outline").
# Centered at x=255 — the VU above and the RE-2 tag share that axis. Its two
# control rows are centered in it vertically (lay:: CYC_Y/CYC2_Y).
CYCLE_BOX = (232.0, 29.5, 46.0, 36.0)   # x, y, w, h


def rect(x, y, w, h, fill, rx=0.0, stroke=None, sw=0.0, opacity=None):
    s = f'  <rect x="{x:g}" y="{y:g}" width="{w:g}" height="{h:g}"'
    if rx:
        s += f' rx="{rx:g}"'
    s += f' fill="{fill}"'
    if stroke:
        s += f' stroke="{stroke}" stroke-width="{sw:g}"'
    if opacity is not None:
        s += f' opacity="{opacity:g}"'
    return s + '/>'


def hline(x0, x1, y, w, opacity):
    return (f'  <line x1="{x0:g}" y1="{y:g}" x2="{x1:g}" y2="{y:g}" '
            f'stroke="{SILK}" stroke-width="{w:g}" opacity="{opacity:g}"/>')


def panel():
    # Full-bleed: transparent SVG regions would show the rack rails behind.
    return [rect(0, 0, PANEL_W, PANEL_H, PANEL)]


def section_rules():
    return [hline(x0, x1, y, 0.35, 0.30) for (x0, x1, y) in RULES]


def cycle_box():
    x, y, w, h = CYCLE_BOX
    return [rect(x, y, w, h, "none", rx=2, stroke=SILK, sw=0.35, opacity=0.25)]


def jack_plates():
    return [rect(x, JACK_INSET_Y, w, JACK_INSET_H, PLATE, rx=2,
                 stroke=PLATE_EDGE, sw=0.3)
            for (x, w) in JACK_INSETS]


def flow_lines():
    # Reserved for the tape-path diagram / flow leaders (added with the brand
    # lockup so print and type compose together).
    return []


def footer_marks():
    # Short hairlines flanking the maker mark (runtime text, bottom center).
    return []


out = [
    '<?xml version="1.0" encoding="UTF-8"?>',
    '<!-- RE-DEEMER VCV panel: print ground plane. Full-bleed near-black',
    '     faceplate, section rules, cycle-section box, jack-field plates.',
    '     All text + cassette/VU are drawn at runtime by the module. -->',
    '<svg xmlns="http://www.w3.org/2000/svg" width="284.48mm" height="128.5mm" '
    'viewBox="0 0 284.48 128.5">',
]
out += panel()
out += section_rules()
out += cycle_box()
out += jack_plates()
out += flow_lines()
out += footer_marks()
out.append('</svg>')

open(SVG, "w").write("\n".join(out) + "\n")
print(f"wrote {os.path.normpath(SVG)} ({len(out)} elements)")
