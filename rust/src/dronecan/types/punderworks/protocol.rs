//! `punderworks.protocol`: bus-wide control, defined in `../dsdl/punderworks/protocol/`. See
//! `../docs/design.md`, "Safety stop".

use super::super::{Message, Payload};
use crate::dronecan::bits::{BitReader, BitWriter, DecodeError};

// ---------------------------------------------------------------------------------------------
// 20620 Safety

/// Sent all the time by the node that decides what may move. A board stops the groups in
/// `stopped`, and stops everything if no Safety arrives for `timeout_ms`.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Safety {
    /// Groups that must not move: `GROUP_*` bits.
    pub stopped: u8,
    /// Why: one of the `REASON_*` constants; shown, not acted on.
    pub reason: u8,
    /// Stop everything if no Safety arrives for this long (boards clamp to 100-2000).
    pub timeout_ms: u16,
}

impl Safety {
    /// Foot motors.
    pub const GROUP_DRIVE: u8 = 1;
    /// Dome rotation.
    pub const GROUP_DOME: u8 = 2;
    /// Doors, arms, lifters.
    pub const GROUP_BODY: u8 = 4;
    /// Anything else that moves.
    pub const GROUP_OTHER: u8 = 8;
    pub const GROUP_ALL: u8 = 255;
    pub const REASON_NONE: u8 = 0;
    pub const REASON_ESTOP: u8 = 1;
    pub const REASON_REMOTE_LOST: u8 = 2;
    /// Low battery or a cutoff (DroidPowerSense).
    pub const REASON_POWER: u8 = 3;
    /// Switched off by the operator.
    pub const REASON_MOTORS_OFF: u8 = 4;
    /// A firmware update is running.
    pub const REASON_UPDATE: u8 = 5;
}

impl Payload for Safety {
    const MAX_SIZE: usize = 4;

    fn encode_bits(&self, w: &mut BitWriter<'_>, _tao: bool) {
        w.write(self.stopped as u64, 8);
        w.write(self.reason as u64, 8);
        w.write(self.timeout_ms as u64, 16);
    }

    fn decode_bits(r: &mut BitReader<'_>, _tao: bool) -> Result<Self, DecodeError> {
        Ok(Self {
            stopped: r.read(8)? as u8,
            reason: r.read(8)? as u8,
            timeout_ms: r.read(16)? as u16,
        })
    }
}

impl Message for Safety {
    const NAME: &'static str = "punderworks.protocol.Safety";
    const ID: u16 = 20620;
    const SIGNATURE: u64 = 0xF720_969D_BB10_C336;
}
