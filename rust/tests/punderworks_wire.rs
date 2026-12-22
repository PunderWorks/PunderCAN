//! The PunderWorks types that the C++ library had before the Rust crate (serial, Safety, Text,
//! audio), checked byte for byte against the C encoder: each expected payload below is what the
//! dronecan_dsdlc code in `../src/dronecan` produces for the same values. Each also round-trips,
//! and its tail array stops at its DSDL bound.

use pundercan::dronecan::bits::{BitReader, BitWriter};
use pundercan::dronecan::types::punderworks::{audio, command, protocol, serial};
use pundercan::dronecan::types::{Bytes, Payload};

fn wire<T: Payload + PartialEq + core::fmt::Debug>(value: &T, expected: &[u8]) {
    let mut buf = vec![0u8; T::MAX_SIZE];
    let n = value.encode(&mut buf).expect("fits MAX_SIZE");
    assert_eq!(&buf[..n], expected, "{value:?}");
    assert_eq!(&T::decode(expected).expect("decodes"), value);
}

/// A full tail array encodes within MAX_SIZE, one byte more fails to decode, and a nested copy
/// (with its length prefix) fills MAX_SIZE exactly.
fn bounded<T: Payload + PartialEq + core::fmt::Debug>(full: &T) {
    let mut buf = vec![0u8; T::MAX_SIZE + 1];
    let n = full.encode(&mut buf).expect("fits MAX_SIZE");
    assert!(n < T::MAX_SIZE);
    assert_eq!(&T::decode(&buf[..n]).unwrap(), full);
    assert!(
        T::decode(&buf[..n + 1]).is_err(),
        "one byte over the bound decodes"
    );
    let mut nested = vec![0u8; T::MAX_SIZE];
    let mut w = BitWriter::new(&mut nested);
    full.encode_bits(&mut w, false);
    assert_eq!(w.finish(), Some(T::MAX_SIZE));
    assert_eq!(
        &T::decode_bits(&mut BitReader::new(&nested), false).unwrap(),
        full
    );
}

#[test]
fn serial_types_match_c() {
    wire(
        &serial::Data {
            peer: 10,
            port: 1,
            seq: 200,
            data: Bytes::from_slice(b"abc"),
        },
        &[0x0A, 0x01, 0xC8, 0x61, 0x62, 0x63],
    );
    wire(
        &serial::Credit {
            peer: 10,
            port: 2,
            next_seq: 7,
            window: 0x1234,
        },
        &[0x0A, 0x02, 0x07, 0x34, 0x12],
    );
    wire(
        &serial::ConfigureRequest {
            port: 1,
            baud: 115200,
            format: serial::FORMAT_8N2,
        },
        &[0x01, 0x00, 0xC2, 0x01, 0x00, 0x03],
    );
    wire(
        &serial::ConfigureResponse {
            result: serial::ConfigureResponse::RESULT_BAD_BAUD,
            baud: 9600,
        },
        &[0x02, 0x80, 0x25, 0x00, 0x00],
    );
    wire(&serial::GetPortInfoRequest { port: 3 }, &[0x03]);
    wire(
        &serial::GetPortInfoResponse {
            result: serial::GetPortInfoResponse::RESULT_OK,
            profile: serial::GetPortInfoResponse::PROFILE_HCR,
            baud: 9600,
            format: serial::FORMAT_8E1,
            host: 10,
            label: Bytes::from_slice(b"Dome"),
        },
        &[
            0x00, 0x04, 0x80, 0x25, 0x00, 0x00, 0x01, 0x0A, 0x44, 0x6F, 0x6D, 0x65,
        ],
    );
    bounded(&serial::Data {
        data: Bytes::from_slice(&[0x55; 64]),
        ..Default::default()
    });
    bounded(&serial::GetPortInfoResponse {
        label: Bytes::from_slice(&[b'L'; 32]),
        ..Default::default()
    });
}

#[test]
fn safety_matches_c() {
    wire(
        &protocol::Safety {
            stopped: protocol::Safety::GROUP_DRIVE | protocol::Safety::GROUP_BODY,
            reason: protocol::Safety::REASON_REMOTE_LOST,
            timeout_ms: 500,
        },
        &[0x05, 0x02, 0xF4, 0x01],
    );
}

#[test]
fn text_matches_c() {
    wire(
        &command::TextRequest {
            text: Bytes::from_slice(b"dome?"),
        },
        &[0x64, 0x6F, 0x6D, 0x65, 0x3F],
    );
    wire(
        &command::TextResponse {
            result: command::TextResponse::RESULT_UNKNOWN,
            reply: Bytes::from_slice(b"no"),
        },
        &[0x01, 0x6E, 0x6F],
    );
    bounded(&command::TextRequest {
        text: Bytes::from_slice(&[b't'; 120]),
    });
    bounded(&command::TextResponse {
        result: 0,
        reply: Bytes::from_slice(&[b'r'; 100]),
    });
    // An empty request is an empty payload.
    wire(&command::TextRequest::default(), &[]);
}

#[test]
fn audio_matches_c() {
    wire(
        &audio::Status {
            state: audio::Status::STATE_PLAYING,
            muted: true,
            finished_reason: audio::Status::REASON_INTERRUPTED,
            volume: 80,
            queued: 2,
            playing_node: 21,
            playing_token: 7,
            finished_node: 20,
            finished_token: 6,
        },
        &[0x6C, 0x50, 0x02, 0x15, 0x07, 0x14, 0x06],
    );
    wire(
        &audio::PlayRequest {
            flags: audio::PlayRequest::FLAG_QUEUE,
            token: 9,
            name: Bytes::from_slice(b"beep/1"),
        },
        &[0x01, 0x09, 0x62, 0x65, 0x65, 0x70, 0x2F, 0x31],
    );
    wire(
        &audio::PlayResponse {
            result: audio::PlayResponse::RESULT_QUEUE_FULL,
        },
        &[0x03],
    );
    wire(
        &audio::ControlRequest {
            op: audio::ControlRequest::OP_SET_VOLUME,
            value: 55,
        },
        &[0x02, 0x37],
    );
    wire(&audio::ControlResponse { ok: true }, &[0x80]);
    bounded(&audio::PlayRequest {
        name: Bytes::from_slice(&[b'n'; 48]),
        ..Default::default()
    });
}
