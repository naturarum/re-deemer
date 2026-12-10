//! The RE-DEEMER panel: a vector tribute to the Space Case TE-2 faceplate.
//! Dark walnut frame, black panel, cassette window with a live transport,
//! VU, the 21-fader position matrix, and every control bound to its
//! parameter — with hover help on all of them.

mod cassette;
mod theme;
mod vu;
mod widgets;

use crate::params::Te2Params;
use crate::UiShared;
use egui::{pos2, vec2, Align2, Color32, FontId, Rect, Sense, Stroke, StrokeKind};
use nice_plug::prelude::Editor;
use nice_plug_egui::{create_egui_editor, EguiSettings};
use std::sync::atomic::Ordering;
use std::sync::Arc;

/// The fixed logical canvas everything is drawn in; the panel renders at this
/// native size (interface scaling was removed — see `draw_panel`).
const CANVAS: egui::Vec2 = egui::Vec2::new(1080.0, 560.0);

/// Which tab the SETUP overlay shows.
#[derive(Clone, Copy, PartialEq)]
enum OverlayTab {
    Machine,
    Presets,
}

struct EditorState {
    /// Reel/capstan rotation, integrated from the live motor speed and the
    /// current pack radii (the engine supplies footage; the radii follow).
    anim: cassette::ReelAnim,
    /// The overlay (TAPE & MACHINE + PRESETS tabs), opened from RE-2 / SETUP.
    settings_open: bool,
    /// Which tab is showing; remembered across opens.
    overlay_tab: OverlayTab,
    /// Cached user presets, refreshed when the browser opens and after save/delete.
    user_presets: Vec<crate::presets::UserPreset>,
    /// Save-name text buffer for the browser.
    save_name: String,
    /// Last-loaded preset name, shown on the faceplate readout (best-effort —
    /// not invalidated when the user then turns a knob).
    current_label: Option<String>,
    /// User preset whose ✕ was pressed once; a second press deletes it.
    confirm_delete: Option<String>,
    /// The last SAVE couldn't write its file (shown in the list area).
    save_error: bool,
    /// 0..1 fade-in of the active overlay tab's body; reset to 0 on a tab switch
    /// so the new tab eases in instead of flashing.
    tab_fade: f32,
    /// Seconds this editor session has been painting. The update check is
    /// deferred until this passes a threshold, so host scans / validators that
    /// create-and-destroy the editor without a sustained frame loop never spawn
    /// the network thread (a live DLL thread hard-hangs plugin unload on Windows).
    open_secs: f32,
}

pub fn create(params: Arc<Te2Params>, shared: Arc<UiShared>) -> Option<Box<dyn Editor>> {
    create_egui_editor(
        params.editor_state.clone(),
        EditorState {
            anim: cassette::ReelAnim::default(),
            settings_open: false,
            overlay_tab: OverlayTab::Machine,
            user_presets: crate::presets::list_user(),
            save_name: String::new(),
            current_label: None,
            confirm_delete: None,
            save_error: false,
            tab_fade: 1.0,
            open_secs: 0.0,
        },
        EguiSettings::default(),
        |_ctx, _queue, _state| {},
        move |ui, setter, _queue, state| {
            // The reels never stop turning.
            ui.ctx().request_repaint();
            // Defer the update check until the editor has genuinely been open a
            // moment. Host scans / validators create-and-destroy the editor
            // without a sustained frame loop, so they never reach this — and a
            // plugin must never leave a network thread live at unload (it
            // hard-hangs the loader on Windows).
            if state.open_secs <= 2.0 {
                state.open_secs += ui.input(|i| i.stable_dt).min(0.1);
                if state.open_secs > 2.0 {
                    crate::update::spawn_once(shared.clone());
                }
            }
            draw_panel(ui, setter, &params, &shared, state);
        },
    )
}

/// A red "new version available" glow dot that slowly pulses on and off. Used
/// as the faceplate nudge and beside the SETUP-overlay message.
fn update_dot(painter: &egui::Painter, center: egui::Pos2, time: f64) {
    let pulse = (0.5 + 0.5 * (time * 2.0).sin()) as f32;
    painter.circle_filled(
        center,
        5.5 + 2.0 * pulse,
        theme::LED_RED.gamma_multiply(0.15 + 0.20 * pulse),
    );
    painter.circle_filled(center, 3.0, theme::LED_RED.gamma_multiply(0.70 + 0.30 * pulse));
}

/// Render one frame of the panel for offline snapshots (dev tooling).
pub fn draw_for_snapshot(
    ui: &mut egui::Ui,
    setter: &nice_plug::prelude::ParamSetter,
    params: &Te2Params,
    shared: &UiShared,
    reel_angle: f32,
    settings_open: bool,
    presets_open: bool,
) {
    let mut state = EditorState {
        anim: cassette::ReelAnim {
            angle_l: reel_angle,
            angle_r: reel_angle * 1.3 + 1.7,
            angle_cap: reel_angle * 9.6,
        },
        settings_open: settings_open || presets_open,
        overlay_tab: if presets_open {
            OverlayTab::Presets
        } else {
            OverlayTab::Machine
        },
        user_presets: crate::presets::list_user(),
        save_name: String::new(),
        current_label: None,
            confirm_delete: None,
            save_error: false,
        tab_fade: 1.0,
        open_secs: 0.0,
    };
    draw_panel(ui, setter, params, shared, &mut state);
}

/// The panel renders at its fixed native 1080x560 size. Interface scaling was
/// removed: under macOS host window-resize it desynced the NSView frame the
/// flipped view uses for pointer hit-testing, so clicks landed in the wrong
/// place at any non-1.0 scale (render stayed correct, which made it a trap).
/// Resizable UI can return later via a windowing-stack upgrade. See git log.
fn draw_panel(
    ui: &mut egui::Ui,
    setter: &nice_plug::prelude::ParamSetter,
    params: &Te2Params,
    shared: &UiShared,
    state: &mut EditorState,
) {
    // Recover sessions saved while the (removed) scaling feature was active:
    // snap an oversized window back to the native canvas so it stays usable.
    let native = (CANVAS.x as u32, CANVAS.y as u32);
    if params.editor_state.size() != native {
        params.editor_state.set_requested_size(native);
    }

    let ctx = ui.ctx().clone();
    egui::Area::new(egui::Id::new("te2-panel"))
        .order(egui::Order::Middle)
        .fixed_pos(pos2(0.0, 0.0))
        .show(&ctx, |ui| {
            ui.set_clip_rect(Rect::from_min_size(pos2(0.0, 0.0), CANVAS));
            draw_panel_inner(ui, setter, params, shared, state);
        });
}

