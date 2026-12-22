//! `punderworks.command`: text commands, defined in `../dsdl/punderworks/command/`. A board's own
//! command strings, one per call, never resent. See `../docs/design.md`, "Text commands".

use super::super::{Bytes, Payload, Service, len_bits};
use crate::dronecan::bits::{BitReader, BitWriter, DecodeError};

// ---------------------------------------------------------------------------------------------
// 232 Text

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct TextRequest {
    /// UTF-8, no line ending. The tail array: no length prefix at top level.
    pub text: Bytes<120>,
}

impl TextRequest {
    pub const MAX_TEXT: usize = 120;
}

impl Payload for TextRequest {
    /// As dronecan_dsdlc counts it, with the 7-bit prefix a nested copy would carry.
    const MAX_SIZE: usize = 121;

    fn encode_bits(&self, w: &mut BitWriter<'_>, tao: bool) {
        self.text.encode_bits(w, len_bits(Self::MAX_TEXT), tao);
    }

    fn decode_bits(r: &mut BitReader<'_>, tao: bool) -> Result<Self, DecodeError> {
        Ok(Self {
            text: Bytes::decode_bits(r, len_bits(Self::MAX_TEXT), tao)?,
        })
    }
}

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct TextResponse {
    pub result: u8,
    /// Optional text answer, for queries. The tail array.
    pub reply: Bytes<100>,
}

impl TextResponse {
    pub const MAX_REPLY: usize = 100;
    pub const RESULT_OK: u8 = 0;
    /// Not a command this board knows.
    pub const RESULT_UNKNOWN: u8 = 1;
    /// Can't run it now.
    pub const RESULT_BUSY: u8 = 2;
    /// Not allowed now (e.g. motion while Safety says stop).
    pub const RESULT_REFUSED: u8 = 3;
    /// A known command with a bad argument.
    pub const RESULT_INVALID: u8 = 4;
}

impl Payload for TextResponse {
    /// As dronecan_dsdlc counts it, with the 7-bit prefix a nested copy would carry.
    const MAX_SIZE: usize = 102;

    fn encode_bits(&self, w: &mut BitWriter<'_>, tao: bool) {
        w.write(self.result as u64, 8);
        self.reply.encode_bits(w, len_bits(Self::MAX_REPLY), tao);
    }

    fn decode_bits(r: &mut BitReader<'_>, tao: bool) -> Result<Self, DecodeError> {
        Ok(Self {
            result: r.read(8)? as u8,
            reply: Bytes::decode_bits(r, len_bits(Self::MAX_REPLY), tao)?,
        })
    }
}

pub struct Text;

impl Service for Text {
    const NAME: &'static str = "punderworks.command.Text";
    const ID: u8 = 232;
    const SIGNATURE: u64 = 0x8A44_332C_DE1B_1050;
    type Request = TextRequest;
    type Response = TextResponse;
}
