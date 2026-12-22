//! The host's side of serial bridging (docs/design.md, "Serial bridging"), the Rust side of C++
//! `SerialHost` and `SerialLink`: one link per bridged UART, all held and routed by one
//! [`SerialHost`]. A link configures its port (becoming its host), queues writes and sends them
//! within the bridge's credit, and hands received bytes back as [`HostEvent::Data`].

use super::byte_ring::ByteRing;
use super::client::{CallHandle, CallSpec, CallStatus};
use super::frame::TransferKind;
use super::node_core::{Event, NodeEvent, Subscription, Transport};
use super::rx::Transfer;
use super::serial_bridge::{CONFIGURE_PRIORITY, DATA_PRIORITY, PORT_INFO_PRIORITY, QUEUE_RESERVE};
use super::text_command::InFlight;
use super::tx::TransferId;
use super::tx_queue::frames_for;
use super::types::punderworks::serial::{
    Configure, ConfigureRequest, ConfigureResponse, Credit, Data, GetPortInfo, GetPortInfoRequest,
    GetPortInfoResponse,
};
use super::types::{Bytes, Message, Payload};

/// Credits more than this many messages behind what was sent belong to an earlier session.
const MAX_UNACKED: u8 = 128;

/// A bridge port's GetPortInfo answer.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SerialPortInfo {
    /// `RESULT_OK` or `RESULT_NO_PORT`.
    pub result: u8,
    /// `PROFILE_*`.
    pub profile: u8,
    /// In use now.
    pub baud: u32,
    /// `FORMAT_*` in use now.
    pub format: u8,
    /// The port's host; 0: none.
    pub host: u8,
    /// Empty: none.
    pub label: Bytes<{ GetPortInfoResponse::MAX_LABEL }>,
}

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct LinkStats {
    /// Bytes from the device.
    pub received: u32,
    /// Messages missed (gaps in seq).
    pub lost: u32,
    /// Bytes sent to the bridge.
    pub sent: u32,
    /// Bytes `write` couldn't queue.
    pub refused: u32,
    /// Credit messages accepted.
    pub credits: u32,
    /// Credit for messages not sent in this session.
    pub stale_credits: u32,
}

/// One bridged port. `TX` bytes hold written bytes until the bridge has room for them.
pub struct SerialLink<const TX: usize> {
    bridge: u8,
    port: u8,
    tx: ByteRing<TX>,
    configuring: Option<CallHandle>,
    configured: bool,
    send_seq: u8,
    expect_seq: u8,
    /// The bridge's next_seq.
    ack_seq: u8,
    /// Bytes it could take beyond `ack_seq`.
    window: u16,
    /// Bytes in each Data message, by seq.
    sent_len: [u8; 256],
    stats: LinkStats,
}

impl<const TX: usize> SerialLink<TX> {
    fn new(bridge: u8, port: u8) -> Self {
        Self {
            bridge,
            port,
            tx: ByteRing::new(),
            configuring: None,
            configured: false,
            send_seq: 0,
            expect_seq: 0,
            ack_seq: 0,
            window: 0,
            sent_len: [0; 256],
            stats: LinkStats::default(),
        }
    }

    /// True after the bridge accepted Configure, until it goes offline or restarts.
    pub fn configured(&self) -> bool {
        self.configured
    }

    pub fn bridge(&self) -> u8 {
        self.bridge
    }

    pub fn port(&self) -> u8 {
        self.port
    }

    /// Bytes held for credit.
    pub fn queued(&self) -> usize {
        self.tx.len()
    }

    /// Bytes the bridge can take now.
    pub fn allowance(&self) -> usize {
        let unacked = self.send_seq.wrapping_sub(self.ack_seq);
        if unacked >= MAX_UNACKED {
            return 0; // keep seq unambiguous
        }
        let in_flight: usize = (0..unacked)
            .map(|i| self.sent_len[self.ack_seq.wrapping_add(i) as usize] as usize)
            .sum();
        (self.window as usize).saturating_sub(in_flight)
    }

    pub fn stats(&self) -> &LinkStats {
        &self.stats
    }

    fn new_session(&mut self) {
        self.send_seq = 0;
        self.expect_seq = 0;
        self.ack_seq = 0;
        self.window = 0;
    }

    fn lost_bridge(&mut self) {
        self.configured = false;
        self.window = 0;
    }

    fn on_credit(&mut self, next_seq: u8, window: u16) {
        if self.send_seq.wrapping_sub(next_seq) > MAX_UNACKED {
            self.stats.stale_credits += 1;
            return;
        }
        self.ack_seq = next_seq;
        self.window = window;
        self.stats.credits += 1;
    }
}

/// A link, by its place in its host.
pub type LinkId = usize;