fn draw_panel_inner(
    ui: &mut egui::Ui,
    setter: &nice_plug::prelude::ParamSetter,
    params: &Te2Params,
    shared: &UiShared,
    state: &mut EditorState,
) {
    let dt = ui.input(|i| i.stable_dt).min(0.1);
    let speed = shared.speed.load(Ordering::Relaxed);
    let footage = shared.footage.load(Ordering::Relaxed);

    let full = Rect::from_min_size(pos2(0.0, 0.0), CANVAS);
    ui.allocate_rect(full, Sense::hover());
    let painter = ui.painter().clone();

    // Wood frame + faceplate. The grain is a handful of deterministic
    // streaks on the visible border strips — texture without textures.
    painter.rect_filled(full, 0.0, theme::WOOD);
    let fract = |x: f32| x - x.floor();
    for i in 0..34u32 {
        let t = fract(i as f32 * 0.6180340);
        let (color, alpha) = if i % 3 == 0 {
            (theme::WOOD_GRAIN_LIGHT, 90)
        } else {
            (theme::WOOD_GRAIN_DARK, 110)
        };
        let c = color.gamma_multiply(alpha as f32 / 255.0);
        let w = 0.7 + 1.1 * fract(t * 7.13);
        // Horizontal grain across the top and bottom rails…
        let y_top = full.top() + 1.5 + t * 13.0;
        let y_bot = full.bottom() - 1.5 - fract(t * 3.7) * 13.0;
        let x0 = full.left() + fract(t * 11.3) * 140.0;
        let x1 = full.right() - fract(t * 5.9) * 140.0;
        painter.line_segment([pos2(x0, y_top), pos2(x1, y_top)], Stroke::new(w, c));
        painter.line_segment([pos2(x0, y_bot), pos2(x1, y_bot)], Stroke::new(w, c));
        // …and vertical grain down the side cheeks.
        if i < 14 {
            let x_l = full.left() + 1.5 + t * 13.0;
            let x_r = full.right() - 1.5 - fract(t * 3.7) * 13.0;
            let y0 = full.top() + fract(t * 9.1) * 90.0;
            let y1 = full.bottom() - fract(t * 4.3) * 90.0;
            painter.line_segment([pos2(x_l, y0), pos2(x_l, y1)], Stroke::new(w, c));
            painter.line_segment([pos2(x_r, y0), pos2(x_r, y1)], Stroke::new(w, c));
        }
    }
    painter.rect_stroke(
        full.shrink(1.0),
        2.0,
        Stroke::new(2.0, theme::WOOD_EDGE),
        StrokeKind::Inside,
    );
    let panel = full.shrink(16.0);
    painter.rect_filled(panel, 4.0, theme::PANEL);
    painter.rect_stroke(
        panel,
        4.0,
        Stroke::new(1.5, theme::PANEL_EDGE),
        StrokeKind::Inside,
    );

    // Wordmarks. The RE-2 logo doubles as the settings latch. Logo, VU and
    // SETUP share one centerline (x = 993).
    painter.text(
        pos2(993.0, 36.0),
        Align2::CENTER_CENTER,
        "RE-2",
        FontId::monospace(22.0),
        theme::INK,
    );
    let logo = ui.allocate_rect(
        Rect::from_center_size(pos2(993.0, 36.0), vec2(76.0, 26.0)),
        Sense::click(),
    );
    if logo.clicked() {
        state.settings_open = !state.settings_open;
        if state.settings_open {
            state.user_presets = crate::presets::list_user();
        }
    }
    logo.on_hover_text("Tape stock, aging, presets — machine setup.");
    painter.text(
        pos2(224.0, 404.0),
        Align2::CENTER_CENTER,
        "RE-DEEMER",
        FontId::monospace(28.0),
        theme::INK,
    );

    // Cassette window + VU, driven by the audio thread.
    let stock_profile = params.tape_stock.value().to_dsp().profile();
    let wear_eff = if params.aging_on.value() {
        params.tape_age.load(Ordering::Relaxed)
    } else {
        0.0
    };
    cassette::draw(
        ui,
        Rect::from_min_max(pos2(36.0, 32.0), pos2(412.0, 272.0)),
        &mut state.anim,
        dt,
        speed,
        footage,
        stock_profile.label,
        wear_eff,
    );
    vu::draw(
        ui,
        Rect::from_min_max(pos2(945.0, 59.0), pos2(1041.0, 121.0)),
        shared.vu.load(Ordering::Relaxed),
    );

    let position = shared.position.load(Ordering::Relaxed);

    // --- 1-8 position buttons (click = select, hold = RES gate) ---
    // Centered on the cassette's axis (x = 224), like the transport below.
    let mut any_held = false;
    for i in 0..8u8 {
        let cx = 77.0 + i as f32 * 42.0;
        let center = pos2(cx, 324.0);
        widgets::led(ui, pos2(cx, 298.0), position == i + 1, theme::LED_RED);
        let rect = Rect::from_center_size(center, vec2(28.0, 28.0));
        let response = ui.allocate_rect(rect, Sense::click_and_drag());
        if response.drag_started() || response.clicked() {
            setter.begin_set_parameter(&params.position);
            setter.set_parameter(&params.position, (i + 1) as i32);
            setter.end_set_parameter(&params.position);
        }
        any_held |= response.is_pointer_button_down_on();
        response.on_hover_text(
            "Select position. Position 1 is the panel itself; 2-8 are the fader columns. \
             Hold to gate the RES filter synth (with GATE on).",
        );
        let p = ui.painter();
        p.circle_filled(center, 13.0, theme::KNOB_BODY);
        p.circle_stroke(center, 13.0, Stroke::new(1.2, theme::KNOB_EDGE));
        p.text(
            pos2(cx, 324.0 + 24.0),
            Align2::CENTER_CENTER,
            format!("{}", i + 1),
            FontId::monospace(9.0),
            theme::INK,
        );
    }
    shared.ui_gate.store(any_held, Ordering::Relaxed);

    // --- Transport row: spans exactly the cassette window's width ---
    let ty = 474.0;
    let bsize = vec2(52.0, 32.0);
    let bx = |i: f32| pos2(62.0 + i * 54.0, ty);
    let transport = params.transport_mode.value();

    let stop_on = params.stop.value();
    let r = widgets::action_button(
        ui,
        Rect::from_center_size(bx(0.0), bsize),
        "STP/EJ",
        stop_on,
        None,
        "Stop the tape. Double-click: eject — wipes the tape and resets, \
         like dropping in a fresh cassette.",
    );
    if r.double_clicked() {
        shared.eject.store(true, Ordering::Relaxed);
    } else if r.clicked() {
        setter.begin_set_parameter(&params.stop);
        setter.set_parameter(&params.stop, !stop_on);
        setter.end_set_parameter(&params.stop);
    }

    use crate::params::TransportMode;
    for (i, (mode, text, accent, help)) in [
        (
            TransportMode::Echo,
            "ECHO",
            Some(theme::LED_RED),
            "Normal mode: record + echo, erase head active.",
        ),
        (
            TransportMode::Play,
            "PLAY",
            Some(theme::LED_GREEN),
            "Playback manipulation only — nothing new is recorded. \
             TIME repitches what's on the tape (cassette synthesizer).",
        ),
        (
            TransportMode::Loop,
            "LOOP",
            Some(theme::LED_YELLOW),
            "Erase head lifted: sound-on-sound layering on a finite loop. \
             Old layers slowly compost under new ones.",
        ),
    ]
    .into_iter()
    .enumerate()
    {
        let r = widgets::action_button(
            ui,
            Rect::from_center_size(bx(1.0 + i as f32), bsize),
            text,
            transport == mode,
            accent,
            help,
        );
        if r.clicked() {
            setter.begin_set_parameter(&params.transport_mode);
            setter.set_parameter(&params.transport_mode, mode);
            setter.end_set_parameter(&params.transport_mode);
        }
    }

    // RW / FF: momentary wind while held.
    use crate::params::WindMode;
    for (i, (mode, text, help)) in [
        (
            WindMode::Rewind,
            "RW",
            "Hold: fast reverse playback (~12x, in PLAY mode) — the spools \
             wind back and everything on tape screams past backwards.",
        ),
        (
            WindMode::FastForward,
            "FF",
            "Hold: fast-wind playback (~12x, in PLAY mode) — a real deck \
             winds a side in a couple of minutes, and so does this one.",
        ),
    ]
    .into_iter()
    .enumerate()
    {
        let rect = Rect::from_center_size(bx(4.0 + i as f32), bsize);
        let response = ui.allocate_rect(rect, Sense::drag());
        if response.drag_started() {
            setter.begin_set_parameter(&params.wind);
            setter.set_parameter(&params.wind, mode);
        }
        if response.drag_stopped() {
            setter.set_parameter(&params.wind, WindMode::Off);
            setter.end_set_parameter(&params.wind);
        }
        let on = params.wind.value() == mode;
        // Same chrome as the rest of the transport row; like STP/EJ it carries no
        // idle indicator and just lights its body while held (it's momentary).
        widgets::draw_button(ui, rect, text, on, None);
        response.on_hover_text(help);
    }

    widgets::toggle_button(
        ui,
        setter,
        &params.pause,
        Rect::from_center_size(bx(6.0), bsize),
        "PAUSE",
        Some(theme::LED_YELLOW),
        "Mechanical pause: tape stops fast, speed setting retained.",
    );

    // --- Top knob row. The whole cycle group lives together at the right
    // end: 1-8 length, DIV, CYCLE, with SYNC and CYC directly beneath.
    // With SYNC on the rate comes from the host tempo via DIV, so CYCLE
    // dims; free-running, DIV dims instead.
    let ky = 66.0;
    let synced = params.rate_sync.value();
    widgets::knob(
        ui,
        setter,
        &params.loop_len,
        pos2(452.0, ky),
        17.0,
        "LOOP",
        "Loop length for LOOP mode, in seconds of tape footage. \
         SYNC snaps it to whole beats.",
    );
    widgets::knob_capped(
        ui,
        setter,
        &params.white_drift,
        pos2(580.0, ky),
        17.0,
        "W",
        Some(theme::CAP_WHITE),
        false,
        "Glide time between positions for the White set (0-14 s).",
    );
    widgets::knob_capped(
        ui,
        setter,
        &params.gray_drift,
        pos2(644.0, ky),
        17.0,
        "G",
        Some(theme::CAP_GRAY),
        false,
        "Glide time between positions for the Gray set (0-14 s).",
    );
    widgets::knob_capped(
        ui,
        setter,
        &params.black_drift,
        pos2(708.0, ky),
        17.0,
        "B",
        Some(theme::CAP_BLACK),
        false,
        "Glide time between positions for the Black set (0-14 s).",
    );
    // One DRIFT header over the W/G/B trio (per-set glide), so the three knobs
    // read as one labelled group instead of three identical "DRIFT"s.
    widgets::label(ui, pos2(644.0, 34.0), "DRIFT", 9.0, theme::INK_DIM);
    widgets::rotary_selector(
        ui,
        setter,
        &params.cycle_len,
        pos2(772.0, ky),
        18.0,
        8,
        "1-8",
        "How many positions the cycle rotates through. The Anomaly fires \
         on the final step.",
    );
    widgets::knob_capped(
        ui,
        setter,
        &params.rate_div,
        pos2(836.0, ky),
        17.0,
        "DIV",
        None,
        !synced,
        "Cycle rate as a host-tempo division, 1/1 down to 1/32 — active \
         when SYNC is on.",
    );
    widgets::knob_capped(
        ui,
        setter,
        &params.cycle_rate,
        pos2(900.0, ky),
        17.0,
        "CYCLE",
        None,
        synced,
        "Free-running cycle speed: 8 seconds per step up to 4,000 steps per \
         second — audio-rate stepping turns the faders into a waveform. \
         With SYNC on, the rate is the host tempo divided by DIV instead.",
    );

    let small = vec2(34.0, 16.0);
    widgets::toggle_button(
        ui,
        setter,
        &params.loop_sync,
        Rect::from_center_size(pos2(452.0, 112.0), small),
        "SYNC",
        Some(theme::LED_RED),
        "Snap the loop length to whole beats of the host tempo.",
    );
    widgets::toggle_button(
        ui,
        setter,
        &params.rate_sync,
        Rect::from_center_size(pos2(836.0, 112.0), small),
        "SYNC",
        Some(theme::LED_RED),
        "Lock the cycle to the host clock: rate = tempo divided by DIV, \
         steps phase-locked to the playhead while the transport rolls.",
    );
    widgets::toggle_button(
        ui,
        setter,
        &params.cycle_run,
        Rect::from_center_size(pos2(900.0, 112.0), small),
        "CYC",
        Some(theme::LED_RED),
        "Run the cycle: rotate through positions 1 to the 1-8 limit.",
    );

    // --- Set selectors + cycle length ---
    let sy = 158.0;
    widgets::switch3(
        ui,
        setter,
        &params.white_sel,
        pos2(470.0, sy),
        ["TM", "RS", "MS"],
        Some(theme::CAP_WHITE),
        "What the White faders control: TiMe, ReSonance, or Mod Speed.",
    );
    widgets::toggle_button(
        ui,
        setter,
        &params.white_on,
        Rect::from_center_size(pos2(532.0, sy), vec2(26.0, 16.0)),
        "ON",
        Some(theme::LED_RED),
        "Engage the White set: its faders take over the selected control \
         on positions 2-8.",
    );
    widgets::switch3(
        ui,
        setter,
        &params.gray_sel,
        pos2(610.0, sy),
        ["FB", "MA", "LP"],
        Some(theme::CAP_GRAY),
        "What the Gray faders control: FeedBack, Mod Amount, or LPF.",
    );
    widgets::toggle_button(
        ui,
        setter,
        &params.gray_on,
        Rect::from_center_size(pos2(672.0, sy), vec2(26.0, 16.0)),
        "ON",
        Some(theme::LED_RED),
        "Engage the Gray set: its faders take over the selected control \
         on positions 2-8.",
    );
    widgets::switch3(
        ui,
        setter,
        &params.black_sel,
        pos2(750.0, sy),
        ["TP", "DL", "HP"],
        Some(theme::CAP_BLACK),
        "What the Black faders control: TaPe level, Dry Level, or HPF.",
    );
    widgets::toggle_button(
        ui,
        setter,
        &params.black_on,
        Rect::from_center_size(pos2(812.0, sy), vec2(26.0, 16.0)),
        "ON",
        Some(theme::LED_RED),
        "Engage the Black set: its faders take over the selected control \
         on positions 2-8.",
    );

    // --- Fader matrix: positions 2-8 x White/Gray/Black ---
    // Faint alternating column tints so the eye can track 7 columns of 3 faders.
    for col in (1..7usize).step_by(2) {
        let cx = 466.0 + col as f32 * 92.0;
        let cell = Rect::from_min_max(pos2(cx - 29.0, 190.0), pos2(cx + 29.0, 332.0));
        painter.rect_filled(cell, 4.0, Color32::from_rgb(0x18, 0x18, 0x1A));
    }
    let whites = params.white_faders();
    let grays = params.gray_faders();
    let blacks = params.black_faders();
    for col in 0..7usize {
        let cx = 466.0 + col as f32 * 92.0;
        widgets::label(
            ui,
            pos2(cx, 198.0),
            &format!("{}", col + 2),
            9.0,
            theme::INK,
        );
        widgets::fader(
            ui,
            setter,
            whites[col],
            pos2(cx - 18.0, 260.0),
            96.0,
            theme::CAP_WHITE,
            "White set value for this position. When the cycle (or a 1-8 \
             button) lands on this column, the set's target glides here \
             over the drift time.",
        );
        widgets::fader(
            ui,
            setter,
            grays[col],
            pos2(cx, 260.0),
            96.0,
            theme::CAP_GRAY,
            "Gray set value for this position. When the cycle (or a 1-8 \
             button) lands on this column, the set's target glides here \
             over the drift time.",
        );
        widgets::fader(
            ui,
            setter,
            blacks[col],
            pos2(cx + 18.0, 260.0),
            96.0,
            theme::CAP_BLACK,
            "Black set value for this position. When the cycle (or a 1-8 \
             button) lands on this column, the set's target glides here \
             over the drift time.",
        );
        widgets::led(
            ui,
            pos2(cx, 322.0),
            position == (col + 2) as u8,
            theme::LED_RED,
        );
    }
    // Position 1 is the panel itself (no fader column) — shown only on the 1-8
    // buttons by the cassette, not labelled in the fader matrix.

    // --- Primary controls ---
    let ay = 366.0;
    let ax = |i: f32| pos2(452.0 + i * 64.0, ay);
    widgets::knob(
        ui,
        setter,
        &params.mod_amt,
        ax(0.0),
        18.0,
        "MOD AMT",
        "Sine modulation depth on motor speed — from gentle wobble to seasick.",
    );
    widgets::knob(
        ui,
        setter,
        &params.mod_spd,
        ax(1.0),
        18.0,
        "MOD SPD",
        "Modulation speed, 0.1 Hz up to 150 Hz (audio-rate FM territory).",
    );
    widgets::knob(
        ui,
        setter,
        &params.hpf,
        ax(2.0),
        18.0,
        "HPF",
        "24 dB/oct filter in the echo path. Cutting lows before the record \
         head frees up tape headroom — repeats stay cleaner.",
    );
    widgets::knob(
        ui,
        setter,
        &params.lpf,
        ax(3.0),
        18.0,
        "LPF",
        "24 dB/oct filter in the echo path. Every repeat passes through it \
         again, darkening as it regenerates.",
    );
    widgets::knob(
        ui,
        setter,
        &params.res,
        ax(4.0),
        18.0,
        "RES",
        "LPF resonance. Near the top it self-oscillates into a pure tone \
         whose pitch is the LPF cutoff.",
    );
    widgets::toggle_button(
        ui,
        setter,
        &params.res_gate,
        Rect::from_center_size(pos2(772.0, 366.0), vec2(30.0, 18.0)),
        "GATE",
        Some(theme::LED_RED),
        "Gate the resonance with the 1-8 buttons (or MIDI notes): play the \
         self-oscillating filter like an 8-pitch synth.",
    );

    let by = 452.0;
    let bxk = |i: f32| pos2(452.0 + i * 64.0, by);
    widgets::knob(
        ui,
        setter,
        &params.time,
        bxk(0.0),
        18.0,
        "TIME",
        "Delay time = tape speed. Changing it bends the pitch of everything \
         already on the tape — the signature move.",
    );
    widgets::knob(
        ui,
        setter,
        &params.feedback,
        bxk(1.0),
        18.0,
        "FDBK",
        "Echo sustain. Past 100% it runs away — the tape itself does the \
         limiting, not a digital clamp.",
    );
    widgets::knob(
        ui,
        setter,
        &params.tape_level,
        bxk(2.0),
        18.0,
        "TP LVL",
        "Level of the tape echo: the wet signal.",
    );
    widgets::knob(
        ui,
        setter,
        &params.dry_level,
        bxk(3.0),
        18.0,
        "DRY LVL",
        "Level of the dry signal, taken from the input stage.",
    );
    widgets::knob(
        ui,
        setter,
        &params.out_drive,
        bxk(4.0),
        18.0,
        "OUT DRV",
        "Op-amp output drive on the tape + dry mix.",
    );

    // --- Right block: SETUP latch, then the machine cluster (anomaly + motor,
    // tape type + levels). The cluster sits a touch below the bank's knob rows
    // so the anomaly group breathes clear of the fader matrix above. ---
    let setup = widgets::action_button(
        ui,
        Rect::from_center_size(pos2(993.0, 144.0), vec2(46.0, 22.0)),
        "SETUP",
        state.settings_open,
        Some(theme::LED_YELLOW),
        "Tape stock, aging, hiss, mechanism, quality, MIDI — the machine room.",
    );
    if setup.clicked() {
        state.settings_open = !state.settings_open;
        if state.settings_open {
            state.user_presets = crate::presets::list_user();
        }
    }
    // New-version nudge: a slow red pulse by the SETUP button when the website
    // is carrying a newer build. The details live inside SETUP itself.
    if shared.update_available.load(Ordering::Relaxed) {
        update_dot(ui.painter(), pos2(1020.0, 134.0), ui.input(|i| i.time));
    }

    // The machine cluster drops a touch below the bank's knob rows (ay/by) so
    // the anomaly group isn't jammed against the fader matrix above.
    let rcy = 384.0;
    let rcy2 = 470.0;

    widgets::switch3(
        ui,
        setter,
        &params.anomaly_pol,
        pos2(900.0, rcy),
        ["-", "OFF", "+"],
        None,
        "Anomaly polarity: the tape hiccup bends pitch down (-) or up (+). \
         Middle = off.",
    );
    widgets::knob(
        ui,
        setter,
        &params.anomaly,
        pos2(964.0, rcy),
        15.0,
        "ANMLY",
        "Anomaly amount: a single speed blip on the cycle's final step, from \
         a quick flick to a long singular wobble.",
    );
    // Hairline bracket pairing the polarity switch with the amount knob, so the
    // -/OFF/+ switch reads as part of the anomaly group rather than a stray.
    {
        let yb = rcy - 25.0;
        let c = theme::INK_DIM.gamma_multiply(0.55);
        painter.line_segment([pos2(870.0, yb), pos2(982.0, yb)], Stroke::new(1.0, c));
        painter.line_segment(
            [pos2(870.0, yb), pos2(870.0, yb + 5.0)],
            Stroke::new(1.0, c),
        );
        painter.line_segment(
            [pos2(982.0, yb), pos2(982.0, yb + 5.0)],
            Stroke::new(1.0, c),
        );
    }
    widgets::momentary_button(
        ui,
        setter,
        &params.motor_kill,
        Rect::from_center_size(pos2(1028.0, rcy), vec2(36.0, 22.0)),
        "MTR",
        Some(theme::LED_RED),
        "Hold: kill the motor — pitch drags down to a dead stop. Release to \
         wind back up.",
    );

    widgets::switch3(
        ui,
        setter,
        &params.tape_type,
        pos2(900.0, rcy2),
        ["I", "II", "IV"],
        None,
        "The deck's tape-type setting (bias/EQ): I Normal (warm, saturates \
         early), II Chrome (cleaner), IV Metal (most headroom). Picking a \
         stock in SETUP sets this to the cassette's native type; moving it \
         away is a mis-set deck — a sound of its own.",
    );
    // Amber tell-tale when the deck setting doesn't match the cassette's
    // native formulation (deliberate mis-set or leftover).
    let native = match stock_profile.default_kind {
        te2_dsp::tape::TapeKind::I => crate::params::TapeType::Normal,
        te2_dsp::tape::TapeKind::II => crate::params::TapeType::Chrome,
        te2_dsp::tape::TapeKind::IV => crate::params::TapeType::Metal,
    };
    let mismatch = params.tape_type.value() != native;
    widgets::led(ui, pos2(862.0, rcy2), mismatch, theme::LED_YELLOW);
    if mismatch {
        ui.allocate_rect(
            Rect::from_center_size(pos2(862.0, rcy2), vec2(12.0, 12.0)),
            Sense::hover(),
        )
        .on_hover_text(format!(
            "Deck set to a different type than the {} in the well — \
             sounds like a mis-set deck. Re-pick the stock in SETUP to match.",
            stock_profile.label
        ));
    }
    widgets::knob(
        ui,
        setter,
        &params.tape_in,
        pos2(964.0, rcy2),
        15.0,
        "TAPE IN",
        "How hot the signal hits the tape. Drives saturation and compression; \
         the VU reads this.",
    );
    widgets::knob(
        ui,
        setter,
        &params.out_level,
        pos2(1028.0, rcy2),
        15.0,
        "OUT",
        "Final output level, after the drive stage. -24 to +6 dB.",
    );

    // Quiet footer.
    painter.text(
        pos2(panel.center().x, panel.bottom() - 8.0),
        Align2::CENTER_CENTER,
        "CASSETTE  TAPE  ECHO",
        FontId::monospace(8.0),
        Color32::from_rgb(0x4A, 0x48, 0x44),
    );

    if state.settings_open {
        draw_overlay(ui, setter, params, shared, state);
    }
}

