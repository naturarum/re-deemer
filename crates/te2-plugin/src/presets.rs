//! In-plugin preset manager: load the factory patches and save / load / delete
//! user presets.
//!
//! A preset is a *sound recipe*. It moves parameters through the host's normal
//! `ParamSetter` channel — the same path every UI widget uses — so loading one
//! re-dials the panel WITHOUT ejecting the tape, resetting wear, or resizing the
//! window (unlike a full state restore, which re-runs `initialize()`/`reset()`).
//!
//! What a preset captures is the *sound*: knobs, faders, sets, filters, mod,
//! anomaly, tape type/stock, noise/mech, loop, cycle, and transport mode.
//! Excluded (not a sound recipe): the `#[persist]` fields — tape wear, UI scale,
//! editor state — are absent from `param_map()` automatically; and by id we also
//! drop the momentary transport, live position, MIDI-enable (an IO preference),
//! quality (a CPU preference), the aging clock, and master output (so loading a
//! preset never causes a sudden volume jump).

use std::collections::BTreeMap;
use std::io;
use std::path::PathBuf;

use nice_plug::prelude::*;
use serde::{Deserialize, Serialize};

use crate::params::Te2Params;

/// Param ids omitted from presets, in addition to the `#[persist]` fields (which
/// `param_map()` never returns). See the module docs for the rationale.
const EXCLUDE: &[&str] = &[
    "pos",    // live position selection
    "midi",   // MIDI position control — IO preference, deliberately off
    "qual",   // oversampling quality — CPU/system preference
    "aging",  // tape-aging clock on/off — wear process (wear itself is excluded)
    "agfrz",  // freeze the aging clock
    "mtr",    // momentary motor kill
    "pause",  // momentary pause
    "stop",   // momentary stop
    "wind",   // momentary RW/FF
    "outlvl", // master output — leave at the user's level, no jump on load
];

fn included(id: &str) -> bool {
    !EXCLUDE.contains(&id)
}

/// Snapshot the preset-eligible params as normalized (0..1) values.
pub fn capture(params: &Te2Params) -> BTreeMap<String, f32> {
    let mut map = BTreeMap::new();
    for (id, ptr, _group) in params.param_map() {
        if included(&id) {
            // SAFETY: `params` is borrowed for this call, so every ParamPtr it
            // produced points into a live Te2Params.
            let v = unsafe { ptr.unmodulated_normalized_value() };
            map.insert(id, v);
        }
    }
    map
}

/// Apply normalized values through the host's ParamSetter channel (GUI thread).
/// Unknown ids are ignored; missing ids are left at their current value.
pub fn apply(setter: &ParamSetter, params: &Te2Params, values: &BTreeMap<String, f32>) {
    for (id, ptr, _group) in params.param_map() {
        if !included(&id) {
            continue;
        }
        if let Some(&v) = values.get(&id) {
            // SAFETY: ParamPtr points into `params`, which is alive for this call.
            unsafe {
                setter.raw_context.raw_begin_set_parameter(ptr);
                setter.raw_context.raw_set_parameter_normalized(ptr, v);
                setter.raw_context.raw_end_set_parameter(ptr);
            }
        }
    }
}

/// Resolve a factory preset into the same normalized map a user preset holds.
/// Every preset-eligible param is present: the ones the recipe names take its
/// (plain) value, the rest return to their default — so a factory sound always
/// lands the same way, whatever was dialled in before.
pub fn factory_values(params: &Te2Params, preset: &FactoryPreset) -> BTreeMap<String, f32> {
    let mut map = BTreeMap::new();
    for (id, ptr, _group) in params.param_map() {
        if !included(&id) {
            continue;
        }
        // SAFETY: ParamPtr points into `params`, which is alive for this call.
        let v = unsafe {
            match preset.values.iter().find(|(pid, _)| *pid == id) {
                Some((_, plain)) => ptr.preview_normalized(*plain),
                None => ptr.default_normalized_value(),
            }
        };
        map.insert(id, v);
    }
    map
}

// ---------------------------------------------------------------------------
// Factory presets — compiled into the binary, from the recipes in PRESETS.md.
// Values are PLAIN (seconds, Hz, linear gain, 0..1 amounts; enums and switches
// by index), converted through each param's own range when loaded, so a recipe
// reads like the panel. Anything not listed loads at its default.
// ---------------------------------------------------------------------------
pub struct FactoryPreset {
    pub name: &'static str,
    pub values: &'static [(&'static str, f32)],
}

// Enum indices used below (declaration order in params.rs):
//   ttype: 0 I Normal, 1 II Chrome, 2 IV Metal     tmode: 0 Echo, 1 Play, 2 Loop
//   stock: 2 metal premium, 6 ferric standard, 13 no-name ferric
//   wsel: 0 Time     gsel: 2 Lowpass     apol: 0 minus
const FERRIC: (&str, f32) = ("stock", 6.0);
const METAL: (&str, f32) = ("stock", 2.0);

