//! Requests to other nodes' services: one pending slot per call, matched to its response by
//! (source, service, transfer ID), with per-call retries and timeouts. The Rust side of C++
//! `Client`; a [`Node`](super::node_core::Node) owns one.
//!
//! Where the C++ client runs a callback, this one reports how each call ended: the
//! [`Done`] values its methods return, which the node turns into events.

use super::frame::{Header, priority};
use super::transfer_ids::TransferIds;
use super::tx_queue::TxQueue;
use super::types::Service;

/// A call in flight. Never 0.
pub type CallHandle = u16;

/// A request to send.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct CallSpec {
    pub dest: u8,
    pub service_id: u8,
    pub signature: u64,
    pub priority: u8,
    /// More than 1 only for idempotent reads, never for writes or commands: a resent write whose
    /// first reply was only late would run twice.
    pub tries: u8,
    /// Per try.
    pub timeout_ms: u32,
}

impl CallSpec {
    /// One try of service `S` on node `dest`, priority medium, 1 s timeout.
    pub fn to<S: Service>(dest: u8) -> Self {
        Self {
            dest,
            service_id: S::ID,
            signature: S::SIGNATURE,
            priority: priority::MEDIUM,
            tries: 1,
            timeout_ms: 1000,
        }
    }
}

/// How a call ended without a response.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum CallStatus {
    Timeout,
    Cancelled,
}

/// Who made a call: the application, or the node itself (GetNodeInfo for its table).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub(crate) enum Owner {
    App,
    NodeInfo,
}

/// A call that ended.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub(crate) struct Done {
    pub handle: CallHandle,
    pub owner: Owner,
    pub dest: u8,
    /// `None`: answered.
    pub status: Option<CallStatus>,
}

#[derive(Clone, Copy)]
struct Pending<const CAP: usize> {
    /// 0: free.
    handle: CallHandle,
    spec: CallSpec,
    owner: Owner,
    /// Of the latest try.
    tid: u8,
    tries_sent: u8,
    /// A retry that couldn't be queued yet.
    need_send: bool,
    sent_ms: u32,
    /// Payload kept for retries (tries > 1 only).
    len: usize,
    buf: [u8; CAP],
}

impl<const CAP: usize> Pending<CAP> {
    const FREE: Self = Self {
        handle: 0,
        spec: CallSpec {
            dest: 0,
            service_id: 0,
            signature: 0,
            priority: 0,
            tries: 0,
            timeout_ms: 0,
        },
        owner: Owner::App,
        tid: 0,
        tries_sent: 0,
        need_send: false,
        sent_ms: 0,
        len: 0,
        buf: [0; CAP],
    };
}

/// The calls ended by one [`Client`] step, at most `N`.
pub(crate) struct Ended<const N: usize> {
    done: [Option<Done>; N],
}

impl<const N: usize> Ended<N> {
    fn new() -> Self {
        Self { done: [None; N] }
    }

    pub fn iter(&self) -> impl Iterator<Item = Done> + '_ {
        self.done.iter().flatten().copied()
    }
}

/// `PENDING` calls at once, each keeping up to `CAP` payload bytes for retries, with transfer IDs
/// for `TIDS` (destination, service) pairs.
pub struct Client<const PENDING: usize, const CAP: usize, const TIDS: usize> {
    pending: [Pending<CAP>; PENDING],
    tids: TransferIds<TIDS>,
    next_handle: CallHandle,
}

/// What a client needs to queue a request: the queue and this node's ID.
pub(crate) struct Sender<'a, const TX: usize> {
    pub tx: &'a mut TxQueue<TX>,
    pub source: u8,
    pub now_ms: u32,
    /// Counts requests the queue had no room for.
    pub queue_full: &'a mut u32,
}

impl<const PENDING: usize, const CAP: usize, const TIDS: usize> Default
    for Client<PENDING, CAP, TIDS>
{
    fn default() -> Self {
        Self::new()
    }
}

impl<const PENDING: usize, const CAP: usize, const TIDS: usize> Client<PENDING, CAP, TIDS> {
    pub fn new() -> Self {
        Self {
            pending: [Pending::FREE; PENDING],
            tids: TransferIds::new(),
            next_handle: 0,
        }
    }

    /// Sends a request now. A call with tries > 1 keeps a copy of the payload to resend, which
    /// must fit `CAP`. Each try takes a new transfer ID, so a late reply to an earlier try, or to
    /// a call that already timed out, is dropped. `None` if it isn't sent: every slot is busy,
    /// the payload is too big to keep, or the queue is full.
    pub(crate) fn call<const TX: usize>(
        &mut self,
        spec: &CallSpec,
        payload: &[u8],
        owner: Owner,
        s: &mut Sender<'_, TX>,
    ) -> Option<CallHandle> {
        let tries = spec.tries.max(1);
        if tries > 1 && payload.len() > CAP {
            return None;
        }
        let i = self.pending.iter().position(|p| p.handle == 0)?;
        self.next_handle = self.next_handle.wrapping_add(1).max(1);
        let p = &mut self.pending[i];
        *p = Pending::FREE;
        p.spec = *spec;
        p.spec.tries = tries;
        p.owner = owner;
        if tries > 1 {
            p.len = payload.len();
            p.buf[..payload.len()].copy_from_slice(payload);
        }
        p.handle = self.next_handle;
        if !self.send(i, payload, s) {
            self.pending[i] = Pending::FREE;
            return None;
        }
        Some(self.next_handle)
    }

