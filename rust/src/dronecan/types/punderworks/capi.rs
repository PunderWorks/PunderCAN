//! `punderworks.capi`: the CAPI (Capabilities API) exchange, defined in
//! `../dsdl/punderworks/capi/`. One CAPI text line per call; PunderCAN doesn't parse the lines (the
//! format is CapabilitiesAPI's). See `../docs/design.md`, "CAPI exchange", for the rules: index 0
//! runs the request and returns reply line 0, index N returns reply line N, a write runs only at
//! index 0, and callers never resend.

use super::super::{Bytes, Payload, Service, len_bits};
use crate::dronecan::bits::{BitReader, BitWriter, DecodeError};

// ---------------------------------------------------------------------------------------------
// 243 Exchange

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct ExchangeRequest {
    /// Which reply line to return; 0 runs the request.
    pub index: u8,
    /// The request line: printable ASCII, checksum included, no line ending. The tail array: no
    /// length prefix at top level.
    pub line: Bytes<63>,
}

impl ExchangeRequest {
    pub const MAX_LINE: usize = 63;
}

impl Payload for ExchangeRequest {
    /// As dronecan_dsdlc counts it, with the 6-bit prefix a nested copy would carry: at top level
    /// a full request is 64 bytes.
    const MAX_SIZE: usize = 65;

    fn encode_bits(&self, w: &mut BitWriter<'_>, tao: bool) {
        w.write(self.index as u64, 8);
        self.line.encode_bits(w, len_bits(Self::MAX_LINE), tao);
    }

    fn decode_bits(r: &mut BitReader<'_>, tao: bool) -> Result<Self, DecodeError> {
        Ok(Self {
            index: r.read(8)? as u8,
            line: Bytes::decode_bits(r, len_bits(Self::MAX_LINE), tao)?,
        })
    }
}

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct ExchangeResponse {
    /// True if the reply has a line after this one.
    pub more: bool,
    /// One reply line, checksum included, no line ending; empty means no reply (where serial would
    /// stay silent). The tail array: no length prefix at top level.
    pub line: Bytes<179>,
}

impl ExchangeResponse {
    pub const MAX_LINE: usize = 179;
}

impl Payload for ExchangeResponse {
    /// As dronecan_dsdlc counts it, with the 8-bit prefix a nested copy would carry: at top level
    /// a full reply is 180 bytes (26 frames).
    const MAX_SIZE: usize = 181;

    fn encode_bits(&self, w: &mut BitWriter<'_>, tao: bool) {
        w.write_bool(self.more);
        w.skip(7);
        self.line.encode_bits(w, len_bits(Self::MAX_LINE), tao);
    }

    fn decode_bits(r: &mut BitReader<'_>, tao: bool) -> Result<Self, DecodeError> {
        let more = r.read_bool()?;
        r.skip(7)?;
        Ok(Self {
            more,
            line: Bytes::decode_bits(r, len_bits(Self::MAX_LINE), tao)?,
        })
    }
}

pub struct Exchange;

impl Service for Exchange {
    const NAME: &'static str = "punderworks.capi.Exchange";
    const ID: u8 = 243;
    const SIGNATURE: u64 = 0x09E3_25B6_4DB7_F950;
    type Request = ExchangeRequest;
    type Response = ExchangeResponse;
}

#[cfg(test)]
mod tests {
    use super::super::super::test_util::round_trip;
    use super::*;
    use crate::dronecan::frame::Header;
    use crate::dronecan::tx::frames;

    #[test]
    fn a_request_is_its_index_then_the_line() {
        let r = ExchangeRequest {
            index: 2,
            line: Bytes::from_slice(b"AB"),
        };
        assert_eq!(round_trip(&r), [2, b'A', b'B']);
        let full = ExchangeRequest {
            index: 0,
            line: Bytes::from_slice(&[b'x'; 63]),
        };
        assert_eq!(round_trip(&full).len(), 64);
        // A 64th byte doesn't fit.
        let mut long = [b'x'; 65];
        long[0] = 0;
        assert!(ExchangeRequest::decode(&long).is_err());
    }

    #[test]
    fn a_reply_is_more_then_the_line() {
        let r = ExchangeResponse {
            more: true,
            line: Bytes::from_slice(b"ok"),
        };
        assert_eq!(round_trip(&r), [0x80, b'o', b'k']);
        let empty = ExchangeResponse::default();
        assert_eq!(round_trip(&empty), [0x00]);
        assert!(ExchangeResponse::decode(&[]).is_err());
    }

    #[test]
    fn the_longest_reply_is_180_bytes_in_26_frames() {
        let r = ExchangeResponse {
            more: false,
            line: Bytes::from_slice(&[b'y'; 179]),
        };
        let bytes = round_trip(&r);
        assert_eq!(bytes.len(), 180);
        let req = Header::request(16, Exchange::ID, 10, 21);
        let n = frames(&Header::response_to(&req), 0, Exchange::SIGNATURE, &bytes).count();
        assert_eq!(n, 26);
        let mut too_long = bytes.clone();
        too_long.push(b'y');
        assert!(ExchangeResponse::decode(&too_long).is_err());
    }

    #[test]
    fn nested_lines_carry_a_length_prefix() {
        let r = ExchangeResponse {
            more: true,
            line: Bytes::from_slice(&[b'z'; 179]),
        };
        let mut buf = [0u8; ExchangeResponse::MAX_SIZE];
        let mut w = BitWriter::new(&mut buf);
        r.encode_bits(&mut w, false);
        assert_eq!(w.finish(), Some(ExchangeResponse::MAX_SIZE));
        let mut rd = BitReader::new(&buf);
        assert_eq!(ExchangeResponse::decode_bits(&mut rd, false), Ok(r));

        let q = ExchangeRequest {
            index: 1,
            line: Bytes::from_slice(&[b'q'; 63]),
        };
        let mut buf = [0u8; ExchangeRequest::MAX_SIZE];
        let mut w = BitWriter::new(&mut buf);
        q.encode_bits(&mut w, false);
        assert_eq!(w.finish(), Some(ExchangeRequest::MAX_SIZE));
        let mut rd = BitReader::new(&buf);
        assert_eq!(ExchangeRequest::decode_bits(&mut rd, false), Ok(q));
    }
}
