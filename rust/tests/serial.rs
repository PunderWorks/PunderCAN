//! Serial bridging (`serial_bridge`, `serial_link`) between real nodes on a simulated bus, with a
//! fake UART. These follow the C++ suite (`test/test_serial`) where the behaviour is shared.

use pundercan::dronecan::client::CallStatus;
use pundercan::dronecan::frame::{Frame, TransferKind};
use pundercan::dronecan::node_core::{CanBus, Event, LISTEN_MS, Node, Received};
use pundercan::dronecan::serial_bridge::{SerialBridge, Uarts};
use pundercan::dronecan::serial_link::{HostEvent, LinkId, SerialHost};
use pundercan::dronecan::tx::TransferId;
use pundercan::dronecan::types::punderworks::serial::{
    ConfigureResponse, Credit, Data, FORMAT_8E1, FORMAT_8N1, GetPortInfoResponse,
};
use pundercan::dronecan::types::{Bytes, Message, Payload};

type TestNode = Node<16, 8, 8, 8, 64, 16, 64, 4, 512, 64>;

const T0: u32 = 1000;
const ONLINE_AT: u32 = T0 + LISTEN_MS;
const AMIDALA: u8 = 10;
const BRIDGE: u8 = 40;
const OTHER: u8 = 50;
const A: usize = 0;
const B: usize = 1;
const O: usize = 2;

struct FakeUart {
    rate: u32,
    fmt: u8,
    applies: u32,
}

impl Uarts for FakeUart {
    fn apply(&mut self, _port: u8, baud: u32, format: u8) -> Result<u32, u8> {
        self.applies += 1;
        if baud > 1_000_000 {
            return Err(ConfigureResponse::RESULT_BAD_BAUD);
        }
        if baud != 0 {
            self.rate = baud;
        }
        self.fmt = format;
        Ok(self.rate)
    }
    fn baud(&self, _port: u8) -> u32 {
        self.rate
    }
    fn format(&self, _port: u8) -> u8 {
        self.fmt
    }
}

#[derive(Default)]
struct Wire {
    frames: Vec<Frame>,
    refuse: bool,
}

impl CanBus for Wire {
    fn send(&mut self, frame: &Frame) -> bool {
        if self.refuse {
            return false;
        }
        self.frames.push(*frame);
        true
    }
}

fn pattern(n: usize) -> Vec<u8> {
    (0..n).map(|i| b'a' + (i % 26) as u8).collect()
}

struct Rig {
    nodes: [TestNode; 3],
    wires: [Wire; 3],
    /// Frames from these nodes are lost.
    deaf: [bool; 3],
    bridge: SerialBridge<4, 256, 128>,
    host: SerialHost<4, 512, 4>,
    uart: FakeUart,
    link: LinkId,
    /// Every frame on the bus, with its sender.
    log: Vec<(usize, Frame)>,
    got: Vec<u8>,
    chunks: Vec<usize>,
    events: Vec<HostEvent>,
    now: u32,
    tids: [TransferId; 3],
}

impl Rig {
    fn new() -> Self {
        let mut r = Rig {
            nodes: [TestNode::new(), TestNode::new(), TestNode::new()],
            wires: Default::default(),
            deaf: [false; 3],
            bridge: SerialBridge::new(),
            host: SerialHost::new(),
            uart: FakeUart {
                rate: 9600,
                fmt: 0,
                applies: 0,
            },
            link: 0,
            log: Vec::new(),
            got: Vec::new(),
            chunks: Vec::new(),
            events: Vec::new(),
            now: T0,
            tids: Default::default(),
        };
        for s in SerialBridge::<4, 256, 128>::subscriptions() {
            assert!(r.nodes[B].subscribe(s));
        }
        for s in SerialHost::<4, 512, 4>::subscriptions() {
            assert!(r.nodes[A].subscribe(s));
        }
        assert!(r.bridge.add(0));
        r.link = r
            .host
            .add(&mut r.nodes[A].on_bus(&mut r.wires[A]), BRIDGE, 0)
            .unwrap();
        r.nodes[A].start(AMIDALA, T0);
        r.nodes[B].start(BRIDGE, T0);
        r.nodes[O].start(OTHER, T0);
        while r.now < ONLINE_AT + 100 {
            r.now += 10;
            r.step();
        }
        r
    }

