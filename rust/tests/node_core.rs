//! The node core (`dronecan::node_core`), on a simulated bus. These follow the C++ suite
//! (`test/test_node`) case for case where the behaviour is shared.

use pundercan::dronecan::client::{CallSpec, CallStatus};
use pundercan::dronecan::frame::{Frame, Header, TransferKind, priority};
use pundercan::dronecan::node_core::{
    ASK_STEP_MS, ASK_STEPS, CanBus, Event, INFO_TRIES, Identity, Info, LISTEN_MS, Node, NodeEvent,
    NodeInfo, Received, State, Subscription, identity_from,
};
use pundercan::dronecan::rx::Reassembler;
use pundercan::dronecan::tx::{TransferId, frames};
use pundercan::dronecan::types::protocol::{
    GetNodeInfo, GetNodeInfoRequest, GetNodeInfoResponse, Health, NodeStatus, mode,
};
use pundercan::dronecan::types::{Message, Payload, Service};
use pundercan::update::descriptor::AppDescriptor;

type TestNode = Node<8, 4, 4, 4, 64, 8, 64, 2, 512, 64>;
/// Two table rows, two pending calls.
type TinyNode = Node<2, 2, 4, 2, 16, 4, 64, 1, 256, 32>;

const T0: u32 = 1000;
const ONLINE_AT: u32 = T0 + LISTEN_MS;
const DPS: &str = "com.punderworks.droidpowersense";

/// A test service, answered by echoing the request.
struct Command;
impl Service for Command {
    const NAME: &'static str = "test.Command";
    const ID: u8 = 200;
    const SIGNATURE: u64 = 0x1234_5678_9ABC_DEF0;
    type Request = GetNodeInfoRequest;
    type Response = GetNodeInfoRequest;
}

/// A broadcast the tests subscribe to.
const TEST_MSG: u16 = 20999;
const TEST_SIG: u64 = 0x0BAD_F00D_0BAD_F00D;

#[derive(Default)]
struct Outbox {
    frames: Vec<Frame>,
    refuse: bool,
}

impl CanBus for Outbox {
    fn send(&mut self, frame: &Frame) -> bool {
        if self.refuse {
            return false;
        }
        self.frames.push(*frame);
        true
    }
}

#[derive(Debug, Clone, PartialEq)]
enum Got {
    Transfer(Header, u8, Vec<u8>),
    Response(u16, Vec<u8>),
}

type Drop = Box<dyn FnMut(&Frame, usize) -> bool>;

/// Nodes on one bus. Each step ticks every node, then delivers what they sent to the others
/// until the bus is quiet.
struct Sim<N> {
    nodes: Vec<N>,
    out: Vec<Outbox>,
    /// Every frame that went on the bus, with the index of the node that sent it.
    wire: Vec<(usize, Frame)>,
    got: Vec<(usize, Got)>,
    events: Vec<Vec<Event>>,
    /// Nodes that answer `Command` requests by echoing them.
    echo: Vec<bool>,
    drop: Option<Drop>,
}

trait SimNode {
    fn tick_on(&mut self, now: u32, out: &mut Outbox);
    fn frame_on(&mut self, f: &Frame, now: u32, out: &mut Outbox, echo: bool) -> Option<Got>;
    fn drain(&mut self) -> Vec<Event>;
}

macro_rules! sim_node {
    ($t:ty) => {
        impl SimNode for $t {
            fn tick_on(&mut self, now: u32, out: &mut Outbox) {
                self.tick(now, out);
            }
            fn frame_on(
                &mut self,
                f: &Frame,
                now: u32,
                out: &mut Outbox,
                echo: bool,
            ) -> Option<Got> {
                let got = match self.on_frame(f, now, out)? {
                    Received::Transfer(t) => {
                        Got::Transfer(t.header, t.transfer_id, t.payload.to_vec())
                    }
                    Received::Response { handle, transfer } => {
                        Got::Response(handle, transfer.payload.to_vec())
                    }
                };
                if let Got::Transfer(h, tid, p) = &got
                    && echo
                    && h.kind == TransferKind::Request
                {
                    self.respond(h, *tid, Command::SIGNATURE, p, out);
                }
                Some(got)
            }
            fn drain(&mut self) -> Vec<Event> {
                std::iter::from_fn(|| self.next_event()).collect()
            }
        }
    };
}
sim_node!(TestNode);
sim_node!(TinyNode);

impl<N: SimNode> Sim<N> {
    fn new(nodes: Vec<N>) -> Self {
        let n = nodes.len();
        Self {
            nodes,
            out: (0..n).map(|_| Outbox::default()).collect(),
            wire: Vec::new(),
            got: Vec::new(),
            events: vec![Vec::new(); n],
            echo: vec![false; n],
            drop: None,
        }
    }

    fn collect_events(&mut self) {
        for (i, n) in self.nodes.iter_mut().enumerate() {
            self.events[i].extend(n.drain());
        }
    }

    fn deliver(&mut self, now: u32) {
        loop {
            let mut sent = Vec::new();
            for (i, o) in self.out.iter_mut().enumerate() {
                sent.extend(o.frames.drain(..).map(|f| (i, f)));
            }
            if sent.is_empty() {
                break;
            }
            for (from, f) in sent {
                self.wire.push((from, f));
                if let Some(d) = self.drop.as_mut()
                    && d(&f, from)
                {
                    continue;
                }
                for j in 0..self.nodes.len() {
                    if j == from {
                        continue;
                    }
                    if let Some(g) = self.nodes[j].frame_on(&f, now, &mut self.out[j], self.echo[j])
                    {
                        self.got.push((j, g));
                    }
                }
            }
        }
        self.collect_events();
    }

    fn step(&mut self, now: u32) {
        for (n, o) in self.nodes.iter_mut().zip(self.out.iter_mut()) {
            n.tick_on(now, o);
        }
        self.deliver(now);
    }

    /// Steps every 10 ms from `from` to `to`, both included.
    fn run(&mut self, from: u32, to: u32) {
        let mut t = from;
        while t.wrapping_sub(from) <= to.wrapping_sub(from) {
            self.step(t);
            t = t.wrapping_add(10);
        }
    }