/// The MACHINE | PRESETS tab bar at the top of the overlay card. Returns the tab
/// the user clicked (if any). Drawn by both overlay bodies so the card reads as
/// one tabbed modal.
fn draw_overlay_tabs(ui: &mut egui::Ui, current: OverlayTab) -> Option<OverlayTab> {
    let mut clicked = None;
    for (tab, label, x) in [
        (OverlayTab::Machine, "MACHINE", 194.0_f32),
        (OverlayTab::Presets, "PRESETS", 298.0_f32),
    ] {
        let rect = Rect::from_min_size(pos2(x, 84.0), vec2(96.0, 22.0));
        let resp = ui.allocate_rect(rect, Sense::click());
        let active = tab == current;
        let bg = if active {
            theme::KNOB_EDGE
        } else if resp.hovered() {
            Color32::from_rgb(0x24, 0x24, 0x26)
        } else {
            Color32::TRANSPARENT
        };
        ui.painter().rect_filled(rect, 4.0, bg);
        ui.painter().text(
            rect.center(),
            Align2::CENTER_CENTER,
            label,
            FontId::monospace(11.0),
            if active { theme::INK } else { theme::INK_DIM },
        );
        if active {
            ui.painter().line_segment(
                [
                    pos2(rect.left() + 4.0, rect.bottom() + 1.0),
                    pos2(rect.right() - 4.0, rect.bottom() + 1.0),
                ],
                Stroke::new(2.0, theme::LED_YELLOW),
            );
        }
        if resp.clicked() && !active {
            clicked = Some(tab);
        }
    }
    ui.painter().line_segment(
        [pos2(186.0, 110.0), pos2(894.0, 110.0)],
        Stroke::new(1.0, theme::KNOB_EDGE),
    );
    clicked
}