    fn step(&mut self) {
        let now = self.now;
        for i in 0..3 {
            self.nodes[i].tick(now, &mut self.wires[i]);
        }
        self.bridge
            .tick(&mut self.nodes[B].on_bus(&mut self.wires[B]));
        self.host
            .tick(&mut self.nodes[A].on_bus(&mut self.wires[A]));
        self.deliver();
    }

    fn deliver(&mut self) {
        let now = self.now;
        loop {
            let mut sent = Vec::new();
            for (i, w) in self.wires.iter_mut().enumerate() {
                sent.extend(w.frames.drain(..).map(|f| (i, f)));
            }
            if sent.is_empty() {
                self.route_events();
                break;
            }
            for (from, f) in sent {
                self.log.push((from, f));
                if self.deaf[from] {
                    continue;
                }
                for to in 0..3 {
                    if to != from {
                        self.receive(to, &f, now);
                    }
                }
            }
            self.route_events();
        }
    }

    fn receive(&mut self, to: usize, f: &Frame, now: u32) {
        let (node, wire) = (&mut self.nodes[to], &mut self.wires[to]);
        match to {
            A => match node.on_frame(f, now, wire) {
                Some(Received::Transfer(t)) => {
                    if let Some(e) = self.host.on_transfer(&t, AMIDALA) {
                        self.got_event(e);
                    }
                }
                Some(Received::Response { handle, transfer }) => {
                    if let Some(e) = self.host.on_response(handle, &transfer) {
                        self.got_event(e);
                    }
                }
                None => {}
            },
            B => {
                let req = match node.on_frame(f, now, wire) {
                    Some(Received::Transfer(t)) => self.bridge.on_transfer(&t, BRIDGE),
                    _ => None,
                };
                if let Some(req) = req {
                    self.bridge
                        .answer(&mut node.on_bus(wire), &req, &mut self.uart);
                }
            }
            _ => {
                node.on_frame(f, now, wire);
            }
        }
    }

    fn got_event(&mut self, e: HostEvent) {
        if let HostEvent::Data { data, .. } = e {
            self.got.extend_from_slice(data.as_slice());
            self.chunks.push(data.len());
        } else {
            self.events.push(e);
        }
    }

    fn route_events(&mut self) {
        while let Some(ev) = self.nodes[A].next_event() {
            match ev {
                Event::CallEnded { handle, status } => {
                    if let Some(e) = self.host.on_ended(handle, status) {
                        self.got_event(e);
                    }
                }
                Event::Node { .. } => self.host.on_event(&ev),
            }
        }
        while let Some(ev) = self.nodes[B].next_event() {
            self.bridge
                .on_event(&mut self.nodes[B].on_bus(&mut self.wires[B]), &ev);
        }
    }

    /// `ms` loops of every node, 1 ms apart.
    fn run(&mut self, ms: u32) {
        for _ in 0..ms {
            self.now += 1;
            self.step();
        }
    }

    fn configure(&mut self, baud: u32, format: u8) {
        let link = self.link;
        assert!(
            self.host
                .configure(
                    &mut self.nodes[A].on_bus(&mut self.wires[A]),
                    link,
                    baud,
                    format
                )
                .is_some()
        );
        self.run(10);
    }

    fn drain_uart(&mut self, max: usize) -> Vec<u8> {
        let mut out = vec![0u8; max];
        let n = self.bridge.next_uart_tx(0, &mut out);
        out.truncate(n);
        out
    }

