//! Serial bridging (docs/design.md, "Serial bridging"): a serial device on the bus through a
//! bridge. This is the bridge's side, the Rust side of C++ `SerialBridge` and `SerialBridgePort`:
//! up to `PORTS` UARTs, each with its two byte buffers and its host. The host's side is
//! [`super::serial_link`].
//!
//! The firmware moves bytes between each UART and its port ([`SerialBridge::on_uart_rx`],
//! [`SerialBridge::next_uart_tx`]); the bridge moves them over CAN. Data from a host is taken
//! straight from the received transfer; Configure and GetPortInfo come back as a
//! [`BridgeRequest`] to [`answer`](SerialBridge::answer) once the transfer is no longer borrowed.

use super::byte_ring::ByteRing;
use super::frame::{Header, TransferKind};
use super::node_core::{Event, NodeEvent, Subscription, Transport};
use super::rx::Transfer;
use super::tx::TransferId;
use super::tx_queue::frames_for;
use super::types::punderworks::serial::{
    Configure, ConfigureRequest, ConfigureResponse, Credit, Data, FORMAT_8N2, GetPortInfo,
    GetPortInfoRequest, GetPortInfoResponse,
};
use super::types::{Bytes, Message, Payload, Service};

/// Data and Credit.
pub const DATA_PRIORITY: u8 = 16;
pub const CONFIGURE_PRIORITY: u8 = 24;
pub const PORT_INFO_PRIORITY: u8 = 24;
/// Queue room Data never takes: room to send NodeStatus, Credit and answers while a busy bus
/// keeps frames queued.
pub const QUEUE_RESERVE: usize = 8;

/// The UARTs behind the ports: the board's driver.
pub trait Uarts {
    /// Applies a baud rate (0: keep the current one) and a `FORMAT_*` (already checked) to the
    /// UART of `port`. The rate now in use, or `ConfigureResponse::RESULT_BAD_BAUD`.
    fn apply(&mut self, port: u8, baud: u32, format: u8) -> Result<u32, u8>;
    /// The baud rate in use now, however it was set. GetPortInfo reports it.
    fn baud(&self, port: u8) -> u32;
    /// The `FORMAT_*` in use now.
    fn format(&self, port: u8) -> u8;
}

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct PortStats {
    /// Bytes sent to the host.
    pub from_device: u32,
    /// Device bytes dropped: no host.
    pub no_host: u32,
    /// Device bytes dropped: buffer full.
    pub rx_full: u32,
    /// Bytes from the host, accepted.
    pub to_device: u32,
    /// Host bytes dropped: past its credit.
    pub overrun: u32,
    /// Host messages missed (gaps in seq).
    pub lost: u32,
    /// Credit messages sent.
    pub credits: u32,
}

/// One UART. `rx` (`RX` bytes) holds the device's bytes until they go over CAN; `tx` (`TX`
/// bytes) holds the host's until the UART takes them, and its size is the credit window.
pub struct SerialBridgePort<const RX: usize, const TX: usize> {
    port: u8,
    rx: ByteRing<RX>,
    tx: ByteRing<TX>,
    host: u8,
    profile: u8,
    label: Bytes<{ GetPortInfoResponse::MAX_LABEL }>,
    send_seq: u8,
    expect_seq: u8,
    credit_due: bool,
    /// Bytes the UART took since the last Credit.
    drained: usize,
    last_credit_ms: u32,
    last_rx_ms: u32,
    stats: PortStats,
}

impl<const RX: usize, const TX: usize> SerialBridgePort<RX, TX> {
    fn new(port: u8) -> Self {
        Self {
            port,
            rx: ByteRing::new(),
            tx: ByteRing::new(),
            host: 0,
            profile: GetPortInfoResponse::PROFILE_CUSTOM,
            label: Bytes::new(),
            send_seq: 0,
            expect_seq: 0,
            credit_due: false,
            drained: 0,
            last_credit_ms: 0,
            last_rx_ms: 0,
            stats: PortStats::default(),
        }
    }

