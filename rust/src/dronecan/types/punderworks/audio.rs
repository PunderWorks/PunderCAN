//! `punderworks.audio`: Amidala's sound player, defined in `../dsdl/punderworks/audio/`. Other
//! nodes ask it to play a sound (`Play`), change its volume or stop it (`Control`), and follow it
//! through `Status`.

use super::super::{Bytes, Message, Payload, Service, len_bits};
use crate::dronecan::bits::{BitReader, BitWriter, DecodeError};

// ---------------------------------------------------------------------------------------------
// 20720 Status

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Status {
    /// 2 bits: `STATE_*`.
    pub state: u8,
    pub muted: bool,
    /// 3 bits: `REASON_*`, why the last sound ended.
    pub finished_reason: u8,
    /// 0-100.
    pub volume: u8,
    /// Sounds waiting after the current one.
    pub queued: u8,
    /// Who asked for the current sound; 0 when idle or Amidala's own.
    pub playing_node: u8,
    pub playing_token: u8,
    /// The last sound that ended; kept until the next one ends.
    pub finished_node: u8,
    pub finished_token: u8,
}

impl Status {
    pub const STATE_IDLE: u8 = 0;
    pub const STATE_PLAYING: u8 = 1;
    /// Nothing has finished since startup.
    pub const REASON_NONE: u8 = 0;
    /// Played to the end.
    pub const REASON_COMPLETED: u8 = 1;
    /// Stopped by `Control` `OP_STOP`.
    pub const REASON_STOPPED: u8 = 2;
    /// Replaced by a newer sound.
    pub const REASON_INTERRUPTED: u8 = 3;
    /// Couldn't be read or decoded.
    pub const REASON_ERROR: u8 = 4;
}

impl Payload for Status {
    const MAX_SIZE: usize = 7;

    fn encode_bits(&self, w: &mut BitWriter<'_>, _tao: bool) {
        w.write(self.state as u64, 2);
        w.write_bool(self.muted);
        w.write(self.finished_reason as u64, 3);
        w.skip(2);
        w.write(self.volume as u64, 8);
        w.write(self.queued as u64, 8);
        w.write(self.playing_node as u64, 8);
        w.write(self.playing_token as u64, 8);
        w.write(self.finished_node as u64, 8);
        w.write(self.finished_token as u64, 8);
    }

    fn decode_bits(r: &mut BitReader<'_>, _tao: bool) -> Result<Self, DecodeError> {
        let state = r.read(2)? as u8;
        let muted = r.read_bool()?;
        let finished_reason = r.read(3)? as u8;
        r.skip(2)?;
        Ok(Self {
            state,
            muted,
            finished_reason,
            volume: r.read(8)? as u8,
            queued: r.read(8)? as u8,
            playing_node: r.read(8)? as u8,
            playing_token: r.read(8)? as u8,
            finished_node: r.read(8)? as u8,
            finished_token: r.read(8)? as u8,
        })
    }
}

impl Message for Status {
    const NAME: &'static str = "punderworks.audio.Status";
    const ID: u16 = 20720;
    const SIGNATURE: u64 = 0x5A78_2DB6_17B8_875E;
}

// ---------------------------------------------------------------------------------------------
// 238 Play

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct PlayRequest {
    /// `FLAG_*` bits.
    pub flags: u8,
    /// Chosen by the caller; reported in [`Status`].
    pub token: u8,
    /// UTF-8, "folder" or "folder/file". The tail array.
    pub name: Bytes<48>,
}

impl PlayRequest {
    pub const MAX_NAME: usize = 48;
    /// Play after the queued sounds; without it, interrupt the current one.
    pub const FLAG_QUEUE: u8 = 1;
}

impl Payload for PlayRequest {
    /// As dronecan_dsdlc counts it, with the 6-bit prefix a nested copy would carry.
    const MAX_SIZE: usize = 51;

    fn encode_bits(&self, w: &mut BitWriter<'_>, tao: bool) {
        w.write(self.flags as u64, 8);
        w.write(self.token as u64, 8);
        self.name.encode_bits(w, len_bits(Self::MAX_NAME), tao);
    }

    fn decode_bits(r: &mut BitReader<'_>, tao: bool) -> Result<Self, DecodeError> {
        Ok(Self {
            flags: r.read(8)? as u8,
            token: r.read(8)? as u8,
            name: Bytes::decode_bits(r, len_bits(Self::MAX_NAME), tao)?,
        })
    }
}

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct PlayResponse {
    pub result: u8,
}

impl PlayResponse {
    pub const RESULT_OK: u8 = 0;
    /// No such folder or file.
    pub const RESULT_NOT_FOUND: u8 = 1;
    /// The file's format can't be played.
    pub const RESULT_UNSUPPORTED: u8 = 2;
    pub const RESULT_QUEUE_FULL: u8 = 3;
    /// Native audio isn't selected, or the build has none (V2 Lite).
    pub const RESULT_NO_AUDIO: u8 = 4;
}

impl Payload for PlayResponse {
    const MAX_SIZE: usize = 1;

    fn encode_bits(&self, w: &mut BitWriter<'_>, _tao: bool) {
        w.write(self.result as u64, 8);
    }

    fn decode_bits(r: &mut BitReader<'_>, _tao: bool) -> Result<Self, DecodeError> {
        Ok(Self {
            result: r.read(8)? as u8,
        })
    }
}

pub struct Play;

impl Service for Play {
    const NAME: &'static str = "punderworks.audio.Play";
    const ID: u8 = 238;
    const SIGNATURE: u64 = 0xB06E_55E8_8BB7_A66A;
    type Request = PlayRequest;
    type Response = PlayResponse;
}

// ---------------------------------------------------------------------------------------------
// 239 Control

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct ControlRequest {
    /// One of the `OP_*` constants.
    pub op: u8,
    /// `OP_SET_VOLUME`: 0-100; otherwise ignored.
    pub value: u8,
}

impl ControlRequest {
    /// Stop the current sound and clear the queue.
    pub const OP_STOP: u8 = 1;
    /// Set the volume to `value`.
    pub const OP_SET_VOLUME: u8 = 2;
    pub const OP_MUTE: u8 = 3;
    pub const OP_UNMUTE: u8 = 4;
    pub const OP_TOGGLE_MUTE: u8 = 5;
}

impl Payload for ControlRequest {
    const MAX_SIZE: usize = 2;

    fn encode_bits(&self, w: &mut BitWriter<'_>, _tao: bool) {
        w.write(self.op as u64, 8);
        w.write(self.value as u64, 8);
    }

    fn decode_bits(r: &mut BitReader<'_>, _tao: bool) -> Result<Self, DecodeError> {
        Ok(Self {
            op: r.read(8)? as u8,
            value: r.read(8)? as u8,
        })
    }
}

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct ControlResponse {
    /// False for an unknown op, a volume over 100, or no audio.
    pub ok: bool,
}

impl Payload for ControlResponse {
    const MAX_SIZE: usize = 1;

    fn encode_bits(&self, w: &mut BitWriter<'_>, _tao: bool) {
        w.write_bool(self.ok);
    }

    fn decode_bits(r: &mut BitReader<'_>, _tao: bool) -> Result<Self, DecodeError> {
        Ok(Self { ok: r.read_bool()? })
    }
}

pub struct Control;

impl Service for Control {
    const NAME: &'static str = "punderworks.audio.Control";
    const ID: u8 = 239;
    const SIGNATURE: u64 = 0x6CE1_73E7_B4A8_3053;
    type Request = ControlRequest;
    type Response = ControlResponse;
}