    fn count(&self, type_id: u16, from: usize) -> usize {
        self.log
            .iter()
            .filter(|(i, f)| {
                let h = f.header();
                *i == from
                    && h.kind == TransferKind::Message
                    && h.data_type_id == type_id
                    && f.tail().unwrap().start
            })
            .count()
    }

    /// A message broadcast by node `from` itself, bypassing the helpers.
    fn raw<M: Message + Payload>(&mut self, from: usize, msg: &M) {
        let mut buf = [0u8; 80];
        let n = msg.encode(&mut buf).unwrap();
        assert!(self.nodes[from].broadcast(
            M::ID,
            M::SIGNATURE,
            &mut self.tids[from],
            16,
            &buf[..n],
            &mut self.wires[from]
        ));
        self.deliver();
    }

    fn data(peer: u8, seq: u8, bytes: &[u8]) -> Data {
        Data {
            peer,
            port: 0,
            seq,
            data: Bytes::from_slice(bytes),
        }
    }

    fn configured_event(&self) -> Option<HostEvent> {
        self.events
            .iter()
            .rev()
            .find(|e| matches!(e, HostEvent::Configured { .. }))
            .copied()
    }
}

#[test]
fn nothing_flows_before_a_host_configures() {
    let mut r = Rig::new();
    let now = r.now;
    assert_eq!(r.bridge.on_uart_rx(0, b"hello", now), 0);
    assert_eq!(r.bridge.port(0).unwrap().stats().no_host, 5);
    assert_eq!(r.host.write(r.link, b"abc"), 3);
    r.run(50);
    assert_eq!(r.count(Data::ID, A), 0);
    assert_eq!(r.count(Data::ID, B), 0);
    assert_eq!(r.host.link(r.link).unwrap().queued(), 3);
}

#[test]
fn configure_makes_the_caller_host_and_grants_credit() {
    let mut r = Rig::new();
    r.configure(115_200, FORMAT_8E1);
    match r.configured_event().unwrap() {
        HostEvent::Configured {
            link,
            ended,
            result,
            baud,
            ..
        } => assert_eq!(
            (link, ended, result, baud),
            (r.link, None, ConfigureResponse::RESULT_OK, 115_200)
        ),
        _ => unreachable!(),
    }
    let l = r.host.link(r.link).unwrap();
    assert!(l.configured());
    assert_eq!(l.allowance(), 128); // the bridge's TX buffer
    assert_eq!(r.bridge.port(0).unwrap().host(), AMIDALA);
    assert_eq!((r.uart.rate, r.uart.fmt), (115_200, FORMAT_8E1));
    assert!(r.nodes[B].pinned(AMIDALA));
    assert!(r.nodes[A].pinned(BRIDGE));
    assert!(r.count(Credit::ID, B) >= 1);
}

#[test]
fn configure_errors() {
    let mut r = Rig::new();
    r.configure(115_200, 9);
    assert!(matches!(
        r.configured_event(),
        Some(HostEvent::Configured {
            result: ConfigureResponse::RESULT_BAD_FORMAT,
            ..
        })
    ));
    r.configure(2_000_000, FORMAT_8N1);
    assert!(matches!(
        r.configured_event(),
        Some(HostEvent::Configured {
            result: ConfigureResponse::RESULT_BAD_BAUD,
            ..
        })
    ));
    assert!(!r.host.link(r.link).unwrap().configured());
    assert_eq!(r.bridge.port(0).unwrap().host(), 0);
    let three = r
        .host
        .add(&mut r.nodes[A].on_bus(&mut r.wires[A]), BRIDGE, 3)
        .unwrap();
    r.host
        .configure(
            &mut r.nodes[A].on_bus(&mut r.wires[A]),
            three,
            0,
            FORMAT_8N1,
        )
        .unwrap();
    r.run(10);
    assert!(matches!(
        r.configured_event(),
        Some(HostEvent::Configured { link, result: ConfigureResponse::RESULT_NO_PORT, .. }) if link == three
    ));
    assert_eq!(r.uart.applies, 1); // only the bad baud reached the UART
}