    /// A new host starts a new session: both directions from seq 0, nothing left over from the
    /// last host.
    fn set_host(&mut self, host: u8) {
        self.host = host;
        self.send_seq = 0;
        self.expect_seq = 0;
        self.rx.clear();
        self.tx.clear();
        self.drained = 0;
        self.credit_due = host != 0;
    }

    pub fn port(&self) -> u8 {
        self.port
    }

    /// 0: none.
    pub fn host(&self) -> u8 {
        self.host
    }

    pub fn profile(&self) -> u8 {
        self.profile
    }

    pub fn label(&self) -> &[u8] {
        self.label.as_slice()
    }

    pub fn pending_to_host(&self) -> usize {
        self.rx.len()
    }

    pub fn pending_to_device(&self) -> usize {
        self.tx.len()
    }

    pub fn stats(&self) -> &PortStats {
        &self.stats
    }
}

/// A Configure or GetPortInfo request, to [`answer`](SerialBridge::answer).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct BridgeRequest {
    pub port: u8,
    kind: RequestKind,
    request: Header,
    transfer_id: u8,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum RequestKind {
    Configure { baud: u32, format: u8 },
    PortInfo,
}

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct BridgeStats {
    /// Broadcasts the node refused (retried).
    pub send_failed: u32,
    /// Data held back to keep [`QUEUE_RESERVE`] free.
    pub queue_waits: u32,
    /// Configure and GetPortInfo answers the node refused.
    pub reply_failed: u32,
    /// Hosts forgotten when they went offline or restarted.
    pub hosts_lost: u32,
    /// A host couldn't be pinned (the node's pins are all taken).
    pub pin_failed: u32,
}

/// Up to `PORTS` ports, each with `RX` and `TX` byte buffers.
pub struct SerialBridge<const PORTS: usize = 4, const RX: usize = 256, const TX: usize = 256> {
    ports: [Option<SerialBridgePort<RX, TX>>; PORTS],
    data_tid: TransferId,
    credit_tid: TransferId,
    stats: BridgeStats,
}

impl<const PORTS: usize, const RX: usize, const TX: usize> Default for SerialBridge<PORTS, RX, TX> {
    fn default() -> Self {
        Self::new()
    }
}

impl<const PORTS: usize, const RX: usize, const TX: usize> SerialBridge<PORTS, RX, TX> {
    /// Send a partial batch after this long without new bytes.
    pub const QUIET_MS: u32 = 2;
    pub const CREDIT_PERIOD_MS: u32 = 1000;

    pub fn new() -> Self {
        Self {
            ports: [const { None }; PORTS],
            data_tid: TransferId::default(),
            credit_tid: TransferId::default(),
            stats: BridgeStats::default(),
        }
    }

    /// Subscribe the node to these at boot: Data, Configure and GetPortInfo.
    pub fn subscriptions() -> [Subscription; 3] {
        [
            Subscription::message::<Data>(),
            Subscription::request::<Configure>(),
            Subscription::request::<GetPortInfo>(),
        ]
    }

    /// Adds port number `port`. False when full or the number is taken.
    pub fn add(&mut self, port: u8) -> bool {
        if self.port(port).is_some() {
            return false;
        }
        match self.ports.iter_mut().find(|p| p.is_none()) {
            Some(slot) => {
                *slot = Some(SerialBridgePort::new(port));
                true
            }
            None => false,
        }
    }

    pub fn port(&self, port: u8) -> Option<&SerialBridgePort<RX, TX>> {
        self.ports.iter().flatten().find(|p| p.port == port)
    }

    fn index(&self, port: u8) -> Option<usize> {
        self.ports
            .iter()
            .position(|p| p.as_ref().is_some_and(|p| p.port == port))
    }

    fn at(&mut self, i: usize) -> &mut SerialBridgePort<RX, TX> {
        self.ports[i].as_mut().expect("an added port")
    }