/// The SETUP overlay: one modal Area (scrim + card + MACHINE|PRESETS tab bar +
/// close ✕) whose body switches between the two tabs. A single Area — not one
/// per tab — means switching tabs swaps only the inner content, so the card
/// stays put instead of flashing out and back in; the new tab body fades in.
fn draw_overlay(
    ui: &mut egui::Ui,
    setter: &nice_plug::prelude::ParamSetter,
    params: &Te2Params,
    shared: &UiShared,
    state: &mut EditorState,
) {
    use crate::params::{TapeStockParam, TapeType};
    use te2_dsp::tape::TapeKind;

    let full = Rect::from_min_size(pos2(0.0, 0.0), CANVAS);
    let mut close = ui.input(|i| i.key_pressed(egui::Key::Escape));
    let cur = state.overlay_tab;
    let sel = state.current_label.clone();
    let users = state.user_presets.clone();
    let mut tab_click: Option<OverlayTab> = None;
    let mut load: Option<(String, std::collections::BTreeMap<String, f32>)> = None;
    let mut del: Option<String> = None;
    let mut do_save = false;

    // The active tab's body fades in (reset to 0 on a tab switch, below).
    let dt = ui.input(|i| i.stable_dt).min(0.1);
    state.tab_fade = (state.tab_fade + dt / 0.12).min(1.0);
    let fade = state.tab_fade;

    let ctx = ui.ctx().clone();
    egui::Area::new(egui::Id::new("te2-overlay"))
        .order(egui::Order::Foreground)
        .fixed_pos(pos2(0.0, 0.0))
        .show(&ctx, |ui| {
            ui.set_clip_rect(Rect::from_min_size(pos2(0.0, 0.0), CANVAS));
            // Scrim: dims the faceplate, swallows its input, closes on click.
            let scrim = ui.allocate_rect(full, Sense::click());
            ui.painter()
                .rect_filled(full, 0.0, Color32::from_black_alpha(170));
            if scrim.clicked() {
                close = true;
            }

            // The card. Allocated so clicks in its gaps don't reach the scrim.
            let card = Rect::from_min_max(pos2(170.0, 70.0), pos2(910.0, 490.0));
            ui.allocate_rect(card, Sense::click());
            let p = ui.painter();
            p.rect_filled(card, 6.0, Color32::from_rgb(0x17, 0x17, 0x18));
            p.rect_stroke(
                card,
                6.0,
                Stroke::new(1.5, theme::KNOB_EDGE),
                StrokeKind::Inside,
            );
            tab_click = draw_overlay_tabs(ui, cur);

            // Close button.
            let x_rect = Rect::from_center_size(pos2(886.0, 94.0), vec2(20.0, 20.0));
            let x_resp = ui.allocate_rect(x_rect, Sense::click());
            let x_color = if x_resp.hovered() { theme::INK } else { theme::INK_DIM };
            let c = x_rect.center();
            for (a, b) in [
                (c + vec2(-4.5, -4.5), c + vec2(4.5, 4.5)),
                (c + vec2(-4.5, 4.5), c + vec2(4.5, -4.5)),
            ] {
                ui.painter().line_segment([a, b], Stroke::new(1.6, x_color));
            }
            if x_resp.clicked() {
                close = true;
            }

            // Non-modal "update available" line in the header band, drawn before
            // the per-tab fade so it stays solid on both tabs. Click to open the
            // download page.
            if shared.update_available.load(Ordering::Relaxed) {
                if let Some((ver, url)) = shared.update_info.lock().ok().and_then(|g| (*g).clone()) {
                    let t = ui.input(|i| i.time);
                    let label = format!("v{ver} available  \u{2192}");
                    let text_x = 706.0;
                    let w = label.chars().count() as f32 * 6.6;
                    let hit = Rect::from_min_max(pos2(686.0, 83.0), pos2(text_x + w + 4.0, 105.0));
                    let resp = ui.allocate_rect(hit, Sense::click());
                    let color = if resp.hovered() { theme::INK } else { theme::INK_DIM };
                    {
                        let p = ui.painter();
                        update_dot(p, pos2(694.0, 94.0), t);
                        p.text(
                            pos2(text_x, 94.0),
                            Align2::LEFT_CENTER,
                            &label,
                            FontId::monospace(11.0),
                            color,
                        );
                    }
                    if resp.clicked() {
                        ui.ctx().open_url(egui::OpenUrl::new_tab(url));
                    }
                }
            }

            // Body fades in on a tab switch; the card and tabs above stay solid.
            ui.set_opacity(fade);
            if cur == OverlayTab::Machine {
            // Recessed section panels group the controls (the neutral-inset
            // language shared with the Rack module). Drawn first, behind the
            // rows and knobs. A: premium+standard stocks; B: budget; C: aging
            // (top) + machine (bottom).
            for panel in [
                Rect::from_min_max(pos2(180.0, 114.0), pos2(414.0, 382.0)),
                Rect::from_min_max(pos2(420.0, 114.0), pos2(648.0, 258.0)),
                Rect::from_min_max(pos2(654.0, 114.0), pos2(884.0, 272.0)),
                Rect::from_min_max(pos2(654.0, 286.0), pos2(884.0, 462.0)),
            ] {
                ui.painter().rect_filled(panel, 5.0, Color32::from_rgb(0x10, 0x10, 0x12));
                ui.painter().rect_stroke(
                    panel,
                    5.0,
                    Stroke::new(1.0, theme::PANEL_EDGE),
                    StrokeKind::Inside,
                );
            }

            // --- Three columns, 212 wide: A 194, B 426, C 658. Midlines
            // 300 / 532 / 764. Section headers share rows: y=124 and y=296.
            let header = |ui: &mut egui::Ui, mid: f32, y: f32, title: &str| {
                widgets::label(ui, pos2(mid, y), title, 9.0, theme::INK_DIM);
            };

            let selected = params.tape_stock.value();
            let stock_row = |ui: &mut egui::Ui, x: f32, y: f32, stock: TapeStockParam| {
                let rect = Rect::from_min_size(pos2(x, y), vec2(212.0, 20.0));
                let resp = ui.allocate_rect(rect, Sense::click());
                let profile = stock.to_dsp().profile();
                let is_sel = selected == stock;
                let p = ui.painter();
                let bg = if is_sel {
                    theme::KNOB_EDGE
                } else if resp.hovered() {
                    Color32::from_rgb(0x24, 0x24, 0x26)
                } else {
                    theme::KNOB_BODY
                };
                p.rect_filled(rect, 3.0, bg);
                // Only the chosen stock glows; the rest stay dark neutral (a lit
                // dot on every row read as "all armed").
                let dot = pos2(x + 11.0, rect.center().y);
                if is_sel {
                    p.circle_filled(dot, 5.5, theme::LED_YELLOW.gamma_multiply(0.22));
                    p.circle_filled(dot, 3.0, theme::LED_YELLOW);
                } else {
                    p.circle_filled(dot, 2.2, theme::PANEL_EDGE);
                }
                ui.painter().text(
                    pos2(x + 22.0, rect.center().y),
                    Align2::LEFT_CENTER,
                    profile.label,
                    FontId::monospace(8.5),
                    if is_sel { theme::INK } else { theme::INK_DIM },
                );
                let kind_badge = match profile.default_kind {
                    TapeKind::I => "I",
                    TapeKind::II => "II",
                    TapeKind::IV => "IV",
                };
                ui.painter().text(
                    pos2(rect.right() - 10.0, rect.center().y),
                    Align2::RIGHT_CENTER,
                    kind_badge,
                    FontId::monospace(8.0),
                    theme::INK_DIM,
                );
                if resp.clicked() && !is_sel {
                    setter.begin_set_parameter(&params.tape_stock);
                    setter.set_parameter(&params.tape_stock, stock);
                    setter.end_set_parameter(&params.tape_stock);
                    // A new cassette comes with its native formulation; the
                    // faceplate NM/CH/MT switch can still override it.
                    let tape_type = match profile.default_kind {
                        TapeKind::I => TapeType::Normal,
                        TapeKind::II => TapeType::Chrome,
                        TapeKind::IV => TapeType::Metal,
                    };
                    setter.begin_set_parameter(&params.tape_type);
                    setter.set_parameter(&params.tape_type, tape_type);
                    setter.end_set_parameter(&params.tape_type);
                }
                resp.on_hover_text(format!(
                    "~{:.0} min of rolling to fully worn · hiss ×{:.2} · drive ×{:.2}",
                    profile.aging_seconds / 60.0,
                    profile.noise_mul,
                    profile.drive_mul,
                ));
            };

            // --- Column A: premium + standard stocks ---
            header(ui, 300.0, 124.0, "PREMIUM  ·  ~1 H TO WORN");
            for (i, s) in [
                TapeStockParam::ReferenceChrome,
                TapeStockParam::StudioChrome,
                TapeStockParam::MetalMaster,
                TapeStockParam::PureMetal,
                TapeStockParam::ChromeSupreme,
                TapeStockParam::PrecisionII,
            ]
            .into_iter()
            .enumerate()
            {
                stock_row(ui, 194.0, 136.0 + i as f32 * 24.0, s);
            }
            header(ui, 300.0, 296.0, "STANDARD  ·  ~40 MIN");
            for (i, s) in [
                TapeStockParam::DailyFerric,
                TapeStockParam::EverydayChrome,
                TapeStockParam::StandardII,
            ]
            .into_iter()
            .enumerate()
            {
                stock_row(ui, 194.0, 308.0 + i as f32 * 24.0, s);
            }

            // --- Column B: budget stocks ---
            header(ui, 532.0, 124.0, "BUDGET  ·  ~20 MIN");
            for (i, s) in [
                TapeStockParam::BargainFerric,
                TapeStockParam::BudgetFerric,
                TapeStockParam::DrugstoreSpecial,
                TapeStockParam::FleaMarket,
                TapeStockParam::Generic,
            ]
            .into_iter()
            .enumerate()
            {
                stock_row(ui, 426.0, 136.0 + i as f32 * 24.0, s);
            }
            // --- Column C: aging (top) + machine (bottom) ---
            header(ui, 764.0, 124.0, "TAPE AGING");
            widgets::toggle_button(
                ui,
                setter,
                &params.aging_on,
                Rect::from_center_size(pos2(736.0, 152.0), vec2(40.0, 18.0)),
                "AGING",
                Some(theme::LED_YELLOW),
                "Tape wears while the transport rolls: more wow, dropouts and \
                 hiss, less top end and headroom. Off = pristine forever.",
            );
            widgets::toggle_button(
                ui,
                setter,
                &params.aging_freeze,
                Rect::from_center_size(pos2(792.0, 152.0), vec2(44.0, 18.0)),
                "FREEZE",
                Some(theme::LED_GREEN),
                "Hold the wear exactly where it is — keep a worn character \
                 without it getting worse.",
            );

            let age = params.tape_age.load(Ordering::Relaxed).clamp(0.0, 1.0);
            let aging_on = params.aging_on.value();
            let bar = Rect::from_min_max(pos2(664.0, 186.0), pos2(864.0, 198.0));
            let bar_resp = ui.allocate_rect(bar, Sense::hover());
            let p = ui.painter();
            p.rect_filled(bar, 3.0, theme::FADER_TRACK);
            if age > 0.0 {
                let fill =
                    Rect::from_min_max(bar.min, pos2(bar.left() + bar.width() * age, bar.bottom()));
                let color = if aging_on {
                    Color32::from_rgb(0xB8, 0x86, 0x38)
                } else {
                    theme::KNOB_EDGE
                };
                p.rect_filled(fill, 3.0, color);
            }
            p.rect_stroke(bar, 3.0, Stroke::new(0.8, theme::PANEL_EDGE), StrokeKind::Outside);
            let profile = params.tape_stock.value().to_dsp().profile();
            ui.painter().text(
                pos2(764.0, 214.0),
                Align2::CENTER_CENTER,
                format!(
                    "WEAR {:>3.0}%{}",
                    age * 100.0,
                    if !aging_on {
                        "  · BYPASSED"
                    } else if params.aging_freeze.value() {
                        "  · FROZEN"
                    } else {
                        ""
                    }
                ),
                FontId::monospace(8.5),
                theme::INK_DIM,
            );
            bar_resp.on_hover_text(format!(
                "This {} is ~{:.0} min of rolling from fresh to fully worn. \
                 Wear is saved with the project.",
                profile.label,
                profile.aging_seconds / 60.0,
            ));

            let fresh = widgets::action_button(
                ui,
                Rect::from_center_size(pos2(764.0, 246.0), vec2(110.0, 20.0)),
                "NEW CASSETTE",
                false,
                None,
                "Drop in a fresh tape: wipes everything on the loop and \
                 resets wear to zero.",
            );
            if fresh.clicked() {
                shared.eject.store(true, Ordering::Relaxed);
            }

            // Machine trims live under aging in column C (fills the lower-right
            // and groups the "machine room" controls together).
            header(ui, 764.0, 296.0, "MACHINE");
            widgets::knob(
                ui,
                setter,
                &params.noise,
                pos2(726.0, 346.0),
                17.0,
                "NOISE",
                "Tape hiss level. The noise is recorded onto the tape, so it \
                 regenerates through the feedback loop like real hiss.",
            );
            widgets::knob(
                ui,
                setter,
                &params.mech,
                pos2(806.0, 346.0),
                17.0,
                "MECH",
                "Mechanism condition: wow, flutter, dropouts and bias sag. \
                 0 = freshly serviced, full = thrift-store wreck.",
            );
            widgets::switch3(
                ui,
                setter,
                &params.quality,
                pos2(724.0, 424.0),
                ["ECO", "STD", "ULT"],
                None,
                "Oversampling for the tape magnetics: 2x / 4x / 8x.",
            );
            widgets::toggle_button(
                ui,
                setter,
                &params.midi_enable,
                Rect::from_center_size(pos2(810.0, 424.0), vec2(36.0, 16.0)),
                "MIDI",
                Some(theme::LED_GREEN),
                "Let MIDI notes C3-G3 select and gate positions. Off by \
                 default so a keyboard routed to the track doesn't move the \
                 sequencer.",
            );

            // Footer hint.
            ui.painter().text(
                pos2(card.center().x, card.bottom() - 14.0),
                Align2::CENTER_CENTER,
                "STOCK SETS THE NM/CH/MT SWITCH TO ITS NATIVE TYPE  ·  STP/EJ DOUBLE-PRESS = FRESH CASSETTE",
                FontId::monospace(7.0),
                Color32::from_rgb(0x4A, 0x48, 0x44),
            );
            } else {
                presets_body(
                    ui,
                    card,
                    params,
                    &sel,
                    &users,
                    &mut state.save_name,
                    &mut state.confirm_delete,
                    state.save_error,
                    &mut load,
                    &mut del,
                    &mut do_save,
                );
            }
        });

    if let Some(t) = tab_click {
        state.overlay_tab = t;
        state.tab_fade = 0.0;
        if t == OverlayTab::Presets {
            state.user_presets = crate::presets::list_user();
        }
    }
    if let Some((name, values)) = load {
        crate::presets::apply(setter, params, &values);
        state.current_label = Some(name);
    }
    if let Some(name) = del {
        let _ = crate::presets::delete(&name);
        if state.current_label.as_deref() == Some(name.as_str()) {
            state.current_label = None;
        }
        state.user_presets = crate::presets::list_user();
    }
    if do_save {
        let trimmed = state.save_name.trim().to_string();
        if !trimmed.is_empty() {
            let values = crate::presets::capture(params);
            state.save_error = crate::presets::save(&trimmed, &values).is_err();
            state.user_presets = crate::presets::list_user();
            if !state.save_error {
                state.current_label = Some(trimmed);
                state.save_name.clear();
            }
        }
    }
    if close {
        state.settings_open = false;
    }
}