#[test]
fn configure_times_out_and_only_one_waits() {
    let mut r = Rig::new();
    r.deaf[B] = true;
    let link = r.link;
    let h = r
        .host
        .configure(&mut r.nodes[A].on_bus(&mut r.wires[A]), link, 0, FORMAT_8N1)
        .unwrap();
    assert!(
        r.host
            .configure(&mut r.nodes[A].on_bus(&mut r.wires[A]), link, 0, FORMAT_8N1)
            .is_none()
    );
    r.run(1100);
    assert_eq!(
        r.configured_event(),
        Some(HostEvent::Configured {
            link,
            handle: h,
            ended: Some(CallStatus::Timeout),
            result: 0,
            baud: 0
        })
    );
}

#[test]
fn port_info_reports_label_profile_line_and_host() {
    let mut r = Rig::new();
    assert!(!r.bridge.set_info(0, 3, &[b'x'; 33]));
    assert!(!r.bridge.set_info(0, 3, b"tab\there"));
    assert!(!r.bridge.set_info(7, 3, b"no port"));
    assert!(
        r.bridge
            .set_info(0, GetPortInfoResponse::PROFILE_MAESTRO, b"Dome Maestro")
    );
    assert_eq!(r.bridge.port(0).unwrap().label(), b"Dome Maestro");
    r.configure(57_600, FORMAT_8N1);
    let h = r
        .host
        .request_port_info(&mut r.nodes[A].on_bus(&mut r.wires[A]), BRIDGE, 0)
        .unwrap();
    let h2 = r
        .host
        .request_port_info(&mut r.nodes[A].on_bus(&mut r.wires[A]), BRIDGE, 5)
        .unwrap();
    r.run(10);
    let infos: Vec<_> = r
        .events
        .iter()
        .filter_map(|e| match e {
            HostEvent::PortInfo {
                handle,
                ended: None,
                info,
            } => Some((*handle, info.unwrap())),
            _ => None,
        })
        .collect();
    assert_eq!(infos.len(), 2);
    let (got, info) = infos[0];
    assert_eq!(got, h);
    assert_eq!(info.result, GetPortInfoResponse::RESULT_OK);
    assert_eq!(info.profile, GetPortInfoResponse::PROFILE_MAESTRO);
    assert_eq!(
        (info.baud, info.format, info.host),
        (57_600, FORMAT_8N1, AMIDALA)
    );
    assert_eq!(info.label.as_slice(), b"Dome Maestro");
    assert_eq!(
        infos[1],
        (
            h2,
            pundercan::dronecan::serial_link::SerialPortInfo {
                result: GetPortInfoResponse::RESULT_NO_PORT,
                ..Default::default()
            }
        )
    );
}

#[test]
fn port_info_slots_and_timeouts() {
    let mut r = Rig::new();
    r.deaf[B] = true;
    let mut handles = Vec::new();
    for _ in 0..r.host.info_slots() {
        handles.push(
            r.host
                .request_port_info(&mut r.nodes[A].on_bus(&mut r.wires[A]), BRIDGE, 0)
                .unwrap(),
        );
    }
    assert!(
        r.host
            .request_port_info(&mut r.nodes[A].on_bus(&mut r.wires[A]), BRIDGE, 0)
            .is_none()
    );
    r.run(1100); // two tries of 500 ms
    let ended: Vec<_> = r
        .events
        .iter()
        .filter(|e| {
            matches!(
                e,
                HostEvent::PortInfo {
                    ended: Some(CallStatus::Timeout),
                    info: None,
                    ..
                }
            )
        })
        .collect();
    assert_eq!(ended.len(), 4);
    assert!(
        r.host
            .request_port_info(&mut r.nodes[A].on_bus(&mut r.wires[A]), BRIDGE, 0)
            .is_some()
    );
}