    pub fn pending(&self, handle: CallHandle) -> bool {
        self.find(handle).is_some()
    }

    fn find(&self, handle: CallHandle) -> Option<usize> {
        if handle == 0 {
            return None;
        }
        self.pending.iter().position(|p| p.handle == handle)
    }

    fn send<const TX: usize>(&mut self, i: usize, payload: &[u8], s: &mut Sender<'_, TX>) -> bool {
        let spec = self.pending[i].spec;
        let Some(tid) = self.tids.get(spec.dest, spec.service_id) else {
            return false;
        };
        let header = Header::request(spec.priority, spec.service_id, s.source, spec.dest);
        if !s
            .tx
            .push_transfer(&header, tid.value(), spec.signature, payload)
        {
            *s.queue_full += 1;
            return false;
        }
        let used = tid.take_next();
        let p = &mut self.pending[i];
        p.tid = used;
        p.tries_sent += 1;
        p.sent_ms = s.now_ms;
        p.need_send = false;
        true
    }

    fn resend<const TX: usize>(&mut self, i: usize, s: &mut Sender<'_, TX>) -> bool {
        let p = self.pending[i];
        self.send(i, &p.buf[..p.len], s)
    }

    fn finish(&mut self, i: usize, status: Option<CallStatus>) -> Done {
        let p = &self.pending[i];
        let done = Done {
            handle: p.handle,
            owner: p.owner,
            dest: p.spec.dest,
            status,
        };
        self.pending[i] = Pending::FREE;
        done
    }

    /// Resends calls whose try timed out and ends those out of tries.
    pub(crate) fn tick<const TX: usize>(&mut self, s: &mut Sender<'_, TX>) -> Ended<PENDING> {
        let mut ended = Ended::new();
        for i in 0..PENDING {
            let p = self.pending[i];
            if p.handle == 0 {
                continue;
            }
            let expired = s.now_ms.wrapping_sub(p.sent_ms) >= p.spec.timeout_ms;
            if p.need_send {
                // A retry waiting for room in the queue. It gets one timeout's worth of waiting
                // (sent_ms was set when it started to wait); after that the call gives up, so a
                // queue that stays full can't hold its slot forever.
                if !self.resend(i, s) && expired {
                    ended.done[i] = Some(self.finish(i, Some(CallStatus::Timeout)));
                }
                continue;
            }
            if !expired {
                continue;
            }
            if p.tries_sent < p.spec.tries {
                // Until it is queued, a reply to the old try doesn't count.
                self.pending[i].need_send = true;
                self.pending[i].sent_ms = s.now_ms;
                self.resend(i, s);
            } else {
                ended.done[i] = Some(self.finish(i, Some(CallStatus::Timeout)));
            }
        }
        ended
    }

    /// The signature of the service a call to `source` waits on, if one does.
    pub(crate) fn expects(&self, source: u8, service_id: u16) -> Option<u64> {
        self.pending
            .iter()
            .find(|p| {
                p.handle != 0 && p.spec.dest == source && p.spec.service_id as u16 == service_id
            })
            .map(|p| p.spec.signature)
    }

    /// Ends the call a response answers, if one does.
    pub(crate) fn on_response(&mut self, header: &Header, transfer_id: u8) -> Option<Done> {
        let i = self.pending.iter().position(|p| {
            p.handle != 0
                && !p.need_send
                && p.spec.dest == header.source
                && p.spec.service_id as u16 == header.data_type_id
                && p.tid == transfer_id
        })?;
        Some(self.finish(i, None))
    }

    pub(crate) fn cancel(&mut self, handle: CallHandle) -> Option<Done> {
        let i = self.find(handle)?;
        Some(self.finish(i, Some(CallStatus::Cancelled)))
    }

    pub(crate) fn cancel_all(&mut self) -> Ended<PENDING> {
        let mut ended = Ended::new();
        for i in 0..PENDING {
            if self.pending[i].handle != 0 {
                ended.done[i] = Some(self.finish(i, Some(CallStatus::Cancelled)));
            }
        }
        ended
    }

    /// Cancels every call and forgets the transfer IDs.
    pub(crate) fn reset(&mut self) -> Ended<PENDING> {
        let ended = self.cancel_all();
        self.tids.clear();
        ended
    }
}