/// What the host hands back.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum HostEvent {
    /// Bytes from the device.
    Data {
        link: LinkId,
        data: Bytes<{ Data::MAX_DATA }>,
    },
    /// Configure's answer. `ended` is `None` when answered: then `result` is a `RESULT_*` and
    /// `baud` the rate the bridge now uses. Otherwise both are 0.
    Configured {
        link: LinkId,
        handle: CallHandle,
        ended: Option<CallStatus>,
        result: u8,
        baud: u32,
    },
    /// GetPortInfo's answer: `info` is `None` unless answered with one that decodes (one that
    /// didn't is counted in `malformed`).
    PortInfo {
        handle: CallHandle,
        ended: Option<CallStatus>,
        info: Option<SerialPortInfo>,
    },
}

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct HostStats {
    /// Broadcasts the node refused (retried).
    pub send_failed: u32,
    /// Data held back to keep [`QUEUE_RESERVE`] free.
    pub queue_waits: u32,
    /// A bridge couldn't be pinned (the node's pins are all taken).
    pub pin_failed: u32,
    /// GetPortInfo answers that didn't decode.
    pub malformed: u32,
}

/// `LINKS` links, each holding `TX` bytes for credit, and `INFO` GetPortInfo calls in flight.
/// Each link pins its bridge, so give the node at least as many pins as bridges.
pub struct SerialHost<const LINKS: usize = 4, const TX: usize = 256, const INFO: usize = 4> {
    links: [Option<SerialLink<TX>>; LINKS],
    /// Configure calls of removed links, still to be reported as cancelled.
    removed: [Option<(CallHandle, LinkId)>; LINKS],
    info_calls: InFlight<INFO>,
    data_tid: TransferId,
    stats: HostStats,
}

impl<const LINKS: usize, const TX: usize, const INFO: usize> Default
    for SerialHost<LINKS, TX, INFO>
{
    fn default() -> Self {
        Self::new()
    }
}

impl<const LINKS: usize, const TX: usize, const INFO: usize> SerialHost<LINKS, TX, INFO> {
    pub fn new() -> Self {
        Self {
            links: [const { None }; LINKS],
            removed: [None; LINKS],
            info_calls: InFlight::new(),
            data_tid: TransferId::default(),
            stats: HostStats::default(),
        }
    }

    /// Subscribe the node to these at boot: Data and Credit.
    pub fn subscriptions() -> [Subscription; 2] {
        [
            Subscription::message::<Data>(),
            Subscription::message::<Credit>(),
        ]
    }

    /// Adds a link to `port` of `bridge` and pins the bridge in the node table, so the host
    /// always notices it going offline. `None` when full or that bridge and port are taken. A
    /// bridge that can't be pinned is still added, and counted in `pin_failed`.
    pub fn add(&mut self, link: &mut impl Transport, bridge: u8, port: u8) -> Option<LinkId> {
        if self.find(bridge, port).is_some() {
            return None;
        }
        let id = self.links.iter().position(|l| l.is_none())?;
        self.links[id] = Some(SerialLink::new(bridge, port));
        if !link.pin(bridge) {
            self.stats.pin_failed += 1;
        }
        Some(id)
    }

    /// Drops a link. A Configure still waiting is cancelled: its `CallEnded` event, handed to
    /// [`on_ended`](Self::on_ended), comes back as `Configured` with `Cancelled`. The bridge is
    /// unpinned unless another link goes to it. False if there is no such link.
    pub fn remove(&mut self, link: &mut impl Transport, id: LinkId) -> bool {
        let Some(l) = self.links.get_mut(id).and_then(|l| l.take()) else {
            return false;
        };
        if let Some(h) = l.configuring {
            if let Some(slot) = self.removed.iter_mut().find(|s| s.is_none()) {
                *slot = Some((h, id));
            }
            link.cancel(h);
        }
        if !self.links_to(l.bridge) {
            link.unpin(l.bridge);
        }
        true
    }

    pub fn link(&self, id: LinkId) -> Option<&SerialLink<TX>> {
        self.links.get(id)?.as_ref()
    }

    /// The link to `port` of `bridge`.
    pub fn find(&self, bridge: u8, port: u8) -> Option<LinkId> {
        self.links.iter().position(|l| {
            l.as_ref()
                .is_some_and(|l| l.bridge == bridge && l.port == port)
        })
    }

    fn links_to(&self, bridge: u8) -> bool {
        self.links.iter().flatten().any(|l| l.bridge == bridge)
    }

    pub fn links(&self) -> usize {
        self.links.iter().flatten().count()
    }