    /// A frame from a node outside the simulation, heard by every node.
    fn inject(&mut self, f: Frame, now: u32) {
        for j in 0..self.nodes.len() {
            if let Some(g) = self.nodes[j].frame_on(&f, now, &mut self.out[j], self.echo[j]) {
                self.got.push((j, g));
            }
        }
        self.deliver(now);
    }

    fn count(&self, node: usize, id: u8, ev: NodeEvent) -> usize {
        self.events[node]
            .iter()
            .filter(|e| **e == Event::Node { id, event: ev })
            .count()
    }

    fn statuses_from(&self, node: usize) -> usize {
        self.wire
            .iter()
            .filter(|(i, f)| *i == node && is_status(f))
            .count()
    }
}

fn is_status(f: &Frame) -> bool {
    let h = f.header();
    h.kind == TransferKind::Message && h.data_type_id == NodeStatus::ID
}

fn status_frame(source: u8, uptime: u32, tid: u8) -> Frame {
    status_frame_with(source, uptime, tid, Health::Ok, mode::OPERATIONAL, 0)
}

fn status_frame_with(
    source: u8,
    uptime: u32,
    tid: u8,
    health: Health,
    m: u8,
    vendor: u16,
) -> Frame {
    let msg = NodeStatus {
        uptime_sec: uptime,
        health,
        mode: m,
        sub_mode: 0,
        vendor_specific_status_code: vendor,
    };
    let mut buf = [0u8; 7];
    msg.encode(&mut buf).unwrap();
    let h = Header::message(priority::LOW, NodeStatus::ID, source);
    frames(&h, tid, NodeStatus::SIGNATURE, &buf).next().unwrap()
}

fn identity(name: &str) -> Identity {
    let mut unique_id = [0u8; 16];
    for (i, b) in unique_id.iter_mut().enumerate() {
        *b = i as u8 + 1;
    }
    Identity {
        name: name.into(),
        sw_major: 1,
        sw_minor: 2,
        vcs_commit: 0xABCD_EF01,
        hw_major: 3,
        hw_minor: 4,
        unique_id,
    }
}

fn node(name: &str) -> TestNode {
    let mut n = TestNode::new();
    n.set_identity(identity(name));
    n
}

/// Node 10 (index 0) and the DPS as node 61 (index 1).
fn pair() -> Sim<TestNode> {
    Sim::new(vec![node("com.punderworks.amidala"), node(DPS)])
}

fn start_both(s: &mut Sim<TestNode>) {
    assert!(s.nodes[0].start(10, T0));
    assert!(s.nodes[1].start(61, T0));
}

fn alone() -> Sim<TestNode> {
    let mut s = Sim::new(vec![node("com.punderworks.amidala")]);
    s.nodes[0].start(10, T0);
    s
}

fn tiny() -> Sim<TinyNode> {
    let mut s = Sim::new(vec![TinyNode::new()]);
    s.nodes[0].start(10, T0);
    s
}

fn is_service_from(f: &Frame, service: u8, request: bool) -> bool {
    let h = f.header();
    let kind = if request {
        TransferKind::Request
    } else {
        TransferKind::Response
    };
    h.kind == kind && h.data_type_id == service as u16
}

// ---- Start, stop, listen before talk --------------------------------------------------------

#[test]
fn start_rejects_bad_ids() {
    let mut n = TestNode::new();
    assert!(!n.start(0, 0));
    assert!(!n.start(126, 0));
    assert_eq!(n.state(), State::Off);
    assert_eq!(n.node_id(), 0);
    assert!(n.start(125, 0));
    assert_eq!(n.node_id(), 125);
}

#[test]
fn off_node_ignores_everything() {
    let mut n = TestNode::new();
    let mut bus = Outbox::default();
    n.tick(5000, &mut bus);
    assert!(
        n.on_frame(&status_frame(20, 1, 0), 5000, &mut bus)
            .is_none()
    );
    assert_eq!(n.stats().rx_transfers, 0);
    assert_eq!(n.uptime_s(), 0);
    let mut tid = TransferId::default();
    assert!(!n.broadcast(1, 1, &mut tid, 0, &[], &mut bus));
    assert!(
        n.call(&CallSpec::to::<Command>(20), &[], &mut bus)
            .is_none()
    );
    assert!(bus.frames.is_empty());
}

#[test]
fn silent_while_listening_then_status_every_second() {
    let mut s = alone();
    s.run(T0, ONLINE_AT - 10);
    assert_eq!(s.nodes[0].state(), State::Listening);
    assert!(s.wire.is_empty());
    s.step(ONLINE_AT);
    assert_eq!(s.nodes[0].state(), State::Online);
    assert_eq!(s.statuses_from(0), 1);
    s.run(ONLINE_AT + 10, ONLINE_AT + 3000);
    assert_eq!(s.statuses_from(0), 4); // at 0, 1, 2 and 3 s
}

#[test]
fn node_status_carries_own_status() {
    let mut s = pair();
    start_both(&mut s);
    s.nodes[0].set_health(Health::Warning);
    s.nodes[0].set_mode(mode::MAINTENANCE);
    s.nodes[0].set_vendor_status(0x1234);
    assert_eq!(
        (s.nodes[0].health(), s.nodes[0].mode()),
        (Health::Warning, mode::MAINTENANCE)
    );
    s.run(T0, ONLINE_AT + 2500);
    let a = s.nodes[1].find(10).unwrap();
    assert_eq!(a.health, Health::Warning);
    assert_eq!(a.mode, mode::MAINTENANCE);
    assert_eq!(a.vendor_status, 0x1234);
    assert_eq!(a.uptime_s, 3); // last status at 4.0 s after start
    assert!(s.count(1, 10, NodeEvent::Status) >= 3);
}

#[test]
fn status_survives_millis_wrap() {
    let mut s = Sim::new(vec![TestNode::new()]);
    let t0: u32 = 0xFFFF_F000; // wraps about 4 s in
    s.nodes[0].start(10, t0);
    let mut t = t0;
    for _ in 0..=200 {
        s.step(t);
        t = t.wrapping_add(50);
    }
    assert_eq!(s.nodes[0].uptime_s(), 10);
    assert_eq!(s.statuses_from(0), 9); // online at 1.5 s, then every second to 9.5 s
}

// ---- Discovery ------------------------------------------------------------------------------