    /// Bytes the device sent on `port` (from the UART's RX). Returns how many were kept: none
    /// until a host configures the port, or for a port not added.
    pub fn on_uart_rx(&mut self, port: u8, data: &[u8], now_ms: u32) -> usize {
        let Some(i) = self.index(port) else {
            return 0;
        };
        let p = self.at(i);
        if p.host == 0 {
            p.stats.no_host += data.len() as u32;
            return 0;
        }
        let kept = p.rx.push(data);
        p.stats.rx_full += (data.len() - kept) as u32;
        if kept > 0 {
            p.last_rx_ms = now_ms;
        }
        kept
    }

    /// Up to `out.len()` of the host's bytes for `port`'s UART TX; returns the count.
    pub fn next_uart_tx(&mut self, port: u8, out: &mut [u8]) -> usize {
        let Some(i) = self.index(port) else {
            return 0;
        };
        let p = self.at(i);
        let n = p.tx.pop(out);
        p.drained += n;
        n
    }

    /// Sets what GetPortInfo reports for `port`: a `PROFILE_*` (any value; a newer bridge may
    /// know profiles this library doesn't name) and the builder's label, at most 32 printable
    /// ASCII characters (empty: none). False, changing nothing, for a label too long or with
    /// other characters, or a port not added.
    pub fn set_info(&mut self, port: u8, profile: u8, label: &[u8]) -> bool {
        if label.len() > GetPortInfoResponse::MAX_LABEL
            || label.iter().any(|&c| !(0x20..=0x7E).contains(&c))
        {
            return false;
        }
        let Some(i) = self.index(port) else {
            return false;
        };
        let p = self.at(i);
        p.profile = profile;
        p.label = Bytes::from_slice(label);
        true
    }

    /// Hands it a received transfer. Data from a port's host goes to its buffer here; a
    /// Configure or GetPortInfo request is returned to [`answer`](Self::answer). `own_id` is
    /// this node's ID. Anything else, or anything that doesn't decode, is ignored.
    pub fn on_transfer(&mut self, t: &Transfer<'_>, own_id: u8) -> Option<BridgeRequest> {
        let h = &t.header;
        match h.kind {
            TransferKind::Message if h.data_type_id == Data::ID => {
                self.on_data(t, own_id);
                None
            }
            TransferKind::Request if h.data_type_id == Configure::ID as u16 => {
                let req = ConfigureRequest::decode(t.payload).ok()?; // malformed: no answer
                Some(BridgeRequest {
                    port: req.port,
                    kind: RequestKind::Configure {
                        baud: req.baud,
                        format: req.format,
                    },
                    request: *h,
                    transfer_id: t.transfer_id,
                })
            }
            TransferKind::Request if h.data_type_id == GetPortInfo::ID as u16 => {
                let req = GetPortInfoRequest::decode(t.payload).ok()?;
                Some(BridgeRequest {
                    port: req.port,
                    kind: RequestKind::PortInfo,
                    request: *h,
                    transfer_id: t.transfer_id,
                })
            }
            _ => None,
        }
    }

    fn on_data(&mut self, t: &Transfer<'_>, own_id: u8) {
        let Ok(msg) = Data::decode(t.payload) else {
            return;
        };
        if msg.peer != own_id {
            return; // to someone else
        }
        let Some(i) = self.index(msg.port) else {
            return;
        };
        let p = self.at(i);
        if p.host == 0 || t.header.source != p.host {
            return;
        }
        p.stats.lost += msg.seq.wrapping_sub(p.expect_seq) as u32;
        p.expect_seq = msg.seq.wrapping_add(1);
        let kept = p.tx.push(msg.data.as_slice());
        p.stats.to_device += kept as u32;
        p.stats.overrun += (msg.data.len() - kept) as u32;
    }