    /// Queues bytes for the device; returns how many fit (0 for no such link).
    pub fn write(&mut self, id: LinkId, data: &[u8]) -> usize {
        let Some(l) = self.links.get_mut(id).and_then(|l| l.as_mut()) else {
            return 0;
        };
        let n = l.tx.push(data);
        l.stats.refused += (data.len() - n) as u32;
        n
    }

    /// Asks the bridge to set the port's baud rate (0: unchanged) and `FORMAT_*`, making this
    /// node its host. Starts a new session: nothing is sent until the bridge's first Credit.
    /// Bytes still queued are kept. `None` (and no event) if not sent: no such link, one already
    /// pending, or the node refused.
    pub fn configure(
        &mut self,
        link: &mut impl Transport,
        id: LinkId,
        baud: u32,
        format: u8,
    ) -> Option<CallHandle> {
        let l = self.links.get_mut(id)?.as_mut()?;
        if l.configuring.is_some() {
            return None;
        }
        let req = ConfigureRequest {
            port: l.port,
            baud,
            format,
        };
        let mut buf = [0u8; ConfigureRequest::MAX_SIZE];
        let len = req.encode(&mut buf).unwrap_or(0);
        let spec = CallSpec {
            priority: CONFIGURE_PRIORITY,
            tries: 1, // a write: never resent
            timeout_ms: 1000,
            ..CallSpec::to::<Configure>(l.bridge)
        };
        // The bridge may send its first Credit before its answer arrives, so the session starts
        // now.
        l.new_session();
        l.configured = false;
        l.configuring = link.call(&spec, &buf[..len]);
        l.configuring
    }

    /// Asks `bridge` for port `port`'s label, profile and line settings. The bridge needn't
    /// have a link here. A read, so it is tried twice. `None` (and no event) if not sent: every
    /// slot busy, or the node refused.
    pub fn request_port_info(
        &mut self,
        link: &mut impl Transport,
        bridge: u8,
        port: u8,
    ) -> Option<CallHandle> {
        if !self.info_calls.has_room() {
            return None;
        }
        let mut buf = [0u8; GetPortInfoRequest::MAX_SIZE];
        let len = GetPortInfoRequest { port }.encode(&mut buf).unwrap_or(0);
        let spec = CallSpec {
            priority: PORT_INFO_PRIORITY,
            tries: 2, // a read: safe to resend
            timeout_ms: 500,
            ..CallSpec::to::<GetPortInfo>(bridge)
        };
        let h = link.call(&spec, &buf[..len])?;
        self.info_calls.add(h);
        Some(h)
    }

    /// Hands it a received transfer: Data and Credit from its bridges. `own_id` is this node's
    /// ID. Returns the device's bytes for Data.
    pub fn on_transfer(&mut self, t: &Transfer<'_>, own_id: u8) -> Option<HostEvent> {
        if t.header.kind != TransferKind::Message {
            return None;
        }
        let source = t.header.source;
        match t.header.data_type_id {
            Data::ID => {
                let msg = Data::decode(t.payload).ok()?;
                if msg.peer != own_id {
                    return None;
                }
                let id = self.find(source, msg.port)?;
                let l = self.links[id].as_mut()?;
                l.stats.lost += msg.seq.wrapping_sub(l.expect_seq) as u32;
                l.expect_seq = msg.seq.wrapping_add(1);
                l.stats.received += msg.data.len() as u32;
                (!msg.data.is_empty()).then_some(HostEvent::Data {
                    link: id,
                    data: msg.data,
                })
            }
            Credit::ID => {
                let msg = Credit::decode(t.payload).ok()?;
                if msg.peer != own_id {
                    return None;
                }
                let id = self.find(source, msg.port)?;
                self.links[id].as_mut()?.on_credit(msg.next_seq, msg.window);
                None
            }
            _ => None,
        }
    }

    /// Hands it a call's response (`Received::Response`). `None` if the call isn't one of its
    /// own.
    pub fn on_response(&mut self, handle: CallHandle, t: &Transfer<'_>) -> Option<HostEvent> {
        if let Some(id) = self.configuring(handle) {
            let l = self.links[id].as_mut()?;
            l.configuring = None;
            let (result, baud) = match ConfigureResponse::decode(t.payload) {
                Ok(res) => (res.result, res.baud),
                Err(_) => (ConfigureResponse::RESULT_BAD_FORMAT, 0), // can't tell; not configured
            };
            l.configured = result == ConfigureResponse::RESULT_OK;
            return Some(HostEvent::Configured {
                link: id,
                handle,
                ended: None,
                result,
                baud,
            });
        }
        if !self.info_calls.take(handle) {
            return None;
        }
        let info = match GetPortInfoResponse::decode(t.payload) {
            Ok(res) => Some(SerialPortInfo {
                result: res.result,
                profile: res.profile,
                baud: res.baud,
                format: res.format,
                host: res.host,
                label: res.label,
            }),
            Err(_) => {
                self.stats.malformed += 1;
                None
            }
        };
        Some(HostEvent::PortInfo {
            handle,
            ended: None,
            info,
        })
    }