#[test]
fn discovers_and_identifies_another_node() {
    let mut s = pair();
    start_both(&mut s);
    s.run(T0, ONLINE_AT + 500);
    let b = s.nodes[0].find(61).unwrap();
    assert!(b.online);
    assert_eq!(b.info, Info::Known);
    assert_eq!(b.name.as_slice(), DPS.as_bytes());
    assert_eq!((b.sw_major, b.sw_minor), (1, 2));
    assert_eq!(b.vcs_commit, 0xABCD_EF01);
    assert_eq!((b.hw_major, b.hw_minor), (3, 4));
    assert_eq!(b.unique_id[15], 16);
    // In order: appeared, its status, then identified.
    let ev = &s.events[0];
    assert_eq!(
        ev[0],
        Event::Node {
            id: 61,
            event: NodeEvent::Appeared
        }
    );
    assert_eq!(
        ev[1],
        Event::Node {
            id: 61,
            event: NodeEvent::Status
        }
    );
    assert_eq!(s.count(0, 61, NodeEvent::Identified), 1);
    assert_eq!(s.nodes[0].find_by_name(DPS.as_bytes(), 0).unwrap().id, 61);
    assert!(s.nodes[0].find_by_name(DPS.as_bytes(), 61).is_none());
    assert!(s.nodes[0].find_by_name(b"nobody", 0).is_none());
}

#[test]
fn nodes_heard_while_listening_are_asked_once_online() {
    let mut s = pair();
    s.nodes[1].start(61, 0); // already on the bus
    s.run(0, T0);
    s.nodes[0].start(10, T0);
    s.run(T0 + 10, ONLINE_AT - 10);
    let b = s.nodes[0].find(61).unwrap(); // heard while listening
    assert_eq!(b.info, Info::Unknown);
    assert_eq!(s.wire.iter().filter(|(i, _)| *i == 0).count(), 0);
    s.run(ONLINE_AT, ONLINE_AT + 300);
    assert_eq!(s.nodes[0].find(61).unwrap().info, Info::Known);
}

#[test]
fn get_node_info_unanswered_while_listening() {
    let mut s = pair();
    s.nodes[1].start(61, 0);
    s.run(0, T0);
    s.nodes[0].start(10, T0);
    // b asks a once it hears a and its ask delay is over.
    let delay = s.nodes[1].ask_delay_ms();
    s.run(T0, ONLINE_AT + delay + 1500);
    assert_eq!(s.nodes[1].find(10).unwrap().info, Info::Known);
    assert_eq!(s.count(1, 10, NodeEvent::Identified), 1);
}

#[test]
fn a_node_that_never_answers_gets_no_info() {
    let mut s = alone();
    // Node 50 sends NodeStatus but never answers GetNodeInfo.
    let mut t = T0;
    while t <= ONLINE_AT + 5000 {
        if t.is_multiple_of(1000) {
            s.inject(status_frame(50, (t - T0) / 1000 + 100, (t / 1000) as u8), t);
        }
        s.step(t);
        t += 10;
    }
    let n = s.nodes[0].find(50).unwrap();
    assert_eq!(n.info, Info::NoAnswer);
    assert_eq!(s.count(0, 50, NodeEvent::NoInfo), 1);
    let asked = s
        .wire
        .iter()
        .filter(|(_, f)| is_service_from(f, GetNodeInfo::ID, true))
        .count();
    assert_eq!(asked, INFO_TRIES as usize);
}

#[test]
fn restart_keeps_identity_until_answered_again() {
    let mut s = pair();
    start_both(&mut s);
    s.run(T0, ONLINE_AT + 5000);
    assert_eq!(s.nodes[0].find(61).unwrap().info, Info::Known);
    // b reboots: its uptime goes back to 0. Drop its first GetNodeInfo answer so the refresh is
    // visible for a while.
    s.nodes[1].start(61, ONLINE_AT + 5010);
    let mut dropped = false;
    s.drop = Some(Box::new(move |f, from| {
        if from == 1 && is_service_from(f, GetNodeInfo::ID, false) && !dropped {
            dropped = f.tail().unwrap().end;
            return true;
        }
        false
    }));
    s.run(ONLINE_AT + 5010, ONLINE_AT + 5010 + LISTEN_MS + 300);
    assert_eq!(s.count(0, 61, NodeEvent::Restarted), 1);
    let b = s.nodes[0].find(61).unwrap();
    assert_eq!(b.info, Info::Known);
    assert!(b.refreshing);
    assert_eq!(b.name.as_slice(), DPS.as_bytes()); // kept
    assert!(s.nodes[0].find_by_name(DPS.as_bytes(), 0).is_some());
    s.run(ONLINE_AT + 6900, ONLINE_AT + 9000);
    assert!(!s.nodes[0].find(61).unwrap().refreshing);
    assert_eq!(s.count(0, 61, NodeEvent::Identified), 2);
}

#[test]
fn offline_and_back_online() {
    let mut s = pair();
    start_both(&mut s);
    s.run(T0, ONLINE_AT + 2000);
    s.drop = Some(Box::new(|_, _| true));
    s.run(ONLINE_AT + 2010, ONLINE_AT + 6000);
    assert_eq!(s.count(0, 61, NodeEvent::Offline), 1);
    assert!(!s.nodes[0].find(61).unwrap().online);
    assert!(s.nodes[0].find_by_name(DPS.as_bytes(), 0).is_none());
    s.drop = None;
    s.run(ONLINE_AT + 6010, ONLINE_AT + 8000);
    assert_eq!(s.count(0, 61, NodeEvent::BackOnline), 1);
    assert!(s.nodes[0].find(61).unwrap().online);
    assert_eq!(s.count(0, 61, NodeEvent::Identified), 2); // asked again
}

#[test]
fn any_transfer_brings_a_node_back_online() {
    let mut s = alone();
    s.nodes[0].subscribe(Subscription {
        kind: TransferKind::Message,
        data_type_id: TEST_MSG,
        signature: TEST_SIG,
        accept_from: None,
    });
    s.run(T0, ONLINE_AT);
    s.inject(status_frame(20, 1, 0), ONLINE_AT);
    s.run(ONLINE_AT, ONLINE_AT + 3500);
    assert!(!s.nodes[0].find(20).unwrap().online);
    let h = Header::message(priority::MEDIUM, TEST_MSG, 20);
    let f = frames(&h, 0, TEST_SIG, &[1, 2, 3]).next().unwrap();
    s.inject(f, ONLINE_AT + 3510);
    assert!(s.nodes[0].find(20).unwrap().online);
    assert_eq!(s.count(0, 20, NodeEvent::BackOnline), 1);
    assert_eq!(s.got.len(), 1);
}