    /// Answers a request [`on_transfer`](Self::on_transfer) returned. A Configure that the UART
    /// accepts makes the caller the port's host.
    pub fn answer(
        &mut self,
        link: &mut impl Transport,
        req: &BridgeRequest,
        uarts: &mut impl Uarts,
    ) {
        let i = self.index(req.port);
        let mut buf = [0u8; GetPortInfoResponse::MAX_SIZE];
        let (signature, len) = match req.kind {
            RequestKind::Configure { baud, format } => {
                let mut res = ConfigureResponse {
                    result: ConfigureResponse::RESULT_OK,
                    baud: 0,
                };
                match i {
                    None => res.result = ConfigureResponse::RESULT_NO_PORT,
                    Some(_) if format > FORMAT_8N2 => {
                        res.result = ConfigureResponse::RESULT_BAD_FORMAT
                    }
                    Some(i) => match uarts.apply(req.port, baud, format) {
                        Ok(actual) => {
                            res.baud = actual;
                            self.set_host(link, i, req.request.source);
                        }
                        Err(result) => res.result = result,
                    },
                }
                (Configure::SIGNATURE, res.encode(&mut buf).unwrap_or(0))
            }
            RequestKind::PortInfo => {
                let res = match i {
                    None => GetPortInfoResponse {
                        result: GetPortInfoResponse::RESULT_NO_PORT,
                        ..Default::default()
                    },
                    Some(i) => {
                        let p = self.at(i);
                        GetPortInfoResponse {
                            result: GetPortInfoResponse::RESULT_OK,
                            profile: p.profile,
                            baud: uarts.baud(req.port),
                            format: uarts.format(req.port),
                            host: p.host,
                            label: p.label,
                        }
                    }
                };
                (GetPortInfo::SIGNATURE, res.encode(&mut buf).unwrap_or(0))
            }
        };
        if !link.respond(&req.request, req.transfer_id, signature, &buf[..len]) {
            self.stats.reply_failed += 1;
        }
    }

    /// Hands it a node event: a host that goes offline or restarts is forgotten.
    pub fn on_event(&mut self, link: &mut impl Transport, ev: &Event) {
        let Event::Node { id, event } = *ev else {
            return;
        };
        if event != NodeEvent::Offline && event != NodeEvent::Restarted {
            return;
        }
        for i in 0..PORTS {
            if self.ports[i].as_ref().is_some_and(|p| p.host == id) {
                self.set_host(link, i, 0);
                self.stats.hosts_lost += 1;
            }
        }
    }

    fn hosting(&self, host: u8) -> bool {
        self.ports.iter().flatten().any(|p| p.host == host)
    }

    /// Moves the port to a new host (0: none), keeping the host pinned while any port has it.
    fn set_host(&mut self, link: &mut impl Transport, i: usize, host: u8) {
        let p = self.at(i);
        let old = p.host;
        p.set_host(host);
        if old != 0 && old != host && !self.hosting(old) {
            link.unpin(old);
        }
        if host != 0 && !link.pin(host) {
            self.stats.pin_failed += 1;
        }
    }

    /// Sends batched device bytes and Credit. Call every loop.
    pub fn tick(&mut self, link: &mut impl Transport) {
        let now = link.now_ms();
        for i in 0..PORTS {
            let Some(p) = self.ports[i].as_ref() else {
                continue;
            };
            if p.host == 0 {
                continue;
            }
            if p.credit_due
                || (p.drained > 0 && p.drained >= TX / 4)
                || now.wrapping_sub(p.last_credit_ms) >= Self::CREDIT_PERIOD_MS
            {
                self.send_credit(link, i, now);
            }
            self.send_data(link, i, now);
        }
    }

    fn send_credit(&mut self, link: &mut impl Transport, i: usize, now: u32) -> bool {
        let p = self.ports[i].as_ref().expect("an added port");
        let msg = Credit {
            peer: p.host,
            port: p.port,
            next_seq: p.expect_seq,
            window: p.tx.space().min(u16::MAX as usize) as u16,
        };
        let mut buf = [0u8; Credit::MAX_SIZE];
        let len = msg.encode(&mut buf).unwrap_or(0);
        if !link.broadcast(
            Credit::ID,
            Credit::SIGNATURE,
            &mut self.credit_tid,
            DATA_PRIORITY,
            &buf[..len],
        ) {
            self.stats.send_failed += 1;
            return false;
        }
        let p = self.at(i);
        p.credit_due = false;
        p.drained = 0;
        p.last_credit_ms = now;
        p.stats.credits += 1;
        true
    }

