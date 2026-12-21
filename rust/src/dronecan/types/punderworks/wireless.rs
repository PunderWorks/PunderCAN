//! `punderworks.wireless`: the WirelessCAN types, defined in `../dsdl/punderworks/wireless/`.

use super::super::{Message, Payload, len_bits};
use crate::dronecan::bits::{BitReader, BitWriter, DecodeError};

// ---------------------------------------------------------------------------------------------
// Peer (nested only, no ID)

/// One peer of a node's ESP-NOW network, as [`LinkStatus`] reports it.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Peer {
    /// From the peer's HELLO; 0 if it has none.
    pub node_id: u8,
    /// [`Peer::ROLE_GATEWAY`] and the others: WirelessCAN's HELLO role byte, permanent once shipped.
    pub role: u8,
    /// Of the last packet received from it.
    pub rssi_dbm: i8,
    /// Saturates at 65535, which means "long ago", not a wrap.
    pub last_heard_ms: u16,
    pub packets_rx: u32,
    /// Sequence gaps.
    pub packets_lost: u32,
    pub packets_duplicate: u32,
}

impl Peer {
    /// The peer's full DSDL name, for its signature (nested in [`LinkStatus`]).
    pub const NAME: &'static str = "punderworks.wireless.Peer";
    pub const SIGNATURE: u64 = 0x6702_4B78_EF56_A7EF;
    /// CAN wire and air.
    pub const ROLE_GATEWAY: u8 = 0;
    /// Air only, a full node (client library, node mode).
    pub const ROLE_AIR_NODE: u8 = 1;
    /// Air only, receives everything (client library, monitor mode).
    pub const ROLE_MONITOR: u8 = 2;
}

impl Payload for Peer {
    const MAX_SIZE: usize = 17;

    fn encode_bits(&self, w: &mut BitWriter<'_>, _tao: bool) {
        w.write(self.node_id as u64, 8);
        w.write(self.role as u64, 8);
        w.write(self.rssi_dbm as u8 as u64, 8);
        w.write(self.last_heard_ms as u64, 16);
        w.write(self.packets_rx as u64, 32);
        w.write(self.packets_lost as u64, 32);
        w.write(self.packets_duplicate as u64, 32);
    }

    fn decode_bits(r: &mut BitReader<'_>, _tao: bool) -> Result<Self, DecodeError> {
        Ok(Self {
            node_id: r.read(8)? as u8,
            role: r.read(8)? as u8,
            rssi_dbm: r.read_signed(8)? as i8,
            last_heard_ms: r.read(16)? as u16,
            packets_rx: r.read(32)? as u32,
            packets_lost: r.read(32)? as u32,
            packets_duplicate: r.read(32)? as u32,
        })
    }
}

/// `Peer[<=6]`: fixed storage, variable length.
#[derive(Clone, Copy, Debug, Default)]
pub struct Peers {
    len: usize,
    items: [Peer; Peers::MAX],
}

impl Peers {
    pub const MAX: usize = 6;

    pub const fn new() -> Self {
        Self {
            len: 0,
            items: [Peer {
                node_id: 0,
                role: 0,
                rssi_dbm: 0,
                last_heard_ms: 0,
                packets_rx: 0,
                packets_lost: 0,
                packets_duplicate: 0,
            }; Peers::MAX],
        }
    }

    /// Up to [`Peers::MAX`] of `peers`; the rest are left out.
    pub fn from_slice(peers: &[Peer]) -> Self {
        let mut p = Self::new();
        for &peer in peers.iter().take(Self::MAX) {
            p.push(peer);
        }
        p
    }

    /// Adds a peer; false, changing nothing, when full.
    pub fn push(&mut self, peer: Peer) -> bool {
        if self.len >= Self::MAX {
            return false;
        }
        self.items[self.len] = peer;
        self.len += 1;
        true
    }

    pub fn as_slice(&self) -> &[Peer] {
        &self.items[..self.len]
    }

    pub fn len(&self) -> usize {
        self.len
    }

    pub fn is_empty(&self) -> bool {
        self.len == 0
    }
}

impl PartialEq for Peers {
    fn eq(&self, other: &Self) -> bool {
        self.as_slice() == other.as_slice()
    }
}

impl Eq for Peers {}

// ---------------------------------------------------------------------------------------------
// 20700 LinkStatus

/// Published by each WirelessCAN gateway (and any ESP-NOW air node) once a second, priority 24.
/// Counters are since boot and wrap.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct LinkStatus {
    /// CAN frames this node sent over ESP-NOW.
    pub frames_to_air: u32,
    /// CAN frames this node received over ESP-NOW.
    pub frames_from_air: u32,
    /// Frames from the air dropped because the wire transmit queue was full.
    pub wire_tx_dropped: u32,
    /// ESP-NOW unicasts not acknowledged after the radio's retries.
    pub air_tx_failed: u32,
    /// Frames from the wire matching one this node put on the wire from the air in the last
    /// 50 ms: another gateway is on the same wire.
    pub loop_suspect: u16,
    /// Wi-Fi channel in use.
    pub channel: u8,
    /// The tail array: no length prefix at top level.
    pub peers: Peers,
}