#[test]
fn host_to_device_stays_within_credit() {
    let mut r = Rig::new();
    r.configure(0, FORMAT_8N1);
    let bytes = pattern(500);
    assert_eq!(r.host.write(r.link, &bytes), 500);
    r.run(20);
    // No more than the bridge's 128-byte window before the UART drains any.
    assert_eq!(r.bridge.port(0).unwrap().pending_to_device(), 128);
    assert_eq!(r.bridge.port(0).unwrap().stats().overrun, 0);
    let mut out = Vec::new();
    for _ in 0..100 {
        out.extend(r.drain_uart(40));
        r.run(5);
    }
    assert_eq!(out, bytes);
    assert_eq!(r.host.link(r.link).unwrap().stats().sent, 500);
    assert_eq!(r.bridge.port(0).unwrap().stats().to_device, 500);
}

#[test]
fn write_refuses_what_does_not_fit() {
    let mut r = Rig::new();
    assert_eq!(r.host.write(r.link, &pattern(600)), 512);
    assert_eq!(r.host.link(r.link).unwrap().stats().refused, 88);
    assert_eq!(r.host.write(99, b"x"), 0);
}

#[test]
fn credit_repeats_every_second() {
    let mut r = Rig::new();
    r.configure(0, FORMAT_8N1);
    let before = r.count(Credit::ID, B);
    r.run(3000);
    assert_eq!(r.count(Credit::ID, B), before + 3);
}

#[test]
fn stale_and_foreign_credit_is_ignored() {
    let mut r = Rig::new();
    r.configure(0, FORMAT_8N1);
    let credits = r.host.link(r.link).unwrap().stats().credits;
    r.raw(
        B,
        &Credit {
            peer: 11,
            port: 0,
            next_seq: 0,
            window: 999,
        },
    );
    r.raw(
        B,
        &Credit {
            peer: AMIDALA,
            port: 0,
            next_seq: 100,
            window: 999,
        },
    );
    let l = r.host.link(r.link).unwrap();
    assert_eq!(l.stats().credits, credits);
    assert_eq!(l.stats().stale_credits, 1);
    assert_eq!(l.allowance(), 128);
}

#[test]
fn bridge_counts_gaps_overruns_and_ignores_strangers() {
    let mut r = Rig::new();
    r.configure(0, FORMAT_8N1);
    r.raw(O, &Rig::data(BRIDGE, 0, b"stranger"));
    r.raw(A, &Rig::data(OTHER, 0, b"not for me"));
    assert_eq!(r.bridge.port(0).unwrap().pending_to_device(), 0);
    r.raw(A, &Rig::data(BRIDGE, 5, b"gap"));
    assert_eq!(r.bridge.port(0).unwrap().stats().lost, 5);
    for seq in 6..9 {
        r.raw(A, &Rig::data(BRIDGE, seq, &[b'x'; 50]));
    }
    let s = r.bridge.port(0).unwrap().stats();
    assert_eq!((s.to_device, s.overrun), (128, 25));
}

#[test]
fn device_bytes_batch_by_size_and_quiet() {
    let mut r = Rig::new();
    r.configure(0, FORMAT_8N1);
    let bytes = pattern(150);
    let now = r.now;
    assert_eq!(r.bridge.on_uart_rx(0, &bytes, now), 150);
    r.step(); // same ms: only the full batches
    assert_eq!(r.chunks, vec![64, 64]);
    r.run(2);
    assert_eq!(r.chunks, vec![64, 64, 22]);
    assert_eq!(r.got, bytes);
    assert_eq!(r.bridge.port(0).unwrap().stats().from_device, 150);
}

#[test]
fn device_bytes_overflow_and_lost_messages_are_counted() {
    let mut r = Rig::new();
    r.configure(0, FORMAT_8N1);
    let now = r.now;
    assert_eq!(r.bridge.on_uart_rx(0, &pattern(300), now), 256);
    assert_eq!(r.bridge.port(0).unwrap().stats().rx_full, 44);
    r.run(5);
    assert_eq!(r.got.len(), 256);
    r.raw(B, &Rig::data(AMIDALA, 9, b"late"));
    assert_eq!(r.host.link(r.link).unwrap().stats().lost, 5); // 4 sent, then seq 9
    r.raw(B, &Rig::data(OTHER, 10, b"for another host"));
    assert_eq!(r.got.len(), 260);
}