#[test]
fn a_full_table_never_evicts_an_online_node_for_an_unpinned_one() {
    let mut s = tiny();
    s.inject(status_frame(20, 1, 0), T0);
    s.inject(status_frame(21, 1, 0), T0);
    s.inject(status_frame(22, 1, 0), T0 + 100);
    assert!(s.nodes[0].find(22).is_none());
    assert_eq!(s.nodes[0].stats().table_full, 1);
    // 21 goes quiet; 20 keeps talking; 22 then takes 21's row.
    let mut t = T0 + 100;
    while t <= T0 + 4000 {
        if t.is_multiple_of(1000) {
            s.inject(status_frame(20, (t - T0) / 1000 + 1, (t / 1000) as u8), t);
        }
        s.nodes[0].tick(t, &mut s.out[0]);
        t += 100;
    }
    assert!(!s.nodes[0].find(21).unwrap().online);
    s.inject(status_frame(22, 5, 0), t);
    assert!(s.nodes[0].find(22).is_some());
    assert!(s.nodes[0].find(21).is_none());
    assert!(s.nodes[0].find(20).is_some());
}

#[test]
fn pins() {
    let mut a = TinyNode::new();
    assert!(!a.pin(0));
    assert!(!a.pin(128));
    assert!(!a.pinned(0));
    assert_eq!(a.max_pins(), 4);
    for id in 30..34 {
        assert!(a.pin(id));
    }
    assert!(a.pin(30)); // already pinned
    assert!(!a.pin(99));
    assert!(a.pinned(31));
    a.unpin(31);
    assert!(!a.pinned(31));
    assert!(a.pin(99));
    // Pins outlive stop() and start().
    a.start(10, T0);
    a.stop();
    assert!(a.pinned(99));
    // A board chooses how many it holds.
    let mut many = Node::<4, 2, 12>::new();
    assert_eq!(many.max_pins(), 12);
    for id in 70..82 {
        assert!(many.pin(id));
    }
    assert!(!many.pin(82));
}

#[test]
fn a_pinned_node_takes_the_quietest_row() {
    let mut s = tiny();
    s.inject(status_frame(20, 1, 0), T0);
    s.inject(status_frame(21, 1, 0), T0 + 50);
    s.nodes[0].tick(T0 + 100, &mut s.out[0]);
    s.inject(status_frame(22, 1, 0), T0 + 100); // unpinned: no room
    assert!(s.nodes[0].find(22).is_none());
    assert!(s.nodes[0].pin(22));
    s.inject(status_frame(22, 1, 1), T0 + 200);
    assert!(s.nodes[0].find(22).is_some());
    assert!(s.nodes[0].find(20).is_none()); // heard from before 21
    assert!(s.nodes[0].find(21).is_some());
    assert_eq!(s.count(0, 20, NodeEvent::Offline), 1);
    assert_eq!(s.count(0, 22, NodeEvent::Appeared), 1);
    assert_eq!(s.nodes[0].stats().evicted, 1);
    assert_eq!(s.nodes[0].stats().table_full, 1);

    // A table of pinned nodes has no row for another.
    assert!(s.nodes[0].pin(21));
    assert!(s.nodes[0].pin(23));
    s.inject(status_frame(23, 1, 0), T0 + 300);
    assert!(s.nodes[0].find(23).is_none());
    assert_eq!(s.nodes[0].stats().table_full, 2);
}

#[test]
fn a_pinned_offline_node_keeps_its_row() {
    let mut s = tiny();
    assert!(s.nodes[0].pin(20));
    s.inject(status_frame(20, 1, 0), T0); // pinned, then quiet
    s.inject(status_frame(21, 1, 0), T0 + 500); // quiet later
    let mut t = T0;
    while t <= T0 + 4000 {
        s.nodes[0].tick(t, &mut s.out[0]);
        t += 100;
    }
    s.collect_events();
    assert!(!s.nodes[0].find(20).unwrap().online);
    assert!(!s.nodes[0].find(21).unwrap().online);
    s.inject(status_frame(22, 1, 0), T0 + 4100); // takes 21's row, not 20's older one
    assert!(s.nodes[0].find(22).is_some());
    assert!(s.nodes[0].find(21).is_none());
    assert!(s.nodes[0].find(20).is_some());
    s.inject(status_frame(23, 1, 0), T0 + 4200); // no row left
    assert!(s.nodes[0].find(23).is_none());
    s.inject(status_frame(20, 6, 1), T0 + 4300);
    assert!(s.nodes[0].find(20).unwrap().online);
    assert_eq!(s.count(0, 20, NodeEvent::BackOnline), 1);
    assert_eq!(s.nodes[0].stats().evicted, 0);
    assert_eq!(s.nodes[0].node_capacity(), 2);
    assert_eq!(s.nodes[0].node_at(0).id, 20);
}

#[test]
fn only_whole_node_status_frames_count() {
    let mut s = alone();
    s.run(T0, ONLINE_AT);
    let before = s.nodes[0].stats().rx_transfers;
    let mut start = status_frame(20, 5, 0);
    start.data[7] &= !0x40; // start, no end
    s.inject(start, ONLINE_AT);
    let mut end = status_frame(21, 5, 0);
    end.data[7] &= !0x80; // end, no start
    s.inject(end, ONLINE_AT);
    let mut short = status_frame(22, 5, 0);
    short.len = 5;
    short.data[4] = 0xC0;
    s.inject(short, ONLINE_AT);
    s.inject(status_frame(0, 5, 0), ONLINE_AT); // anonymous
    for id in [20, 21, 22, 0] {
        assert!(s.nodes[0].find(id).is_none());
    }
    assert_eq!(s.nodes[0].stats().rx_transfers, before);

    s.inject(
        status_frame_with(23, 5, 3, Health::Warning, 2, 0x1234),
        ONLINE_AT,
    );
    s.inject(
        status_frame_with(23, 6, 3, Health::Warning, 2, 0x1234),
        ONLINE_AT + 10,
    ); // same tid
    let n = s.nodes[0].find(23).unwrap();
    assert_eq!(n.uptime_s, 6);
    assert_eq!(
        (n.health, n.mode, n.vendor_status),
        (Health::Warning, 2, 0x1234)
    );
    assert_eq!(s.nodes[0].stats().rx_transfers, before + 2);
}

