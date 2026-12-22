//! `punderworks.serial`: serial bridging, defined in `../dsdl/punderworks/serial/`. A host (Amidala)
//! drives a bridge's UART port: `Configure` makes the caller the port's host, `Data` carries bytes
//! both ways, `Credit` grants the host room to send, `GetPortInfo` reads a port's label and
//! profile. See `../docs/design.md`, "Serial bridging" and "Serial port info".

use super::super::{Bytes, Message, Payload, Service, len_bits};
use crate::dronecan::bits::{BitReader, BitWriter, DecodeError};

/// `Configure` and `GetPortInfo` formats.
pub const FORMAT_8N1: u8 = 0;
pub const FORMAT_8E1: u8 = 1;
pub const FORMAT_8O1: u8 = 2;
pub const FORMAT_8N2: u8 = 3;

// ---------------------------------------------------------------------------------------------
// 20640 Data

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Data {
    /// The node at the other end.
    pub peer: u8,
    /// The bridge's port; 0 on a one-port bridge.
    pub port: u8,
    /// +1 per Data message in this direction, wrapping; a gap is lost data.
    pub seq: u8,
    /// The tail array: no length prefix at top level.
    pub data: Bytes<64>,
}

impl Data {
    pub const MAX_DATA: usize = 64;
}

impl Payload for Data {
    /// As dronecan_dsdlc counts it, with the 7-bit prefix a nested copy would carry.
    const MAX_SIZE: usize = 68;

    fn encode_bits(&self, w: &mut BitWriter<'_>, tao: bool) {
        w.write(self.peer as u64, 8);
        w.write(self.port as u64, 8);
        w.write(self.seq as u64, 8);
        self.data.encode_bits(w, len_bits(Self::MAX_DATA), tao);
    }

    fn decode_bits(r: &mut BitReader<'_>, tao: bool) -> Result<Self, DecodeError> {
        Ok(Self {
            peer: r.read(8)? as u8,
            port: r.read(8)? as u8,
            seq: r.read(8)? as u8,
            data: Bytes::decode_bits(r, len_bits(Self::MAX_DATA), tao)?,
        })
    }
}

impl Message for Data {
    const NAME: &'static str = "punderworks.serial.Data";
    const ID: u16 = 20640;
    const SIGNATURE: u64 = 0x153B_B66E_14A5_A226;
}

// ---------------------------------------------------------------------------------------------
// 20641 Credit

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Credit {
    /// The host.
    pub peer: u8,
    pub port: u8,
    /// The Data seq the bridge expects next.
    pub next_seq: u8,
    /// Bytes it can take now.
    pub window: u16,
}

impl Payload for Credit {
    const MAX_SIZE: usize = 5;

    fn encode_bits(&self, w: &mut BitWriter<'_>, _tao: bool) {
        w.write(self.peer as u64, 8);
        w.write(self.port as u64, 8);
        w.write(self.next_seq as u64, 8);
        w.write(self.window as u64, 16);
    }

    fn decode_bits(r: &mut BitReader<'_>, _tao: bool) -> Result<Self, DecodeError> {
        Ok(Self {
            peer: r.read(8)? as u8,
            port: r.read(8)? as u8,
            next_seq: r.read(8)? as u8,
            window: r.read(16)? as u16,
        })
    }
}

impl Message for Credit {
    const NAME: &'static str = "punderworks.serial.Credit";
    const ID: u16 = 20641;
    const SIGNATURE: u64 = 0x7C83_E040_E66E_3D92;
}

// ---------------------------------------------------------------------------------------------
// 228 Configure

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct ConfigureRequest {
    pub port: u8,
    /// 0: leave it as it is.
    pub baud: u32,
    /// One of the `FORMAT_*` constants.
    pub format: u8,
}

impl Payload for ConfigureRequest {
    const MAX_SIZE: usize = 6;

    fn encode_bits(&self, w: &mut BitWriter<'_>, _tao: bool) {
        w.write(self.port as u64, 8);
        w.write(self.baud as u64, 32);
        w.write(self.format as u64, 8);
    }

    fn decode_bits(r: &mut BitReader<'_>, _tao: bool) -> Result<Self, DecodeError> {
        Ok(Self {
            port: r.read(8)? as u8,
            baud: r.read(32)? as u32,
            format: r.read(8)? as u8,
        })
    }
}

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct ConfigureResponse {
    pub result: u8,
    /// The baud rate now in use.
    pub baud: u32,
}