pub static FACTORY: &[FactoryPreset] = &[
    FactoryPreset {
        name: "Front Porch Slap",
        values: &[
            ("time", 0.12), ("fdbk", 0.18), ("tapein", 1.259), ("tplvl", 1.0),
            ("drylvl", 1.0), ("hpf", 80.0), ("lpf", 9_000.0), ("ttype", 0.0),
            FERRIC, ("mech", 0.15),
        ],
    },
    FactoryPreset {
        name: "Dub Shot",
        values: &[
            ("time", 0.5), ("fdbk", 0.78), ("hpf", 150.0), ("lpf", 2_400.0),
            ("res", 0.25), ("outdrv", 0.3), ("ttype", 0.0), FERRIC,
        ],
    },
    FactoryPreset {
        name: "Murk Cathedral",
        values: &[
            ("time", 1.2), ("fdbk", 0.92), ("lpf", 1_600.0), ("hpf", 60.0),
            ("mech", 0.6), ("noise", 1.2), ("ttype", 0.0), FERRIC,
        ],
    },
    FactoryPreset {
        name: "Self Portrait",
        values: &[
            ("time", 0.45), ("fdbk", 1.04), ("tapein", 0.501), ("lpf", 3_500.0),
            ("hpf", 200.0), ("drylvl", 0.0),
        ],
    },
    FactoryPreset {
        name: "Pitch Swell Cycle",
        values: &[
            ("won", 1.0), ("wsel", 0.0), ("wdrift", 8.0),
            ("w2", 0.35), ("w3", 0.40), ("w4", 0.45), ("w5", 0.50),
            ("w6", 0.55), ("w7", 0.60), ("w8", 0.65),
            ("cyc", 1.0), ("cyclen", 8.0), ("rate", 0.125), ("fdbk", 0.8),
        ],
    },
    FactoryPreset {
        name: "Function Generator",
        values: &[
            ("gon", 1.0), ("gsel", 2.0), ("gdrift", 0.05),
            ("g2", 0.2), ("g3", 0.9), ("g4", 0.2), ("g5", 0.9),
            ("g6", 0.2), ("g7", 0.9), ("g8", 0.2),
            ("cyc", 1.0), ("cyclen", 4.0), ("rate", 250.0), ("fdbk", 0.6),
            ("res", 0.45),
        ],
    },
    FactoryPreset {
        name: "Broken Courier",
        values: &[
            ("cyc", 1.0), ("cyclen", 8.0), ("rate", 1.6), ("anmly", 0.65),
            ("apol", 0.0), ("fdbk", 0.7), ("mech", 0.5),
        ],
    },
    FactoryPreset {
        name: "Filter Keyboard",
        values: &[
            ("res", 1.0), ("resgt", 1.0), ("gon", 1.0), ("gsel", 2.0),
            ("g2", 0.30), ("g3", 0.36), ("g4", 0.42), ("g5", 0.47),
            ("g6", 0.53), ("g7", 0.58), ("g8", 0.64),
            ("fdbk", 0.55), ("drylvl", 0.0), ("tplvl", 1.0),
        ],
    },
    FactoryPreset {
        name: "Seasick",
        values: &[
            ("mod", 0.6), ("modspd", 0.9), ("time", 0.5), ("fdbk", 0.65),
            ("lpf", 5_000.0),
        ],
    },
    FactoryPreset {
        name: "FM Disaster",
        values: &[
            ("mod", 0.7), ("modspd", 90.0), ("time", 0.2), ("fdbk", 0.5),
            ("ttype", 2.0), METAL,
        ],
    },
    FactoryPreset {
        name: "Loop Compost",
        values: &[
            ("tmode", 2.0), ("loopln", 4.0), ("fdbk", 0.0), ("tapein", 1.0),
            ("mech", 0.4),
        ],
    },
    FactoryPreset {
        name: "Cassette Synthesizer",
        values: &[
            ("tmode", 1.0), ("won", 1.0), ("wsel", 0.0),
            ("w2", 0.44), ("w3", 0.50), ("w4", 0.55), ("w5", 0.62),
            ("w6", 0.68), ("w7", 0.75), ("w8", 0.80),
        ],
    },
    FactoryPreset {
        name: "Worn Courier",
        values: &[
            ("mech", 0.85), ("noise", 1.4), ("ttype", 0.0), ("stock", 13.0),
            ("outdrv", 0.4), ("time", 0.35), ("fdbk", 0.6),
        ],
    },
    FactoryPreset {
        name: "Chrome Slap",
        values: &[
            ("ttype", 1.0), ("mech", 0.1), ("noise", 0.6), ("time", 0.14),
            ("fdbk", 0.25), ("lpf", 12_000.0),
        ],
    },
    FactoryPreset {
        name: "Metal Master",
        values: &[
            ("ttype", 2.0), METAL, ("mech", 0.05), ("noise", 0.4),
            ("tapein", 1.585), ("time", 0.6), ("fdbk", 0.45),
        ],
    },
    FactoryPreset {
        name: "Wind Down",
        values: &[
            ("time", 0.4), ("fdbk", 0.85), ("lpf", 4_000.0), ("mech", 0.45),
        ],
    },
];