#[test]
fn ask_delay_spreads_by_node_id() {
    let mut a = TestNode::new();
    assert_eq!(a.ask_delay_ms(), 0); // off
    a.start(10, T0);
    assert_eq!(a.ask_delay_ms(), 250);
    a.start(125, T0);
    assert_eq!(a.ask_delay_ms(), 61 * ASK_STEP_MS);
    let mut per_step = [0u8; ASK_STEPS as usize];
    for id in 1..=125u8 {
        per_step[(id % ASK_STEPS) as usize] += 1;
    }
    assert!(per_step.iter().all(|&n| n <= 2));
}

/// A GetNodeInfo request frame from node 33 to `dest`.
fn info_request(dest: u8, tail: u8, len: usize) -> Frame {
    let h = Header::request(priority::HIGH, GetNodeInfo::ID, 33, dest);
    let mut data = [0u8; 8];
    data[len - 1] = tail;
    Frame::new(h.can_id(), &data[..len]).unwrap()
}

#[test]
fn node_info_requests_are_answered_from_the_frame() {
    let mut s = alone();
    s.run(T0, ONLINE_AT + 100);
    let now = ONLINE_AT + 100;
    let replies = |s: &Sim<TestNode>| {
        s.wire
            .iter()
            .filter(|(_, f)| is_service_from(f, GetNodeInfo::ID, false) && f.tail().unwrap().start)
            .count()
    };
    let before = s.nodes[0].stats().rx_transfers;
    s.wire.clear();
    s.inject(info_request(11, 0xC5, 1), now); // for node 11
    s.inject(info_request(10, 0x85, 1), now); // start, no end
    s.inject(info_request(10, 0xC5, 2), now); // not empty
    assert_eq!(replies(&s), 0);
    assert_eq!(s.nodes[0].stats().rx_transfers, before);

    s.inject(info_request(10, 0xC5, 1), now);
    assert_eq!(replies(&s), 1);
    assert_eq!(s.nodes[0].stats().rx_transfers, before + 1);
    let first = s
        .wire
        .iter()
        .find(|(_, f)| f.header().kind == TransferKind::Response)
        .unwrap()
        .1;
    let h = first.header();
    assert_eq!(h.destination, 33); // to the asker
    assert_eq!(h.source, 10);
    assert_eq!(h.priority, priority::HIGH);
    assert_eq!(first.tail().unwrap().transfer_id, 5); // its transfer ID

    // The answer decodes to this node's identity.
    let mut rx = Reassembler::<1, 512>::new(33);
    let mut res = None;
    for (_, f) in &s.wire {
        if let Ok(Some(t)) = rx.accept(f, now, |h| {
            (h.kind == TransferKind::Response).then_some(GetNodeInfo::SIGNATURE)
        }) {
            res = Some(GetNodeInfoResponse::decode(t.payload).unwrap());
        }
    }
    let res = res.unwrap();
    assert_eq!(res.name.as_slice(), b"com.punderworks.amidala");
    assert_eq!(res.software_version.vcs_commit, 0xABCD_EF01);
    assert_eq!(res.hardware_version.unique_id[0], 1);

    s.inject(info_request(10, 0xC5, 1), now + 10); // a repeat is answered again
    assert_eq!(replies(&s), 2);
}

#[test]
fn long_names_are_cut_and_unknown_commit_is_left_out() {
    let mut s = alone();
    let long = "x".repeat(100);
    s.nodes[0].set_identity(Identity {
        vcs_commit: 0,
        ..identity(&long)
    });
    assert_eq!(s.nodes[0].identity().name.len(), 80);
    s.run(T0, ONLINE_AT);
    s.inject(info_request(10, 0xC1, 1), ONLINE_AT);
    let mut rx = Reassembler::<1, 512>::new(33);
    let mut res = None;
    for (_, f) in &s.wire {
        if let Ok(Some(t)) = rx.accept(f, ONLINE_AT, |h| {
            (h.kind == TransferKind::Response).then_some(GetNodeInfo::SIGNATURE)
        }) {
            res = Some(GetNodeInfoResponse::decode(t.payload).unwrap());
        }
    }
    let res = res.unwrap();
    assert_eq!(res.name.len(), 80);
    assert_eq!(res.software_version.optional_field_flags, 0);
    assert_eq!(res.software_version.vcs_commit, 0);
}

#[test]
fn identity_from_the_app_descriptor() {
    let d = AppDescriptor::new(DPS, 2, 0, 1, 0, 3, 7, 0x1a2b_3c4d);
    let id = identity_from(&d, 1);
    assert_eq!(id.name.as_slice(), DPS.as_bytes());
    assert_eq!(
        (id.sw_major, id.sw_minor, id.vcs_commit),
        (0, 3, 0x1a2b_3c4d)
    );
    assert_eq!((id.hw_major, id.hw_minor), (2, 1));
}

#[test]
fn discovery_tries_that_cannot_be_queued_are_not_counted() {
    let mut s = Sim::new(vec![TinyNode::new(), TinyNode::new()]);
    s.nodes[1].set_identity(identity("com.punderworks.body"));
    s.nodes[0].start(10, T0);
    s.run(T0, ONLINE_AT);
    // Fill a's pending table with calls nobody answers.
    let spec = |dest| CallSpec {
        timeout_ms: 60000,
        ..CallSpec::to::<Command>(dest)
    };
    let h1 = s.nodes[0].call(&spec(99), &[1], &mut s.out[0]).unwrap();
    let h2 = s.nodes[0].call(&spec(98), &[1], &mut s.out[0]).unwrap();
    assert!(s.nodes[0].call(&spec(97), &[1], &mut s.out[0]).is_none()); // no slot
    s.nodes[1].start(61, ONLINE_AT);
    s.run(ONLINE_AT, ONLINE_AT + 8000); // long enough to use up INFO_TRIES if counted
    assert_eq!(s.nodes[0].find(61).unwrap().info, Info::Unknown);
    s.nodes[0].cancel(h1);
    s.run(ONLINE_AT + 8010, ONLINE_AT + 8500);
    assert_eq!(s.nodes[0].find(61).unwrap().info, Info::Known);
    s.nodes[0].cancel(h2);
}