impl ConfigureResponse {
    pub const RESULT_OK: u8 = 0;
    pub const RESULT_NO_PORT: u8 = 1;
    pub const RESULT_BAD_BAUD: u8 = 2;
    pub const RESULT_BAD_FORMAT: u8 = 3;
}

impl Payload for ConfigureResponse {
    const MAX_SIZE: usize = 5;

    fn encode_bits(&self, w: &mut BitWriter<'_>, _tao: bool) {
        w.write(self.result as u64, 8);
        w.write(self.baud as u64, 32);
    }

    fn decode_bits(r: &mut BitReader<'_>, _tao: bool) -> Result<Self, DecodeError> {
        Ok(Self {
            result: r.read(8)? as u8,
            baud: r.read(32)? as u32,
        })
    }
}

pub struct Configure;

impl Service for Configure {
    const NAME: &'static str = "punderworks.serial.Configure";
    const ID: u8 = 228;
    const SIGNATURE: u64 = 0xB50B_1A20_DAA6_CC1B;
    type Request = ConfigureRequest;
    type Response = ConfigureResponse;
}

// ---------------------------------------------------------------------------------------------
// 229 GetPortInfo

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct GetPortInfoRequest {
    pub port: u8,
}

impl Payload for GetPortInfoRequest {
    const MAX_SIZE: usize = 1;

    fn encode_bits(&self, w: &mut BitWriter<'_>, _tao: bool) {
        w.write(self.port as u64, 8);
    }

    fn decode_bits(r: &mut BitReader<'_>, _tao: bool) -> Result<Self, DecodeError> {
        Ok(Self {
            port: r.read(8)? as u8,
        })
    }
}

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct GetPortInfoResponse {
    pub result: u8,
    /// One of the `PROFILE_*` constants. The table is frozen: values never change meaning.
    pub profile: u8,
    /// The baud rate in use now.
    pub baud: u32,
    /// In use now: one of the `FORMAT_*` constants.
    pub format: u8,
    /// The port's host; 0: none.
    pub host: u8,
    /// Printable ASCII, set by the builder; empty: none. The tail array.
    pub label: Bytes<32>,
}

impl GetPortInfoResponse {
    pub const MAX_LABEL: usize = 32;
    pub const RESULT_OK: u8 = 0;
    /// The other fields are 0 and the label is empty.
    pub const RESULT_NO_PORT: u8 = 1;
    /// Baud and format set by the builder.
    pub const PROFILE_CUSTOM: u8 = 0;
    /// AstroPixels / AstroPixelsPlus dome lighting.
    pub const PROFILE_ASTROPIXELS: u8 = 1;
    /// PSI Pro Connected.
    pub const PROFILE_PSI_PRO: u8 = 2;
    /// Pololu Maestro servo controller.
    pub const PROFILE_MAESTRO: u8 = 3;
    /// Human Cyborg Relations (HCR) Vocalizer.
    pub const PROFILE_HCR: u8 = 4;
}

impl Payload for GetPortInfoResponse {
    /// As dronecan_dsdlc counts it, with the 6-bit prefix a nested copy would carry.
    const MAX_SIZE: usize = 41;

    fn encode_bits(&self, w: &mut BitWriter<'_>, tao: bool) {
        w.write(self.result as u64, 8);
        w.write(self.profile as u64, 8);
        w.write(self.baud as u64, 32);
        w.write(self.format as u64, 8);
        w.write(self.host as u64, 8);
        self.label.encode_bits(w, len_bits(Self::MAX_LABEL), tao);
    }

    fn decode_bits(r: &mut BitReader<'_>, tao: bool) -> Result<Self, DecodeError> {
        Ok(Self {
            result: r.read(8)? as u8,
            profile: r.read(8)? as u8,
            baud: r.read(32)? as u32,
            format: r.read(8)? as u8,
            host: r.read(8)? as u8,
            label: Bytes::decode_bits(r, len_bits(Self::MAX_LABEL), tao)?,
        })
    }
}

pub struct GetPortInfo;

impl Service for GetPortInfo {
    const NAME: &'static str = "punderworks.serial.GetPortInfo";
    const ID: u8 = 229;
    const SIGNATURE: u64 = 0x9D0A_BEB0_4D1E_4DD4;
    type Request = GetPortInfoRequest;
    type Response = GetPortInfoResponse;
}