impl Payload for LinkStatus {
    /// As dronecan_dsdlc counts it, with the 3-bit prefix a nested copy would carry: at top level
    /// a full message is 121 bytes (18 frames).
    const MAX_SIZE: usize = 122;

    fn encode_bits(&self, w: &mut BitWriter<'_>, tao: bool) {
        w.write(self.frames_to_air as u64, 32);
        w.write(self.frames_from_air as u64, 32);
        w.write(self.wire_tx_dropped as u64, 32);
        w.write(self.air_tx_failed as u64, 32);
        w.write(self.loop_suspect as u64, 16);
        w.write(self.channel as u64, 8);
        if !tao {
            w.write(self.peers.len() as u64, len_bits(Peers::MAX));
        }
        for p in self.peers.as_slice() {
            p.encode_bits(w, false);
        }
    }

    fn decode_bits(r: &mut BitReader<'_>, tao: bool) -> Result<Self, DecodeError> {
        let mut m = Self {
            frames_to_air: r.read(32)? as u32,
            frames_from_air: r.read(32)? as u32,
            wire_tx_dropped: r.read(32)? as u32,
            air_tx_failed: r.read(32)? as u32,
            loop_suspect: r.read(16)? as u16,
            channel: r.read(8)? as u8,
            peers: Peers::new(),
        };
        if tao {
            // Elements of 8 bits or more: decode while a whole byte is left (as dronecan_dsdlc).
            while r.remaining_bits() >= 8 {
                let p = Peer::decode_bits(r, false)?;
                if !m.peers.push(p) {
                    return Err(DecodeError::ArrayTooLong);
                }
            }
        } else {
            let n = r.read(len_bits(Peers::MAX))? as usize;
            if n > Peers::MAX {
                return Err(DecodeError::ArrayTooLong);
            }
            for _ in 0..n {
                m.peers.push(Peer::decode_bits(r, false)?);
            }
        }
        Ok(m)
    }
}

impl Message for LinkStatus {
    const NAME: &'static str = "punderworks.wireless.LinkStatus";
    const ID: u16 = 20700;
    const SIGNATURE: u64 = 0x9374_1448_FD13_75F5;
}

#[cfg(test)]
mod tests {
    use super::*;

    fn full() -> LinkStatus {
        let mut peers = Peers::new();
        for i in 0..6u8 {
            assert!(peers.push(Peer {
                node_id: 40 + i,
                role: i % 3,
                rssi_dbm: -40 - (i as i8) * 10,
                last_heard_ms: if i == 5 { 65535 } else { i as u16 * 100 },
                packets_rx: 1000 * i as u32,
                packets_lost: i as u32,
                packets_duplicate: 0x8000_0000 + i as u32,
            }));
        }
        LinkStatus {
            frames_to_air: 0xDEAD_BEEF,
            frames_from_air: 12345,
            wire_tx_dropped: 3,
            air_tx_failed: 4,
            loop_suspect: 0xFFFF,
            channel: 11,
            peers,
        }
    }

    #[test]
    fn a_full_message_is_121_bytes_and_round_trips() {
        let m = full();
        let mut buf = [0u8; LinkStatus::MAX_SIZE];
        let len = m.encode(&mut buf).unwrap();
        assert_eq!(len, 121);
        assert_eq!(LinkStatus::decode(&buf[..len]), Ok(m));
        let got = LinkStatus::decode(&buf[..len]).unwrap();
        let p = &got.peers.as_slice()[5];
        assert_eq!((p.rssi_dbm, p.last_heard_ms, p.role), (-90, 65535, 2));
    }

    #[test]
    fn no_peers_is_the_fixed_part() {
        let m = LinkStatus {
            peers: Peers::new(),
            ..full()
        };
        let mut buf = [0u8; LinkStatus::MAX_SIZE];
        let len = m.encode(&mut buf).unwrap();
        assert_eq!(len, 19);
        assert_eq!(LinkStatus::decode(&buf[..len]), Ok(m));
    }

    #[test]
    fn too_many_or_partial_peers_fail() {
        let m = full();
        let mut buf = [0u8; LinkStatus::MAX_SIZE + 17];
        let len = m.encode(&mut buf).unwrap();
        // A seventh peer's worth of bytes.
        assert!(LinkStatus::decode(&buf[..len + 17]).is_err());
        // Half a peer.
        assert!(LinkStatus::decode(&buf[..len - 8]).is_err());
    }

    #[test]
    fn nested_it_carries_a_length_prefix() {
        let m = full();
        let mut buf = [0u8; LinkStatus::MAX_SIZE];
        let mut w = BitWriter::new(&mut buf);
        m.encode_bits(&mut w, false);
        let len = w.finish().unwrap();
        assert_eq!(len, LinkStatus::MAX_SIZE);
        let mut r = BitReader::new(&buf[..len]);
        assert_eq!(LinkStatus::decode_bits(&mut r, false), Ok(m));
    }

    #[test]
    fn peers_cap_at_six() {
        let mut p = Peers::from_slice(&[Peer::default(); 8]);
        assert_eq!(p.len(), Peers::MAX);
        assert!(!p.push(Peer::default()));
        assert!(!p.is_empty());
        assert!(Peers::default().is_empty());
        assert_eq!(Peer::ROLE_MONITOR, 2);
    }
}