/// The PRESETS tab body: FACTORY sounds on the left, the user's own on the
/// right (name field + SAVE, then the saved list; ✕ twice to delete). Both
/// lists scroll. The scrim / card / tab bar are owned by `draw_overlay`; loads
/// and saves are resolved there (through the ParamSetter channel, so the tape
/// and window are untouched). Records its actions into the out-params.
#[allow(clippy::too_many_arguments)]
fn presets_body(
    ui: &mut egui::Ui,
    card: Rect,
    params: &Te2Params,
    sel: &Option<String>,
    users: &[crate::presets::UserPreset],
    save_name: &mut String,
    confirm_delete: &mut Option<String>,
    save_error: bool,
    load: &mut Option<(String, std::collections::BTreeMap<String, f32>)>,
    del: &mut Option<String>,
    do_save: &mut bool,
) {
    const ROW_H: f32 = 17.0;
    // Two recessed insets on the MACHINE tab's column grid.
    let left = Rect::from_min_max(pos2(194.0, 122.0), pos2(530.0, 462.0));
    let right = Rect::from_min_max(pos2(550.0, 122.0), pos2(886.0, 462.0));
    for (panel, title) in [(left, "FACTORY"), (right, "YOUR SOUNDS")] {
        ui.painter()
            .rect_filled(panel, 5.0, Color32::from_rgb(0x10, 0x10, 0x12));
        ui.painter().rect_stroke(
            panel,
            5.0,
            Stroke::new(1.0, theme::PANEL_EDGE),
            StrokeKind::Inside,
        );
        widgets::label(
            ui,
            pos2(panel.center().x, panel.top() + 14.0),
            title,
            9.0,
            theme::INK_DIM,
        );
    }

    // One preset row inside a scrolling list; returns (row response, rect).
    let row = |ui: &mut egui::Ui, name: &str, is_sel: bool, dim_text: Option<&str>| {
        let (rect, resp) =
            ui.allocate_exact_size(vec2(ui.available_width(), ROW_H), Sense::click());
        let bg = if is_sel {
            theme::KNOB_EDGE
        } else if resp.hovered() {
            Color32::from_rgb(0x24, 0x24, 0x26)
        } else {
            theme::KNOB_BODY
        };
        ui.painter().rect_filled(rect, 3.0, bg);
        ui.painter().text(
            pos2(rect.left() + 8.0, rect.center().y),
            Align2::LEFT_CENTER,
            dim_text.unwrap_or(name),
            FontId::monospace(8.5),
            if dim_text.is_some() {
                theme::LED_RED
            } else if is_sel {
                theme::INK
            } else {
                theme::INK_DIM
            },
        );
        (resp, rect)
    };
    let scroll = |ui: &mut egui::Ui, salt: &str, rect: Rect, add: &mut dyn FnMut(&mut egui::Ui)| {
        ui.scope_builder(egui::UiBuilder::new().max_rect(rect), |ui| {
            egui::ScrollArea::vertical()
                .id_salt(salt)
                .auto_shrink([false, false])
                .show(ui, |ui| {
                    ui.spacing_mut().item_spacing = vec2(0.0, 1.5);
                    add(ui);
                });
        });
    };

    // --- Factory column ---
    let f_list = Rect::from_min_max(
        pos2(left.left() + 14.0, left.top() + 30.0),
        pos2(left.right() - 8.0, left.bottom() - 10.0),
    );
    scroll(ui, "te2-factory", f_list, &mut |ui| {
        for fp in crate::presets::FACTORY {
            let is_sel = sel.as_deref() == Some(fp.name);
            let (resp, _) = row(ui, fp.name, is_sel, None);
            if resp.clicked() {
                *load = Some((
                    fp.name.to_string(),
                    crate::presets::factory_values(params, fp),
                ));
            }
        }
    });

    // --- User column: save row, then the saved list ---
    let name_rect = Rect::from_min_size(
        pos2(right.left() + 14.0, right.top() + 30.0),
        vec2(right.width() - 28.0 - 68.0, 24.0),
    );
    let edit = ui.put(
        name_rect,
        egui::TextEdit::singleline(save_name)
            .hint_text("name this sound")
            .font(FontId::monospace(11.0)),
    );
    if edit.lost_focus() && ui.input(|i| i.key_pressed(egui::Key::Enter)) {
        *do_save = true;
    }
    let save_btn = widgets::action_button(
        ui,
        Rect::from_center_size(
            pos2(right.right() - 14.0 - 30.0, name_rect.center().y),
            vec2(60.0, 24.0),
        ),
        "SAVE",
        false,
        Some(theme::LED_YELLOW),
        "Save the current sound as a user preset (Enter works too). A preset \
         with the same name is replaced.",
    );
    if save_btn.clicked() {
        *do_save = true;
    }
    let rule_y = name_rect.bottom() + 20.0;
    ui.painter().line_segment(
        [pos2(right.left() + 14.0, rule_y), pos2(right.right() - 14.0, rule_y)],
        Stroke::new(1.0, theme::PANEL_EDGE),
    );

    if save_error {
        ui.painter().text(
            pos2(right.center().x, right.center().y),
            Align2::CENTER_CENTER,
            "couldn't write the preset file",
            FontId::monospace(9.0),
            theme::LED_RED,
        );
    } else if users.is_empty() {
        ui.painter().text(
            pos2(right.center().x, right.center().y - 9.0),
            Align2::CENTER_CENTER,
            "nothing saved yet",
            FontId::monospace(9.0),
            theme::INK_DIM,
        );
        ui.painter().text(
            pos2(right.center().x, right.center().y + 9.0),
            Align2::CENTER_CENTER,
            "name the current sound above, then SAVE",
            FontId::monospace(8.0),
            theme::INK_DIM.gamma_multiply(0.8),
        );
    }
    let u_list = Rect::from_min_max(
        pos2(right.left() + 14.0, rule_y + 10.0),
        pos2(right.right() - 8.0, right.bottom() - 10.0),
    );
    let mut next_confirm = confirm_delete.clone();
    scroll(ui, "te2-user", u_list, &mut |ui| {
        for (i, up) in users.iter().enumerate() {
            let is_sel = sel.as_deref() == Some(up.name.as_str());
            let armed = confirm_delete.as_deref() == Some(up.name.as_str());
            let (resp, rect) = row(
                ui,
                &up.name,
                is_sel,
                if armed { Some("delete?  press \u{2715} again") } else { None },
            );
            // Delete ✕ on the right: first press arms, second deletes.
            let d_rect = Rect::from_center_size(
                pos2(rect.right() - 12.0, rect.center().y),
                vec2(18.0, 18.0),
            );
            let d_resp = ui.interact(d_rect, ui.id().with(("del", i)), Sense::click());
            let d_color = if armed || d_resp.hovered() {
                theme::LED_RED
            } else {
                theme::INK_DIM
            };
            let dc = d_rect.center();
            for (a, b) in [
                (dc + vec2(-3.5, -3.5), dc + vec2(3.5, 3.5)),
                (dc + vec2(-3.5, 3.5), dc + vec2(3.5, -3.5)),
            ] {
                ui.painter().line_segment([a, b], Stroke::new(1.4, d_color));
            }
            if d_resp.clicked() {
                if armed {
                    *del = Some(up.name.clone());
                    next_confirm = None;
                } else {
                    next_confirm = Some(up.name.clone());
                }
            } else if resp.clicked() {
                if armed {
                    next_confirm = None; // clicking the row backs out
                } else {
                    *load = Some((up.name.clone(), up.values.clone()));
                    next_confirm = None;
                }
            }
        }
    });
    *confirm_delete = next_confirm;

    ui.painter().text(
        pos2(card.center().x, card.bottom() - 14.0),
        Align2::CENTER_CENTER,
        "PRESETS CAPTURE THE SOUND  ·  NOT TAPE WEAR, MASTER LEVEL, OR LIVE TRANSPORT",
        FontId::monospace(7.0),
        Color32::from_rgb(0x4A, 0x48, 0x44),
    );
}
