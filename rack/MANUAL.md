# RE-DEEMER for VCV Rack: manual

A cassette tape echo as a physical model. The tape is a real moving medium
with fixed heads: TIME is the motor speed, so changing it repitches everything
already recorded. Feedback past 100% runs away and is held by tape saturation,
not by a limiter. Hover any control or jack in Rack for a one-line explanation;
this page is the longer version.

The controls are the desktop plug-in's. The main manual
([../MANUAL.md](../MANUAL.md)) covers the tape model, the sets and the cycle in
depth. This page covers what is specific to Rack.

## Levels

Rack's ±5 V lands in the tape's warm zone, not at its ceiling: a normal
modular signal echoes cleanly, and TAPE IN (up to 8x) is there when you want
to slam it. With DRY LVL at its default the dry path is unity.

Patch only **IN L** for mono; **IN R** is normalled to it. Polyphonic cables
are summed. With nothing on IN R and OUT R the module runs one channel and
uses about half the CPU.

## Patch points

All jacks are along the bottom, grouped by plate.

### Modulation row (each with an attenuverter above it)

Center is off, left of center inverts. ±5 V sweeps the knob's whole range.

| Jack | Controls |
| --- | --- |
| DRY | Dry level |
| DRV | Output drive |
| TPIN | Tape in (how hard the signal hits the tape) |
| MAMT | Mod amount |
| MSPD | Mod speed, 1 V/oct around the knob |
| ANM | Anomaly amount |
| SLIP | Slip clutch: the mechanism losing its grip, a wandering drag on the motor. Only the positive side does anything |

### Control

| Jack | Behaviour |
| --- | --- |
| MTR | Motor gate. With a cable patched, 5 V runs the motor and 0 V kills it: the pitch drags down to a stop and winds back up |
| TPLV | Tape (wet) level, 5 V = full range around the knob |
| RES | Resonance, 5 V = full range around the knob |
| V/OCT | Tape speed at 1 V/oct. +1 V doubles the speed and halves the delay. Record something, switch to PLAY, and play it like an oscillator |
| POS | 0 to 10 V selects position 1 to 8. Above 1 V it also holds the resonance gate |

### Triggers

| Jack | Behaviour |
| --- | --- |
| REC | Toggles between ECHO (recording) and PLAY |
| LOOP | Toggles LOOP (sound on sound) |
| TAP | Two triggers set the delay time, between 60 ms and 1.5 s |
| CLK | Steps the cycle. While patched it replaces the internal CYCLE rate |

### Outputs

| Jack | Signal |
| --- | --- |
| WHT, GRY, BLK | Each fader set's current value as ±5 V, drift included. They run whether or not the set is switched ON, so the fader matrix is a three-channel sequencer for the rest of the patch |
| EOC | A 1 ms trigger at the cycle's last step, where the anomaly fires |
| OUT L, R | The mix, after output drive and OUT level |

## The machine room (right-click)

- **Tape wear** shows how worn the cassette is.
- **Tape stock**: fourteen cassettes in three grades. Stock sets hiss, headroom
  and how fast the tape wears. Choosing one also sets the I / II / IV switch to
  the tape's own type; set it wrong on purpose for a mis-biased deck.
- **Tape aging**: Off (default), On, or Frozen. A module runs for as long as
  Rack is open, so aging is off until you ask for it. Wear is saved in the patch.
- **Quality**: Eco 2x (default), Standard 4x, Ultra 8x oversampling of the tape
  magnetics. Eco is hard to tell from Standard at 48 kHz and costs half.
- **New cassette** wipes the tape and its wear.

## Things to try

- **Filter keyboard.** RES to full, GATE on. The 1 to 8 buttons (or POS CV)
  play the self-oscillating filter through the echo; a set routed to LPF tunes
  each position.
- **Cassette synthesizer.** Record in ECHO, switch to PLAY, sequence V/OCT.
- **Clocked hiccups.** Patch a clock to CLK, set the anomaly polarity, and take
  EOC to reset something else.
- **Sequencer out.** With all three sets OFF the faders do nothing to the echo
  and WHT / GRY / BLK become three lanes of stepped or gliding CV.
- **Motor as a gate.** A slow square wave into MTR stops and restarts the tape
  in time.