    /// Hands it a call that ended without a response (`Event::CallEnded`). `None` if the call
    /// isn't one of its own.
    pub fn on_ended(&mut self, handle: CallHandle, status: CallStatus) -> Option<HostEvent> {
        let id = match self.configuring(handle) {
            Some(id) => {
                self.links[id].as_mut()?.configuring = None;
                Some(id)
            }
            None => self
                .removed
                .iter_mut()
                .find(|s| s.is_some_and(|(h, _)| h == handle))
                .and_then(|s| s.take())
                .map(|(_, id)| id),
        };
        if let Some(link) = id {
            return Some(HostEvent::Configured {
                link,
                handle,
                ended: Some(status),
                result: 0,
                baud: 0,
            });
        }
        self.info_calls.take(handle).then_some(HostEvent::PortInfo {
            handle,
            ended: Some(status),
            info: None,
        })
    }

    fn configuring(&self, handle: CallHandle) -> Option<LinkId> {
        self.links
            .iter()
            .position(|l| l.as_ref().is_some_and(|l| l.configuring == Some(handle)))
    }

    /// Hands it a node event: a bridge that goes offline or restarts ends its links' sessions.
    pub fn on_event(&mut self, ev: &Event) {
        let Event::Node { id, event } = *ev else {
            return;
        };
        if event != NodeEvent::Offline && event != NodeEvent::Restarted {
            return;
        }
        for l in self.links.iter_mut().flatten().filter(|l| l.bridge == id) {
            l.lost_bridge();
        }
    }

    /// Sends queued bytes within each link's credit. Call every loop.
    pub fn tick(&mut self, link: &mut impl Transport) {
        for i in 0..LINKS {
            if self.links[i].is_some() {
                self.send(link, i);
            }
        }
    }

    fn send(&mut self, link: &mut impl Transport, i: usize) {
        loop {
            let l = self.links[i].as_ref().expect("a link");
            let n = l.allowance().min(l.tx.len()).min(Data::MAX_DATA);
            if n == 0 {
                return;
            }
            let mut data = [0u8; Data::MAX_DATA];
            let n = l.tx.peek(&mut data[..n]);
            let msg = Data {
                peer: l.bridge,
                port: l.port,
                seq: l.send_seq,
                data: Bytes::from_slice(&data[..n]),
            };
            let mut buf = [0u8; Data::MAX_SIZE];
            let len = msg.encode(&mut buf).unwrap_or(0);
            if link.queue_free() < frames_for(len) + QUEUE_RESERVE {
                self.stats.queue_waits += 1;
                return; // the bus is busy; send once frames drain
            }
            if !link.broadcast(
                Data::ID,
                Data::SIGNATURE,
                &mut self.data_tid,
                DATA_PRIORITY,
                &buf[..len],
            ) {
                self.stats.send_failed += 1;
                return; // keep the bytes; try again next tick
            }
            let l = self.links[i].as_mut().expect("a link");
            l.tx.drop_front(n);
            l.sent_len[l.send_seq as usize] = n as u8;
            l.send_seq = l.send_seq.wrapping_add(1);
            l.stats.sent += n as u32;
        }
    }

    pub fn info_slots(&self) -> usize {
        INFO
    }

    pub fn stats(&self) -> &HostStats {
        &self.stats
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::dronecan::fake::FakeTransport;

    #[test]
    fn a_bridge_that_cannot_be_pinned_is_still_added() {
        let mut link = FakeTransport::new();
        link.max_pins = 1;
        let mut h = SerialHost::<4, 16, 1>::new();
        assert_eq!(h.add(&mut link, 40, 0), Some(0));
        assert_eq!(h.add(&mut link, 40, 1), Some(1)); // same bridge: already pinned
        assert_eq!(h.add(&mut link, 41, 0), Some(2));
        assert_eq!(h.stats().pin_failed, 1);
        // The bridge stays pinned until its last link goes.
        assert!(h.remove(&mut link, 0));
        assert_eq!(link.pins, vec![40]);
        assert!(h.remove(&mut link, 1));
        assert!(link.pins.is_empty());
        // One info slot; a refused call takes none.
        link.refuse = true;
        assert!(h.request_port_info(&mut link, 40, 0).is_none());
        link.refuse = false;
        assert!(h.request_port_info(&mut link, 40, 0).is_some());
        assert!(h.request_port_info(&mut link, 40, 0).is_none());
        assert!(h.configure(&mut link, 9, 0, 0).is_none()); // no such link
    }
}
