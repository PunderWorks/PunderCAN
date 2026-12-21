//! The PunderWorks CAN bit timing: 1 Mbit/s, sampling at 80 % (`../docs/design.md`, "Bit timing").
//!
//! 80 % is the one sample point every PunderWorks node can share: the ESP32-S3 and C3 TWAI reach
//! it with 20 time quanta (1 + 15 + 4), and 87.5 % isn't usable on them. The values here are plain
//! numbers: a board's firmware builds its HAL's timing type from them (and can check it against
//! the HAL's limits at compile time), so the crate depends on no HAL.
//!
//! Two controller families take different fields:
//! - [`BitTiming`]: the ESP32-C5 TWAI (CTU CAN FD), with a separate propagation segment
//!   ([`ESP32C5`], clocked at [`ESP32C5_CLOCK_HZ`]).
//! - [`TwaiTiming`]: the classic ESP32 TWAI on the ESP32-C3 and S3, where TSEG1 covers propagation
//!   and phase 1 ([`ESP32_TWAI_1M`], clocked at [`ESP32_TWAI_CLOCK_HZ`]).

/// Nominal bit timing as the ESP32-C5 TWAI (CTU CAN FD) takes it: the prescaler is the divider
/// itself, and every segment is in time quanta.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct BitTiming {
    pub prescaler: u8,
    pub propagation_segment: u8,
    pub phase_segment_1: u8,
    pub phase_segment_2: u8,
    pub sync_jump_width: u8,
}

/// The ESP32-C5 TWAI function clock: the 80 MHz PLL (esp-hal's default `ClockSource::PllF80m`).
pub const ESP32C5_CLOCK_HZ: u32 = 80_000_000;

/// ESP32-C5: 80 MHz / 4 = 20 MHz quanta, 20 tq per bit (1 + 10 + 5 + 4): 1 Mbit/s, sampling at
/// 16/20 = 80 %. SJW 3 matches the S3/C3 setting.
pub const ESP32C5: BitTiming = BitTiming {
    prescaler: 4,
    propagation_segment: 10,
    phase_segment_1: 5,
    phase_segment_2: 4,
    sync_jump_width: 3,
};

// The resynchronization jump can't exceed either phase segment.
const _: () = assert!(
    ESP32C5.sync_jump_width <= ESP32C5.phase_segment_1
        && ESP32C5.sync_jump_width <= ESP32C5.phase_segment_2
);

impl BitTiming {
    /// Time quanta per bit, including the sync segment.
    pub const fn quanta(&self) -> u32 {
        1 + self.propagation_segment as u32
            + self.phase_segment_1 as u32
            + self.phase_segment_2 as u32
    }

    pub const fn bit_rate(&self, clock_hz: u32) -> u32 {
        clock_hz / (self.prescaler as u32 * self.quanta())
    }

    /// Where the bit is sampled, in per mille of the bit time.
    pub const fn sample_point_permille(&self) -> u32 {
        (1 + self.propagation_segment as u32 + self.phase_segment_1 as u32) * 1_000 / self.quanta()
    }
}

/// Nominal bit timing as the classic ESP32 TWAI (ESP32-C3, ESP32-S3) takes it, e.g. esp-hal's
/// `twai::TimingConfig`: the baud rate prescaler is the divider itself, TSEG1 is propagation plus
/// phase 1, and there is no triple sampling.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct TwaiTiming {
    pub baud_rate_prescaler: u16,
    pub tseg_1: u8,
    pub tseg_2: u8,
    pub sync_jump_width: u8,
}

/// The classic TWAI's clock on the C3 and S3: the 80 MHz APB clock.
pub const ESP32_TWAI_CLOCK_HZ: u32 = 80_000_000;

/// ESP32-C3/S3: 80 MHz / 4 = 20 MHz quanta, 20 tq per bit (1 + 15 + 4): 1 Mbit/s, sampling at
/// 80 %. The same values as esp-hal's `BaudRate::B1000K` and PunderCAN's C++ ESP32 adapter.
pub const ESP32_TWAI_1M: TwaiTiming = TwaiTiming {
    baud_rate_prescaler: 4,
    tseg_1: 15,
    tseg_2: 4,
    sync_jump_width: 3,
};

/// 500 kbit/s at 80 %, for a bus that isn't a PunderWorks bus (a gateway configured for one).
pub const ESP32_TWAI_500K: TwaiTiming = TwaiTiming {
    baud_rate_prescaler: 8,
    ..ESP32_TWAI_1M
};

const _: () = assert!(
    ESP32_TWAI_1M.sync_jump_width <= ESP32_TWAI_1M.tseg_2
        && ESP32_TWAI_1M.sync_jump_width as u32 <= ESP32_TWAI_1M.tseg_1 as u32
);

impl TwaiTiming {
    /// Time quanta per bit, including the sync segment.
    pub const fn quanta(&self) -> u32 {
        1 + self.tseg_1 as u32 + self.tseg_2 as u32
    }

    pub const fn bit_rate(&self, clock_hz: u32) -> u32 {
        clock_hz / (self.baud_rate_prescaler as u32 * self.quanta())
    }

    /// Where the bit is sampled, in per mille of the bit time.
    pub const fn sample_point_permille(&self) -> u32 {
        (1 + self.tseg_1 as u32) * 1_000 / self.quanta()
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn esp32c5_is_one_mbit_sampling_at_80_percent() {
        assert_eq!(ESP32C5.quanta(), 20);
        assert_eq!(ESP32C5.bit_rate(ESP32C5_CLOCK_HZ), 1_000_000);
        assert_eq!(
            ESP32C5_CLOCK_HZ % (ESP32C5.prescaler as u32 * ESP32C5.quanta()),
            0,
            "exact, no rounding"
        );
        assert_eq!(ESP32C5.sample_point_permille(), 800);
    }

    #[test]
    fn the_old_c5_timing_sampled_at_81_percent() {
        let old = BitTiming {
            prescaler: 5,
            propagation_segment: 7,
            phase_segment_1: 5,
            phase_segment_2: 3,
            sync_jump_width: 3,
        };
        assert_eq!(old.bit_rate(ESP32C5_CLOCK_HZ), 1_000_000);
        assert_eq!(old.sample_point_permille(), 812);
    }

    #[test]
    fn classic_twai_rates_sample_at_80_percent() {
        for (timing, rate) in [(ESP32_TWAI_1M, 1_000_000), (ESP32_TWAI_500K, 500_000)] {
            assert_eq!(timing.quanta(), 20);
            assert_eq!(timing.bit_rate(ESP32_TWAI_CLOCK_HZ), rate);
            assert_eq!(
                ESP32_TWAI_CLOCK_HZ % (timing.baud_rate_prescaler as u32 * timing.quanta()),
                0,
                "exact, no rounding"
            );
            assert_eq!(timing.sample_point_permille(), 800);
        }
    }

    /// The C5 and the classic TWAI put the same bit on the wire.
    #[test]
    fn both_families_agree() {
        assert_eq!(
            ESP32C5.bit_rate(ESP32C5_CLOCK_HZ),
            ESP32_TWAI_1M.bit_rate(ESP32_TWAI_CLOCK_HZ)
        );
        assert_eq!(
            ESP32C5.sample_point_permille(),
            ESP32_TWAI_1M.sample_point_permille()
        );
        assert_eq!(ESP32C5.sync_jump_width, ESP32_TWAI_1M.sync_jump_width);
    }
}