// ---- Calls ----------------------------------------------------------------------------------

fn command_pair() -> Sim<TestNode> {
    let mut s = pair();
    assert!(s.nodes[1].subscribe(Subscription::request::<Command>()));
    s.echo[1] = true;
    start_both(&mut s);
    s.run(T0, ONLINE_AT + 100);
    s
}

fn responses(s: &Sim<TestNode>, node: usize) -> Vec<(u16, Vec<u8>)> {
    s.got
        .iter()
        .filter_map(|(i, g)| match g {
            Got::Response(h, p) if *i == node => Some((*h, p.clone())),
            _ => None,
        })
        .collect()
}

#[test]
fn call_gets_its_response() {
    let mut s = command_pair();
    let now = ONLINE_AT + 100;
    let payload: Vec<u8> = (0..20).collect(); // several frames each way
    let h = s.nodes[0]
        .call(&CallSpec::to::<Command>(61), &payload, &mut s.out[0])
        .unwrap();
    assert!(s.nodes[0].pending(h));
    s.deliver(now);
    assert_eq!(responses(&s, 0), vec![(h, payload)]);
    assert!(!s.nodes[0].pending(h));
    // The server got the request as a transfer of its own.
    assert!(
        s.got.iter().any(|(i, g)| *i == 1
            && matches!(g, Got::Transfer(h, _, _) if h.kind == TransferKind::Request))
    );
}

#[test]
fn calls_refused_when_not_online_or_too_big_to_retry() {
    let mut s = alone();
    let spec = CallSpec::to::<Command>(61);
    assert!(s.nodes[0].call(&spec, &[], &mut s.out[0]).is_none()); // listening
    s.run(T0, ONLINE_AT);
    let retried = CallSpec { tries: 2, ..spec };
    assert!(s.nodes[0].call(&retried, &[0; 65], &mut s.out[0]).is_none());
    assert!(s.nodes[0].call(&retried, &[0; 64], &mut s.out[0]).is_some());
    assert!(s.nodes[0].call(&spec, &[0; 65], &mut s.out[0]).is_some()); // one try keeps nothing
}

#[test]
fn single_try_times_out_without_resending() {
    let mut s = alone();
    s.run(T0, ONLINE_AT);
    let h = s.nodes[0]
        .call(&CallSpec::to::<Command>(61), &[1], &mut s.out[0])
        .unwrap();
    s.run(ONLINE_AT + 10, ONLINE_AT + 2000);
    let sent = s
        .wire
        .iter()
        .filter(|(_, f)| is_service_from(f, Command::ID, true))
        .count();
    assert_eq!(sent, 1);
    assert_eq!(
        s.events[0],
        vec![Event::CallEnded {
            handle: h,
            status: CallStatus::Timeout
        }]
    );
}

/// The transfer IDs of the requests node `from` sent for `Command`.
fn request_tids(s: &Sim<TestNode>, from: usize) -> Vec<u8> {
    s.wire
        .iter()
        .filter(|(i, f)| *i == from && is_service_from(f, Command::ID, true))
        .map(|(_, f)| f.tail().unwrap().transfer_id)
        .collect()
}

fn response_frame(from: u8, to: u8, tid: u8, payload: &[u8]) -> Frame {
    let req = Header::request(priority::MEDIUM, Command::ID, to, from);
    frames(&Header::response_to(&req), tid, Command::SIGNATURE, payload)
        .next()
        .unwrap()
}

#[test]
fn retry_uses_a_new_transfer_id_and_drops_the_late_reply() {
    let mut s = alone();
    s.run(T0, ONLINE_AT);
    let spec = CallSpec {
        tries: 2,
        ..CallSpec::to::<Command>(61)
    };
    let h = s.nodes[0].call(&spec, &[7], &mut s.out[0]).unwrap();
    s.run(ONLINE_AT + 10, ONLINE_AT + 1000);
    assert_eq!(request_tids(&s, 0), vec![0, 1]);
    s.inject(response_frame(61, 10, 0, &[1]), ONLINE_AT + 1010); // late reply to the first try
    assert!(s.got.is_empty());
    assert!(s.nodes[0].pending(h));
    s.inject(response_frame(61, 10, 1, &[2]), ONLINE_AT + 1020);
    assert_eq!(s.got, vec![(0, Got::Response(h, vec![2]))]);
}

#[test]
fn retries_give_up_after_the_last_try() {
    let mut s = alone();
    s.run(T0, ONLINE_AT);
    let spec = CallSpec {
        tries: 3,
        timeout_ms: 200,
        ..CallSpec::to::<Command>(61)
    };
    let h = s.nodes[0].call(&spec, &[7], &mut s.out[0]).unwrap();
    s.run(ONLINE_AT + 10, ONLINE_AT + 1000);
    assert_eq!(request_tids(&s, 0), vec![0, 1, 2]);
    assert!(!s.nodes[0].pending(h));
    assert!(s.events[0].contains(&Event::CallEnded {
        handle: h,
        status: CallStatus::Timeout
    }));
}

#[test]
fn several_calls_to_one_service_match_by_transfer_id() {
    let mut s = alone();
    s.run(T0, ONLINE_AT);
    let spec = CallSpec::to::<Command>(61);
    let h1 = s.nodes[0].call(&spec, &[1], &mut s.out[0]).unwrap();
    let h2 = s.nodes[0].call(&spec, &[2], &mut s.out[0]).unwrap();
    s.deliver(ONLINE_AT);
    assert_eq!(request_tids(&s, 0), vec![0, 1]);
    s.inject(response_frame(61, 10, 1, &[22]), ONLINE_AT + 10);
    s.inject(response_frame(61, 10, 0, &[11]), ONLINE_AT + 20);
    assert_eq!(
        s.got,
        vec![
            (0, Got::Response(h2, vec![22])),
            (0, Got::Response(h1, vec![11]))
        ]
    );
    // A response from another node, or for no call, is dropped.
    s.inject(response_frame(62, 10, 2, &[1]), ONLINE_AT + 30);
    assert_eq!(s.got.len(), 2);
}