#[test]
fn bridge_forgets_a_host_that_goes_offline() {
    let mut r = Rig::new();
    r.configure(0, FORMAT_8N1);
    r.deaf[A] = true;
    r.run(3500);
    assert_eq!(r.bridge.port(0).unwrap().host(), 0);
    assert_eq!(r.bridge.stats().hosts_lost, 1);
    assert!(!r.nodes[B].pinned(AMIDALA));
}

#[test]
fn host_notices_a_lost_bridge() {
    let mut r = Rig::new();
    r.configure(0, FORMAT_8N1);
    r.deaf[B] = true;
    r.run(3500);
    let l = r.host.link(r.link).unwrap();
    assert!(!l.configured());
    assert_eq!(l.allowance(), 0);
}

#[test]
fn host_keeps_room_when_the_bus_is_busy() {
    let mut r = Rig::new();
    r.configure(0, FORMAT_8N1);
    r.wires[A].refuse = true;
    // Fill the queue until only a little more than the reserve is left.
    let mut tid = TransferId::default();
    while r.nodes[A].queue_free() > 12 {
        assert!(r.nodes[A].broadcast(20999, 1, &mut tid, 31, &[0; 7], &mut r.wires[A]));
    }
    r.host.write(r.link, &pattern(100));
    r.run(50);
    assert!(r.host.stats().queue_waits > 0);
    assert!(r.nodes[A].queue_free() >= 8); // the reserve
    r.wires[A].refuse = false;
    r.run(20);
    assert_eq!(r.drain_uart(200), pattern(100));
}

#[test]
fn remove_drops_a_link_and_its_pin() {
    let mut r = Rig::new();
    r.deaf[B] = true;
    let link = r.link;
    let h = r
        .host
        .configure(&mut r.nodes[A].on_bus(&mut r.wires[A]), link, 0, FORMAT_8N1)
        .unwrap();
    assert!(r.host.remove(&mut r.nodes[A].on_bus(&mut r.wires[A]), link));
    assert!(!r.host.remove(&mut r.nodes[A].on_bus(&mut r.wires[A]), link));
    r.route_events();
    assert_eq!(
        r.configured_event(),
        Some(HostEvent::Configured {
            link,
            handle: h,
            ended: Some(CallStatus::Cancelled),
            result: 0,
            baud: 0
        })
    );
    assert!(!r.nodes[A].pinned(BRIDGE));
    assert_eq!(r.host.links(), 0);
    // Added again, it pins again.
    assert!(
        r.host
            .add(&mut r.nodes[A].on_bus(&mut r.wires[A]), BRIDGE, 0)
            .is_some()
    );
    assert!(r.nodes[A].pinned(BRIDGE));
}

#[test]
fn tables_have_limits() {
    let mut r = Rig::new();
    assert!(!r.bridge.add(0)); // taken
    for p in 1..4 {
        assert!(r.bridge.add(p));
    }
    assert!(!r.bridge.add(4)); // full
    assert_eq!(r.bridge.on_uart_rx(9, b"x", 0), 0);
    assert_eq!(r.bridge.next_uart_tx(9, &mut [0; 4]), 0);
    let mut bus = r.nodes[A].on_bus(&mut r.wires[A]);
    assert!(r.host.add(&mut bus, BRIDGE, 0).is_none()); // taken
    for p in 1..4 {
        assert!(r.host.add(&mut bus, BRIDGE + p, 0).is_some());
    }
    assert!(r.host.add(&mut bus, 99, 0).is_none()); // full
    assert_eq!(r.host.find(BRIDGE + 1, 0), Some(1));
}
