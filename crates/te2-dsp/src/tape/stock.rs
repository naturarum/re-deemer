//! Tape stock: the brand-grade of the cassette in the well. A separate axis
//! from the IEC formulation switch (NM/CH/MT) — stock sets how fast the tape
//! wears, its base hiss, and how much headroom the oxide has before it
//! squashes. The names are invented: tier x formulation, in the voice of an
//! early-90s cassette rack. Each profile is modelled on a well-documented
//! consumer cassette of that grade.
//!
//! Reference Chrome is the reference: the stock all profiles are normalized against (its multipliers are 1.0 so
//! the default sound is unchanged from before stocks existed).

use super::TapeKind;

/// The cassettes in the drawer.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Default)]
pub enum TapeStock {
    // Premium: slow aging, low hiss, generous headroom.
    #[default]
    ReferenceChrome,
    StudioChrome,
    MetalMaster,
    PureMetal,
    ChromeSupreme,
    PrecisionII,
    // Standard: the tapes everyone actually bought.
    DailyFerric,
    EverydayChrome,
    StandardII,
    // Budget: sheds oxide fast, hissy, saturates early.
    BargainFerric,
    BudgetFerric,
    DrugstoreSpecial,
    FleaMarket,
    Generic,
}

/// What a stock does to the machinery.
#[derive(Debug, Clone, Copy)]
pub struct StockProfile {
    /// Transport-running seconds from fresh to fully worn (age 1.0).
    pub aging_seconds: f32,
    /// Added to the MECH condition (cheap shells warp and squeal).
    pub condition_add: f32,
    /// Scales the calibrated hiss floor.
    pub noise_mul: f32,
    /// Drive into the magnetics: >1 saturates earlier (less headroom).
    pub drive_mul: f32,
    /// Formulation this stock actually was — the UI pre-sets the NM/CH/MT
    /// switch from it (overridable, like mis-setting a real deck).
    pub default_kind: TapeKind,
    /// Label text, as printed on the shell.
    pub label: &'static str,
}

impl TapeStock {
    pub const ALL: [TapeStock; 14] = [
        TapeStock::ReferenceChrome,
        TapeStock::StudioChrome,
        TapeStock::MetalMaster,
        TapeStock::PureMetal,
        TapeStock::ChromeSupreme,
        TapeStock::PrecisionII,
        TapeStock::DailyFerric,
        TapeStock::EverydayChrome,
        TapeStock::StandardII,
        TapeStock::BargainFerric,
        TapeStock::BudgetFerric,
        TapeStock::DrugstoreSpecial,
        TapeStock::FleaMarket,
        TapeStock::Generic,
    ];

    pub fn profile(self) -> StockProfile {
        use TapeKind::*;
        let p = |mins: f32, cond: f32, noise: f32, drive: f32, kind, label| StockProfile {
            aging_seconds: mins * 60.0,
            condition_add: cond,
            noise_mul: noise,
            drive_mul: drive,
            default_kind: kind,
            label,
        };
        match self {
            TapeStock::ReferenceChrome => p(60.0, 0.00, 1.00, 1.00, II, "REFERENCE CHROME"),
            TapeStock::StudioChrome => p(60.0, 0.00, 0.97, 0.97, II, "STUDIO CHROME"),
            TapeStock::MetalMaster => p(65.0, 0.00, 0.88, 0.85, IV, "METAL MASTER"),
            TapeStock::PureMetal => p(65.0, 0.00, 0.90, 0.87, IV, "PURE METAL 60"),
            TapeStock::ChromeSupreme => p(55.0, 0.02, 1.02, 0.98, II, "CHROME SUPREME"),
            TapeStock::PrecisionII => p(55.0, 0.00, 0.98, 0.96, II, "PRECISION II"),
            TapeStock::DailyFerric => p(40.0, 0.04, 1.10, 1.05, I, "DAILY FERRIC"),
            TapeStock::EverydayChrome => p(40.0, 0.03, 1.06, 1.03, II, "EVERYDAY CHROME"),
            TapeStock::StandardII => p(40.0, 0.04, 1.08, 1.04, II, "STANDARD II"),
            TapeStock::BargainFerric => p(25.0, 0.07, 1.18, 1.12, I, "BARGAIN FERRIC"),
            TapeStock::BudgetFerric => p(22.0, 0.09, 1.22, 1.15, I, "BUDGET FERRIC"),
            TapeStock::DrugstoreSpecial => p(18.0, 0.14, 1.32, 1.20, I, "DRUGSTORE SPECIAL"),
            TapeStock::FleaMarket => p(18.0, 0.16, 1.35, 1.22, I, "FLEA MARKET 60"),
            TapeStock::Generic => p(15.0, 0.20, 1.45, 1.28, I, "NO-NAME FERRIC"),
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn reference_stock_is_transparent() {
        // Reference Chrome must not color the default sound: it existed before
        // stocks did.
        let p = TapeStock::ReferenceChrome.profile();
        assert_eq!(p.condition_add, 0.0);
        assert_eq!(p.noise_mul, 1.0);
        assert_eq!(p.drive_mul, 1.0);
    }

    #[test]
    fn grades_order_sensibly() {
        for stock in TapeStock::ALL {
            let p = stock.profile();
            assert!(
                (10.0 * 60.0..=80.0 * 60.0).contains(&p.aging_seconds),
                "{stock:?} aging out of range"
            );
            assert!((0.0..=0.3).contains(&p.condition_add));
            assert!((0.5..=2.0).contains(&p.noise_mul));
            assert!((0.5..=2.0).contains(&p.drive_mul));
        }
        let xlii = TapeStock::ReferenceChrome.profile();
        let generic = TapeStock::Generic.profile();
        assert!(generic.aging_seconds < xlii.aging_seconds / 2.0);
        assert!(generic.noise_mul > xlii.noise_mul);
        assert!(generic.drive_mul > xlii.drive_mul);
    }
}
