//! Frames waiting for the bus, highest priority first.
//!
//! The Rust side of libcanard's transmit queue: a node queues whole transfers here and moves them
//! to the bus until it refuses one. Frames are kept in CAN arbitration order (lower identifier
//! first), first in first out among equal identifiers, so the frames of one transfer stay in
//! order. A transfer is queued whole or not at all.

use super::frame::{Frame, Header};
use super::tx::frames;

/// Frames a transfer of `payload_len` bytes takes: one holds 7 payload bytes and the tail byte,
/// and a multi-frame transfer adds a 2-byte CRC (as C++ `Node::framesFor`).
pub fn frames_for(payload_len: usize) -> usize {
    if payload_len <= 7 {
        1
    } else {
        (payload_len + 2).div_ceil(7)
    }
}

/// How full a queue is, in frames.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct QueueStats {
    pub capacity: u16,
    pub used: u16,
    pub peak: u16,
}

/// Up to `N` frames.
pub struct TxQueue<const N: usize> {
    frames: [Frame; N],
    len: usize,
    peak: usize,
}

const EMPTY: Frame = Frame {
    id: 0,
    data: [0; 8],
    len: 0,
};

impl<const N: usize> Default for TxQueue<N> {
    fn default() -> Self {
        Self::new()
    }
}

impl<const N: usize> TxQueue<N> {
    pub const fn new() -> Self {
        Self {
            frames: [EMPTY; N],
            len: 0,
            peak: 0,
        }
    }

    /// Queues every frame of one transfer. False, queueing nothing, when they don't all fit.
    pub fn push_transfer(
        &mut self,
        header: &Header,
        transfer_id: u8,
        signature: u64,
        payload: &[u8],
    ) -> bool {
        if frames_for(payload.len()) > N - self.len {
            return false;
        }
        for frame in frames(header, transfer_id, signature, payload) {
            self.insert(frame);
        }
        self.peak = self.peak.max(self.len);
        true
    }

    fn insert(&mut self, frame: Frame) {
        let at = self.frames[..self.len]
            .iter()
            .position(|f| f.id > frame.id)
            .unwrap_or(self.len);
        self.frames.copy_within(at..self.len, at + 1);
        self.frames[at] = frame;
        self.len += 1;
    }

    /// The frame to send next.
    pub fn peek(&self) -> Option<&Frame> {
        self.frames[..self.len].first()
    }

    /// Drops the frame [`peek`](Self::peek) returned, once the bus has taken it.
    pub fn pop(&mut self) {
        if self.len > 0 {
            self.frames.copy_within(1..self.len, 0);
            self.len -= 1;
        }
    }

    pub fn clear(&mut self) {
        self.len = 0;
    }

    pub fn len(&self) -> usize {
        self.len
    }

    pub fn is_empty(&self) -> bool {
        self.len == 0
    }

    pub fn free(&self) -> usize {
        N - self.len
    }

    pub fn stats(&self) -> QueueStats {
        QueueStats {
            capacity: N as u16,
            used: self.len as u16,
            peak: self.peak as u16,
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::dronecan::frame::priority;

    fn drain<const N: usize>(q: &mut TxQueue<N>) -> Vec<Frame> {
        let mut out = Vec::new();
        while let Some(f) = q.peek() {
            out.push(*f);
            q.pop();
        }
        out
    }

    #[test]
    fn frames_for_a_payload() {
        assert_eq!(frames_for(0), 1);
        assert_eq!(frames_for(7), 1);
        assert_eq!(frames_for(8), 2);
        assert_eq!(frames_for(12), 2);
        assert_eq!(frames_for(13), 3);
        assert_eq!(frames_for(377), 55);
    }

    #[test]
    fn highest_priority_first_and_transfers_in_order() {
        let mut q = TxQueue::<16>::new();
        let low = Header::message(priority::LOW, 341, 10);
        let high = Header::message(priority::HIGH, 20000, 10);
        assert!(q.push_transfer(&low, 0, 0, &[1, 2, 3]));
        let long: Vec<u8> = (0..20).collect();
        assert!(q.push_transfer(&high, 5, 0x1234, &long));
        assert!(q.push_transfer(&high, 6, 0, &[9]));
        let out = drain(&mut q);
        assert_eq!(out.len(), 6);
        // The four frames of the long transfer, then the later one of the same ID, then low.
        assert!(out[..5].iter().all(|f| f.id == high.can_id()));
        assert_eq!(out[0].tail().unwrap().transfer_id, 5);
        assert!(out[0].tail().unwrap().start && out[3].tail().unwrap().end);
        assert_eq!(out[4].tail().unwrap().transfer_id, 6);
        assert_eq!(out[5].id, low.can_id());
        assert_eq!(q.stats().peak, 6);
    }

    #[test]
    fn a_transfer_that_does_not_fit_queues_nothing() {
        let mut q = TxQueue::<3>::new();
        let h = Header::message(priority::MEDIUM, 1, 10);
        assert!(q.push_transfer(&h, 0, 0, &[1]));
        assert!(!q.push_transfer(&h, 1, 0, &[0; 14]));
        assert_eq!(q.len(), 1);
        assert!(q.push_transfer(&h, 1, 0, &[0; 12]));
        assert_eq!(q.free(), 0);
        q.clear();
        assert!(q.is_empty());
        q.pop();
        assert_eq!(
            q.stats(),
            QueueStats {
                capacity: 3,
                used: 0,
                peak: 3
            }
        );
    }
}