    /// Full batches at once; a partial one after [`QUIET_MS`](Self::QUIET_MS) without new bytes.
    fn send_data(&mut self, link: &mut impl Transport, i: usize, now: u32) {
        loop {
            let p = self.ports[i].as_ref().expect("an added port");
            let waiting = p.rx.len();
            if !(waiting >= Data::MAX_DATA
                || (waiting > 0 && now.wrapping_sub(p.last_rx_ms) >= Self::QUIET_MS))
            {
                return;
            }
            let mut data = [0u8; Data::MAX_DATA];
            let n = p.rx.peek(&mut data);
            let msg = Data {
                peer: p.host,
                port: p.port,
                seq: p.send_seq,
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
            let p = self.at(i);
            p.rx.drop_front(n);
            p.send_seq = p.send_seq.wrapping_add(1);
            p.stats.from_device += n as u32;
        }
    }

    pub fn stats(&self) -> &BridgeStats {
        &self.stats
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::dronecan::fake::FakeTransport;
    use crate::dronecan::frame::priority;
    use crate::dronecan::types::punderworks::serial::FORMAT_8N1;

    struct Uart;
    impl Uarts for Uart {
        fn apply(&mut self, _: u8, baud: u32, _: u8) -> Result<u32, u8> {
            Ok(baud)
        }
        fn baud(&self, _: u8) -> u32 {
            0
        }
        fn format(&self, _: u8) -> u8 {
            0
        }
    }

    fn configure(b: &mut SerialBridge<2, 16, 16>, link: &mut FakeTransport, from: u8) {
        let mut buf = [0u8; ConfigureRequest::MAX_SIZE];
        let n = ConfigureRequest {
            port: 0,
            baud: 9600,
            format: FORMAT_8N1,
        }
        .encode(&mut buf)
        .unwrap();
        let t = Transfer {
            header: Header::request(priority::MEDIUM, Configure::ID, from, 61),
            transfer_id: 0,
            payload: &buf[..n],
        };
        let req = b.on_transfer(&t, 61).unwrap();
        b.answer(link, &req, &mut Uart);
    }

    #[test]
    fn hosts_are_pinned_while_they_host_and_failures_counted() {
        let mut link = FakeTransport::new();
        let mut b = SerialBridge::<2, 16, 16>::new();
        assert!(b.add(0));
        configure(&mut b, &mut link, 10);
        assert_eq!(link.pins, vec![10]);
        configure(&mut b, &mut link, 11); // a new host takes over
        assert_eq!(link.pins, vec![11]);
        link.max_pins = 0;
        link.pins.clear();
        configure(&mut b, &mut link, 12);
        assert_eq!(b.port(0).unwrap().host(), 12); // still hosted
        assert_eq!(b.stats().pin_failed, 1);
        // A refused answer is counted.
        link.refuse = true;
        configure(&mut b, &mut link, 12);
        assert_eq!(b.stats().reply_failed, 1);
    }

    #[test]
    fn a_refused_data_broadcast_keeps_the_bytes() {
        let mut link = FakeTransport::new();
        let mut b = SerialBridge::<2, 16, 16>::new();
        assert!(b.add(0));
        configure(&mut b, &mut link, 10);
        b.tick(&mut link); // credit
        assert_eq!(b.on_uart_rx(0, b"hi", 0), 2);
        link.now_ms = 10;
        link.refuse = true;
        b.tick(&mut link);
        assert_eq!(b.port(0).unwrap().pending_to_host(), 2);
        assert!(b.stats().send_failed >= 1);
        link.refuse = false;
        b.tick(&mut link);
        assert_eq!(b.port(0).unwrap().pending_to_host(), 0);
    }
}