#[test]
fn cancel_and_stop_end_calls_with_cancelled() {
    let mut s = alone();
    s.run(T0, ONLINE_AT);
    let spec = CallSpec::to::<Command>(61);
    let h1 = s.nodes[0].call(&spec, &[1], &mut s.out[0]).unwrap();
    let h2 = s.nodes[0].call(&spec, &[2], &mut s.out[0]).unwrap();
    s.nodes[0].cancel(h1);
    s.nodes[0].cancel(h1); // only once
    assert!(!s.nodes[0].pending(h1));
    s.nodes[0].stop();
    assert_eq!(s.nodes[0].state(), State::Off);
    s.collect_events();
    let ended: Vec<_> = s.events[0]
        .iter()
        .filter(|e| matches!(e, Event::CallEnded { .. }))
        .copied()
        .collect();
    assert_eq!(
        ended,
        vec![
            Event::CallEnded {
                handle: h1,
                status: CallStatus::Cancelled
            },
            Event::CallEnded {
                handle: h2,
                status: CallStatus::Cancelled
            },
        ]
    );
    // Stop forgot the table and the transfer IDs.
    assert!(s.nodes[0].find(61).is_none());
    s.nodes[0].start(10, ONLINE_AT + 100);
    s.run(ONLINE_AT + 100, ONLINE_AT + 100 + LISTEN_MS);
    s.wire.clear();
    s.nodes[0].call(&spec, &[3], &mut s.out[0]).unwrap();
    s.deliver(ONLINE_AT + 100 + LISTEN_MS);
    assert_eq!(request_tids(&s, 0), vec![0]);
}

// ---- Subscriptions --------------------------------------------------------------------------

fn only_from_known(info: Option<&NodeInfo>, _source: u8) -> bool {
    info.is_some_and(|n| n.info == Info::Known)
}

#[test]
fn subscription_receives_and_source_filter_drops() {
    let mut s = alone();
    let sub = Subscription {
        kind: TransferKind::Message,
        data_type_id: TEST_MSG,
        signature: TEST_SIG,
        accept_from: None,
    };
    assert!(s.nodes[0].subscribe(sub.accept_from(only_from_known)));
    s.run(T0, ONLINE_AT);
    let long: Vec<u8> = (0..30).collect();
    let h = Header::message(priority::MEDIUM, TEST_MSG, 20);
    for f in frames(&h, 0, TEST_SIG, &long) {
        s.inject(f, ONLINE_AT);
    }
    assert!(s.got.is_empty()); // 20 isn't known
    let mut s = alone();
    assert!(s.nodes[0].subscribe(sub));
    s.run(T0, ONLINE_AT);
    for f in frames(&h, 3, TEST_SIG, &long) {
        s.inject(f, ONLINE_AT);
    }
    assert_eq!(s.got, vec![(0, Got::Transfer(h, 3, long))]);
    // A message nobody subscribed to is dropped.
    let other = Header::message(priority::MEDIUM, TEST_MSG + 1, 20);
    s.inject(frames(&other, 0, 0, &[1]).next().unwrap(), ONLINE_AT);
    assert_eq!(s.got.len(), 1);
}

#[test]
fn registration_limits() {
    let mut n = TinyNode::new();
    assert!(!n.subscribe(Subscription {
        kind: TransferKind::Response,
        ..Subscription::request::<Command>()
    }));
    assert!(n.subscribe(Subscription::request::<Command>()));
    assert!(n.subscribe(Subscription::message::<NodeStatus>()));
    assert!(!n.subscribe(Subscription::request::<GetNodeInfo>()));
}

#[test]
fn stop_and_start_with_a_new_id_keeps_subscriptions() {
    let mut s = command_pair();
    s.nodes[1].start(62, ONLINE_AT + 200);
    assert_eq!(s.nodes[1].node_id(), 62);
    s.run(ONLINE_AT + 200, ONLINE_AT + 200 + LISTEN_MS);
    let h = s.nodes[0]
        .call(&CallSpec::to::<Command>(62), &[9], &mut s.out[0])
        .unwrap();
    s.deliver(ONLINE_AT + 200 + LISTEN_MS);
    assert_eq!(responses(&s, 0), vec![(h, vec![9])]);
}

// ---- Node ID conflicts ----------------------------------------------------------------------

#[test]
fn own_id_heard_while_listening_is_a_conflict() {
    let mut s = alone();
    s.inject(status_frame(10, 500, 0), T0 + 100);
    assert_eq!(s.nodes[0].state(), State::IdConflict);
    assert_eq!(s.nodes[0].stats().id_conflicts, 1);
    s.run(T0 + 100, ONLINE_AT + 2000);
    assert!(s.wire.is_empty()); // never sends
}

#[test]
fn echo_of_own_status_is_not_a_conflict() {
    let mut s = alone();
    s.run(T0, ONLINE_AT + 2000);
    let echo = s.wire.iter().rev().find(|(_, f)| is_status(f)).unwrap().1;
    s.inject(echo, ONLINE_AT + 2010);
    assert_eq!(s.nodes[0].state(), State::Online);
    assert_eq!(s.nodes[0].stats().own_id_echoes, 1);
    assert!(s.nodes[0].find(10).is_none());
}

#[test]
fn another_node_with_our_id_online_is_a_conflict_but_we_keep_receiving() {
    let mut s = alone();
    s.nodes[0].subscribe(Subscription {
        kind: TransferKind::Message,
        data_type_id: TEST_MSG,
        signature: TEST_SIG,
        accept_from: None,
    });
    s.run(T0, ONLINE_AT + 2000);
    let h = s.nodes[0]
        .call(&CallSpec::to::<Command>(61), &[1], &mut s.out[0])
        .unwrap();
    s.inject(status_frame(10, 500, 0), ONLINE_AT + 2010);
    assert_eq!(s.nodes[0].state(), State::IdConflict);
    assert!(s.events[0].contains(&Event::CallEnded {
        handle: h,
        status: CallStatus::Cancelled
    }));
    let m = Header::message(priority::MEDIUM, TEST_MSG, 20);
    s.inject(
        frames(&m, 0, TEST_SIG, &[1]).next().unwrap(),
        ONLINE_AT + 2020,
    );
    assert_eq!(s.got.len(), 1);
    // Further frames with our ID are only counted.
    s.inject(status_frame(10, 600, 1), ONLINE_AT + 2030);
    assert_eq!(s.nodes[0].stats().id_conflicts, 1);
    assert_eq!(s.nodes[0].stats().own_id_echoes, 1);
}

