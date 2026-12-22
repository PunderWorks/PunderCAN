//! The PunderWorks update marker (`../docs/design.md`, "Rollback"): written just before a board
//! switches to an image it received over CAN, so the new image knows it came over CAN and which
//! node sent it.
//!
//! Each board keeps it alone in a flash sector of its own choosing that survives every kind of
//! reset (DroidPowerSense: 0xB000, the third sector of its `nvs` partition). Writing it means
//! erasing that sector and programming [`Marker::encode`]; clearing it means erasing the sector.
//! An erased sector reads as no marker.

use crate::crc32::crc32;

/// Bytes [`Marker::encode`] writes and [`Marker::decode`] reads.
pub const SIZE: usize = 16;

/// "DPUM": the marker started in DroidPowerSense. It stays, so an image updated across the move
/// to this crate keeps its marker.
const MAGIC: [u8; 4] = *b"DPUM";

/// The slot an update wrote and the node that sent it.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Marker {
    /// Flash address of the OTA slot the new image was written to.
    pub slot_address: u32,
    /// The node to hear from before confirming: `BeginFirmwareUpdate`'s `source_node_id`, or the
    /// node that sent the request when that is 0.
    pub source_node: u8,
}

impl Marker {
    /// Layout: magic "DPUM", slot address (u32 LE), source node, 3 zero bytes, CRC-32 of the
    /// first 12 bytes (u32 LE).
    pub fn encode(&self) -> [u8; SIZE] {
        let mut b = [0u8; SIZE];
        b[..4].copy_from_slice(&MAGIC);
        b[4..8].copy_from_slice(&self.slot_address.to_le_bytes());
        b[8] = self.source_node;
        let crc = crc32(&b[..12]);
        b[12..].copy_from_slice(&crc.to_le_bytes());
        b
    }

    /// The marker in `bytes` (at least [`SIZE`] long), or `None` for erased flash, a torn write
    /// or anything else that isn't a whole marker.
    pub fn decode(bytes: &[u8]) -> Option<Self> {
        let b = bytes.get(..SIZE)?;
        if b[..4] != MAGIC || b[9..12] != [0; 3] {
            return None;
        }
        if crc32(&b[..12]).to_le_bytes() != b[12..16] {
            return None;
        }
        let source_node = b[8];
        if !(1..=127).contains(&source_node) {
            return None;
        }
        Some(Self {
            slot_address: u32::from_le_bytes(b[4..8].try_into().ok()?),
            source_node,
        })
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    const M: Marker = Marker {
        slot_address: 0x20_0000,
        source_node: 10,
    };

    #[test]
    fn round_trips() {
        assert_eq!(Marker::decode(&M.encode()), Some(M));
        // A whole sector read decodes from its start.
        let mut sector = vec![0xFF; 0x1000];
        sector[..SIZE].copy_from_slice(&M.encode());
        assert_eq!(Marker::decode(&sector), Some(M));
    }

    /// The bytes the C++ `UpdateMarker` writes for the same marker (test/test_esp_image).
    #[test]
    fn matches_the_cpp_bytes() {
        assert_eq!(
            M.encode(),
            [
                0x44, 0x50, 0x55, 0x4D, 0x00, 0x00, 0x20, 0x00, 0x0A, 0x00, 0x00, 0x00, 0xCA, 0xDB,
                0xFF, 0x28
            ]
        );
    }

    #[test]
    fn erased_or_short_is_none() {
        assert_eq!(Marker::decode(&[0xFF; SIZE]), None);
        assert_eq!(Marker::decode(&M.encode()[..SIZE - 1]), None);
    }

    #[test]
    fn any_flipped_bit_is_none() {
        let good = M.encode();
        for byte in 0..SIZE {
            for bit in 0..8 {
                let mut b = good;
                b[byte] ^= 1 << bit;
                assert_eq!(Marker::decode(&b), None, "byte {byte} bit {bit}");
            }
        }
    }

    #[test]
    fn rejects_an_impossible_source_node() {
        for node in [0, 128, 255] {
            let m = Marker {
                source_node: node,
                ..M
            };
            assert_eq!(Marker::decode(&m.encode()), None, "node {node}");
        }
    }
}