// ---------------------------------------------------------------------------
// User presets — one JSON file per preset under the OS config dir.
// ---------------------------------------------------------------------------

#[derive(Serialize, Deserialize, Clone)]
pub struct UserPreset {
    #[serde(default = "one")]
    pub format: u32,
    pub name: String,
    pub values: BTreeMap<String, f32>,
}
fn one() -> u32 {
    1
}

/// Per-OS user-preset directory: `RE-DEEMER/presets/` under Application Support
/// (macOS), %APPDATA% (Windows), or $XDG_CONFIG_HOME / ~/.config (Linux).
/// `None` if the home/config dir can't be resolved (e.g. a sandboxed AUv3) — the
/// UI must degrade gracefully (factory presets still work).
pub fn preset_dir() -> Option<PathBuf> {
    #[cfg(target_os = "macos")]
    {
        let home = std::env::var_os("HOME")?;
        Some(PathBuf::from(home).join("Library/Application Support/RE-DEEMER/presets"))
    }
    #[cfg(target_os = "windows")]
    {
        let appdata = std::env::var_os("APPDATA")?;
        Some(PathBuf::from(appdata).join("RE-DEEMER").join("presets"))
    }
    #[cfg(all(unix, not(target_os = "macos")))]
    {
        if let Some(xdg) = std::env::var_os("XDG_CONFIG_HOME") {
            Some(PathBuf::from(xdg).join("RE-DEEMER").join("presets"))
        } else {
            let home = std::env::var_os("HOME")?;
            Some(PathBuf::from(home).join(".config/RE-DEEMER/presets"))
        }
    }
}

/// Filesystem-safe filename stem from a user-facing preset name.
fn sanitize(name: &str) -> String {
    let cleaned: String = name
        .chars()
        .map(|c| {
            if c.is_alphanumeric() || matches!(c, ' ' | '-' | '_') {
                c
            } else {
                '_'
            }
        })
        .collect();
    let trimmed = cleaned.trim();
    if trimmed.is_empty() {
        "preset".to_string()
    } else {
        trimmed.chars().take(64).collect()
    }
}

fn dir_or_err() -> io::Result<PathBuf> {
    preset_dir().ok_or_else(|| io::Error::new(io::ErrorKind::NotFound, "no preset directory"))
}

/// Save the current values under `name` (overwrites a same-named preset).
pub fn save(name: &str, values: &BTreeMap<String, f32>) -> io::Result<()> {
    let dir = dir_or_err()?;
    std::fs::create_dir_all(&dir)?;
    let preset = UserPreset {
        format: 1,
        name: name.to_string(),
        values: values.clone(),
    };
    let json = serde_json::to_string_pretty(&preset)
        .map_err(|e| io::Error::new(io::ErrorKind::InvalidData, e))?;
    std::fs::write(dir.join(format!("{}.json", sanitize(name))), json)
}

/// All user presets, sorted by name (case-insensitive). Unreadable/corrupt files
/// are skipped rather than failing the whole list.
pub fn list_user() -> Vec<UserPreset> {
    let mut out = Vec::new();
    if let Some(dir) = preset_dir() {
        if let Ok(entries) = std::fs::read_dir(&dir) {
            for entry in entries.flatten() {
                let path = entry.path();
                if path.extension().and_then(|e| e.to_str()) == Some("json") {
                    if let Ok(text) = std::fs::read_to_string(&path) {
                        if let Ok(preset) = serde_json::from_str::<UserPreset>(&text) {
                            out.push(preset);
                        }
                    }
                }
            }
        }
    }
    out.sort_by(|a, b| a.name.to_lowercase().cmp(&b.name.to_lowercase()));
    out
}

/// Delete the user preset with the given name.
pub fn delete(name: &str) -> io::Result<()> {
    let dir = dir_or_err()?;
    std::fs::remove_file(dir.join(format!("{}.json", sanitize(name))))
}

#[cfg(test)]
mod tests {
    use super::*;

    /// Every factory recipe names real, preset-eligible params and stays inside
    /// their ranges (a typo'd id or an out-of-range value would otherwise load
    /// silently wrong).
    #[test]
    fn factory_presets_resolve() {
        let params = Te2Params::default();
        let map = params.param_map();
        assert_eq!(FACTORY.len(), 16);
        for preset in FACTORY {
            for (id, plain) in preset.values {
                assert!(included(id), "{}: {id} is excluded from presets", preset.name);
                let (_, ptr, _) = map
                    .iter()
                    .find(|(pid, _, _)| pid == id)
                    .unwrap_or_else(|| panic!("{}: unknown param id {id}", preset.name));
                // SAFETY: ptr points into `params`, alive for the test.
                let back = unsafe { ptr.preview_plain(ptr.preview_normalized(*plain)) };
                assert!(
                    (back - plain).abs() <= 1e-3 * plain.abs().max(1.0),
                    "{}: {id} = {plain} is outside the param's range (clamped to {back})",
                    preset.name
                );
            }
            let values = factory_values(&params, preset);
            assert!(values.contains_key("time") && !values.contains_key("outlvl"));
        }
    }
}