// ---- The transmit queue ---------------------------------------------------------------------

#[test]
fn refused_frames_are_offered_again() {
    let mut s = alone();
    s.out[0].refuse = true;
    s.run(T0, ONLINE_AT + 100);
    assert!(s.wire.is_empty());
    assert!(s.nodes[0].stats().bus_refused > 0);
    assert_eq!(s.nodes[0].queue_stats().used, 1);
    s.out[0].refuse = false;
    s.step(ONLINE_AT + 110);
    assert_eq!(s.statuses_from(0), 1);
    assert_eq!(s.nodes[0].queue_free(), 64);
}

#[test]
fn a_full_queue_counts_and_refuses() {
    let mut s = Sim::new(vec![Node::<2, 2, 0, 4, 16, 4, 4>::new()]);
    s.nodes[0].start(10, T0);
    let mut tid = TransferId::default();
    let mut bus = Outbox {
        refuse: true,
        ..Default::default()
    };
    s.nodes[0].tick(ONLINE_AT, &mut bus); // online; its NodeStatus waits in the queue
    assert!(s.nodes[0].broadcast(
        TEST_MSG,
        TEST_SIG,
        &mut tid,
        priority::LOW,
        &[0; 12],
        &mut bus
    ));
    assert_eq!(tid.value(), 1);
    assert!(!s.nodes[0].broadcast(
        TEST_MSG,
        TEST_SIG,
        &mut tid,
        priority::LOW,
        &[0; 12],
        &mut bus
    ));
    assert_eq!(tid.value(), 1); // not used
    assert!(
        s.nodes[0]
            .call(&CallSpec::to::<Command>(61), &[0; 12], &mut bus)
            .is_none()
    );
    assert_eq!(s.nodes[0].stats().tx_queue_full, 2);
    assert_eq!(s.nodes[0].queue_stats().peak, 3);
}

impl SimNode for Node<2, 2, 0, 4, 16, 4, 4> {
    fn tick_on(&mut self, now: u32, out: &mut Outbox) {
        self.tick(now, out);
    }
    fn frame_on(&mut self, f: &Frame, now: u32, out: &mut Outbox, _: bool) -> Option<Got> {
        self.on_frame(f, now, out)
            .map(|_| Got::Response(0, Vec::new()))
    }
    fn drain(&mut self) -> Vec<Event> {
        std::iter::from_fn(|| self.next_event()).collect()
    }
}

#[test]
fn a_retry_waits_for_room_in_the_queue_and_gives_up_if_none() {
    let mut s = alone();
    s.run(T0, ONLINE_AT);
    let spec = CallSpec {
        tries: 2,
        timeout_ms: 500,
        ..CallSpec::to::<Command>(61)
    };
    let h = s.nodes[0].call(&spec, &[1], &mut s.out[0]).unwrap();
    s.deliver(ONLINE_AT);
    // Fill the queue with a refusing bus, then let the first try time out.
    s.out[0].refuse = true;
    let mut tid = TransferId::default();
    while s.nodes[0].broadcast(
        TEST_MSG,
        TEST_SIG,
        &mut tid,
        priority::LOWEST,
        &[0; 7],
        &mut s.out[0],
    ) {}
    s.run(ONLINE_AT + 10, ONLINE_AT + 600);
    assert!(s.nodes[0].pending(h)); // waiting for room
    // A reply to the old try no longer counts.
    s.inject(response_frame(61, 10, 0, &[1]), ONLINE_AT + 610);
    assert!(s.got.is_empty());
    s.run(ONLINE_AT + 620, ONLINE_AT + 1200);
    assert!(!s.nodes[0].pending(h));
    assert!(s.events[0].contains(&Event::CallEnded {
        handle: h,
        status: CallStatus::Timeout
    }));
}

#[test]
fn a_full_receive_table_drops_and_counts_transfers() {
    let mut s = tiny(); // one multi-frame transfer at a time
    s.nodes[0].subscribe(Subscription {
        kind: TransferKind::Message,
        data_type_id: TEST_MSG,
        signature: TEST_SIG,
        accept_from: None,
    });
    s.run(T0, ONLINE_AT);
    let long: Vec<u8> = (0..20).collect();
    let a: Vec<_> = frames(
        &Header::message(priority::MEDIUM, TEST_MSG, 20),
        0,
        TEST_SIG,
        &long,
    )
    .collect();
    let b: Vec<_> = frames(
        &Header::message(priority::MEDIUM, TEST_MSG, 21),
        0,
        TEST_SIG,
        &long,
    )
    .collect();
    s.inject(a[0], ONLINE_AT);
    s.inject(b[0], ONLINE_AT); // no slot
    assert_eq!(s.nodes[0].stats().rx_out_of_memory, 1);
    for f in &a[1..] {
        s.inject(*f, ONLINE_AT);
    }
    assert_eq!(s.got.len(), 1);
}

#[test]
fn the_event_queue_counts_what_it_drops() {
    let mut a = Node::<8, 1, 0, 1, 1, 1, 8, 1, 8, 2>::new();
    let mut bus = Outbox::default();
    a.start(10, T0);
    a.on_frame(&status_frame(20, 1, 0), T0, &mut bus); // appeared, status
    a.on_frame(&status_frame(21, 1, 0), T0, &mut bus); // two more, dropped
    assert_eq!(a.stats().events_lost, 2);
    assert_eq!(
        a.next_event(),
        Some(Event::Node {
            id: 20,
            event: NodeEvent::Appeared
        })
    );
    assert_eq!(
        a.next_event(),
        Some(Event::Node {
            id: 20,
            event: NodeEvent::Status
        })
    );
    assert_eq!(a.next_event(), None);
}
