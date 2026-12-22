//! `update::updater` and `update::file_server` on a simulated bus: Amidala (node 10) updates a
//! body (node 61) that reads the image with file.Read and restarts into the version the test
//! says. Follows the C++ suite (`test/test_updater`) case for case.

use pundercan::dronecan::client::CallSpec;
use pundercan::dronecan::frame::{Frame, Header, TransferKind};
use pundercan::dronecan::node_core::{
    CanBus, Event, Identity, Info, Node, NodeInfo, OFFLINE_MS, Received, Subscription,
    identity_from,
};
use pundercan::dronecan::types::file::{
    BeginFirmwareUpdate, BeginFirmwareUpdateResponse, Path, Read, ReadRequest, ReadResponse,
};
use pundercan::dronecan::types::protocol::{GetNodeInfo, mode};
use pundercan::dronecan::types::{Bytes, Payload, Service};
use pundercan::update::descriptor::AppDescriptor;
use pundercan::update::file_server::{FileServer, ImageSource};
use pundercan::update::updater::{
    BACK_MS, BEGIN_TIMEOUT_MS, NO_READ_MS, SETTLE_MS, State, UpdateResult, Updater, fits,
};

type TestNode = Node<16, 8, 8, 8, 64, 16, 128, 4, 512, 64>;

const T0: u32 = 1000;
const BODY: &str = "com.punderworks.body";
const OLD: AppDescriptor = AppDescriptor::new(BODY, 1, 0, 3, 2, 0, 0, 0x1111);
const NEW: AppDescriptor = AppDescriptor::new(BODY, 1, 0, 3, 2, 1, 0, 0x2222);
const OTHER: AppDescriptor = AppDescriptor::new(BODY, 1, 0, 3, 9, 9, 0, 0x9999);
const WIRELESS: AppDescriptor = AppDescriptor::new("com.punderworks.wireless", 1, 0, 3, 1, 0, 0, 0);

fn image_with(d: Option<&AppDescriptor>, size: usize, copies: usize) -> Vec<u8> {
    let mut img: Vec<u8> = (0..size).map(|i| (i * 29 + 5) as u8).collect();
    for c in 0..copies {
        if let Some(d) = d {
            img[0x100 + c * 96..0x100 + c * 96 + 80].copy_from_slice(&d.to_bytes());
        }
    }
    img
}

#[derive(Default)]
struct MemImage {
    bytes: Vec<u8>,
    fail_read: bool,
}

impl ImageSource for MemImage {
    fn path(&self) -> &[u8] {
        b"f3"
    }
    fn size(&self) -> u32 {
        self.bytes.len() as u32
    }
    fn read(&mut self, offset: u32, buf: &mut [u8]) -> Option<usize> {
        if self.fail_read {
            return None;
        }
        let off = (offset as usize).min(self.bytes.len());
        let n = (self.bytes.len() - off).min(buf.len());
        buf[..n].copy_from_slice(&self.bytes[off..off + n]);
        Some(n)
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

fn identity(d: &AppDescriptor, hw_minor: u8) -> Identity {
    identity_from(d, hw_minor)
}

/// The body's side, scripted: accepts (or refuses) BeginFirmwareUpdate, reads the whole image
/// one request at a time, then restarts.
#[derive(Default)]
struct Body {
    refusal: Option<&'static [u8]>,
    /// Leaves SOFTWARE_UPDATE after the last read instead of restarting.
    gives_up: bool,
    /// Accepts, but doesn't read (it hands the update to its bootloader).
    hold: bool,
    reading: bool,
    offset: u64,
    call: Option<u16>,
    data: Vec<u8>,
    restart_at: Option<u32>,
}

struct Rig {
    amidala: TestNode,
    body: TestNode,
    wa: Wire,
    wb: Wire,
    server: FileServer,
    updater: Updater,
    image: MemImage,
    script: Body,
    now: u32,
    boots_into: AppDescriptor,
    restarts_at_all: bool,
    boot_at: Option<u32>,
    boot_delay: u32,
    /// The mode it boots into.
    boot_mode: u8,
    /// Drop the body's frames for which this is true.
    drop: Option<fn(&Frame) -> bool>,
}

impl Rig {
    fn new(img: Vec<u8>) -> Self {
        let mut r = Rig {
            amidala: TestNode::new(),
            body: TestNode::new(),
            wa: Wire::default(),
            wb: Wire::default(),
            server: FileServer::new(),
            updater: Updater::new(),
            image: MemImage {
                bytes: img,
                fail_read: false,
            },
            script: Body::default(),
            now: T0,
            boots_into: NEW,
            restarts_at_all: true,
            boot_at: None,
            boot_delay: 500,
            boot_mode: mode::OPERATIONAL,
            drop: None,
        };
        for s in FileServer::subscriptions() {
            assert!(r.amidala.subscribe(s));
        }
        assert!(
            r.body
                .subscribe(Subscription::request::<BeginFirmwareUpdate>())
        );
        r.body.set_identity(identity(&OLD, 2));
        r.amidala.start(10, T0);
        r.body.start(61, T0);
        r.run(T0 + 5000); // both online, the body identified, uptime > 0
        assert_eq!(r.amidala.find(61).unwrap().info, Info::Known);
        r
    }

    fn start(&mut self) -> UpdateResult {
        let Rig {
            amidala,
            wa,
            server,
            updater,
            image,
            ..
        } = self;
        updater.start(&mut amidala.on_bus(wa), server, 61, image)
    }

    fn start_with(&mut self, image: &mut MemImage, target: u8) -> UpdateResult {
        self.updater.start(
            &mut self.amidala.on_bus(&mut self.wa),
            &mut self.server,
            target,
            image,
        )
    }

    fn run(&mut self, to: u32) {
        let mut t = self.now + 10;
        while t <= to {
            self.now = t;
            self.amidala.tick(t, &mut self.wa);
            self.body.tick(t, &mut self.wb);
            self.updater.tick(&mut self.server, t);
            self.body_step(t);
            if self.script.restart_at.is_some_and(|at| t >= at) {
                self.script.restart_at = None;
                if self.restarts_at_all {
                    self.body.stop();
                    self.boot_at = Some(t + self.boot_delay);
                }
            }
            if self.boot_at.is_some_and(|at| t >= at) {
                self.boot_at = None;
                self.body.set_identity(identity(&self.boots_into, 2));
                self.body.set_mode(self.boot_mode);
                self.body.start(61, t);
            }
            self.deliver();
            t += 10;
        }
    }

    fn run_for(&mut self, ms: u32) {
        let to = self.now + ms;
        self.run(to);
    }

    fn body_step(&mut self, _now: u32) {
        let s = &mut self.script;
        if s.hold || !s.reading || s.call.is_some() {
            return;
        }
        let req = ReadRequest {
            offset: s.offset,
            path: Path {
                path: Bytes::from_slice(b"f3"),
            },
        };
        let mut buf = [0u8; ReadRequest::MAX_SIZE];
        let n = req.encode(&mut buf).unwrap();
        let spec = CallSpec {
            priority: 24,
            tries: 3,
            timeout_ms: 500,
            ..CallSpec::to::<Read>(10)
        };
        s.call = self.body.call(&spec, &buf[..n], &mut self.wb);
    }

    fn deliver(&mut self) {
        let now = self.now;
        loop {
            let to_body = std::mem::take(&mut self.wa.frames);
            let to_amidala = std::mem::take(&mut self.wb.frames);
            if to_body.is_empty() && to_amidala.is_empty() {
                break;
            }
            for f in to_amidala {
                if self.drop.is_some_and(|d| d(&f)) {
                    continue;
                }
                self.deliver_to_amidala(&f, now);
            }
            for f in to_body {
                self.deliver_to_body(&f, now);
            }
            self.route_events();
        }
        self.route_events();
    }

    fn deliver_to_amidala(&mut self, f: &Frame, now: u32) {
        let Rig {
            amidala,
            wa,
            server,
            updater,
            image,
            ..
        } = self;
        let req = match amidala.on_frame(f, now, wa) {
            Some(Received::Transfer(t)) => server.take(&t),
            Some(Received::Response { handle, transfer }) => {
                updater.on_response(server, handle, &transfer, now);
                None
            }
            None => None,
        };
        if let Some(req) = req {
            server.answer(&mut amidala.on_bus(wa), &req, Some(image));
        }
    }

    fn deliver_to_body(&mut self, f: &Frame, now: u32) {
        let got = match self.body.on_frame(f, now, &mut self.wb) {
            Some(Received::Transfer(t)) => Some((t.header, t.transfer_id, None)),
            Some(Received::Response { handle, transfer }) => Some((
                transfer.header,
                handle as u8,
                Some((handle, ReadResponse::decode(transfer.payload).ok())),
            )),
            None => None,
        };
        let Some((h, tid, response)) = got else {
            return;
        };
        let s = &mut self.script;
        match response {
            None if h.kind == TransferKind::Request => {
                let res = match s.refusal {
                    Some(msg) => BeginFirmwareUpdateResponse {
                        error: BeginFirmwareUpdateResponse::ERROR_INVALID_MODE,
                        optional_error_message: Bytes::from_slice(msg),
                    },
                    None => BeginFirmwareUpdateResponse::default(),
                };
                let mut buf = [0u8; BeginFirmwareUpdateResponse::MAX_SIZE];
                let n = res.encode(&mut buf).unwrap();
                self.body.respond(
                    &h,
                    tid,
                    BeginFirmwareUpdate::SIGNATURE,
                    &buf[..n],
                    &mut self.wb,
                );
                if s.refusal.is_none() {
                    self.body.set_mode(mode::SOFTWARE_UPDATE);
                    s.reading = true;
                    s.offset = 0;
                    s.data.clear();
                }
            }
            Some((handle, Some(res))) if s.call == Some(handle) => {
                s.call = None;
                s.data.extend_from_slice(res.data.as_slice());
                s.offset += res.data.len() as u64;
                if res.data.len() < ReadResponse::MAX_DATA {
                    s.reading = false;
                    if s.gives_up {
                        self.body.set_mode(mode::OPERATIONAL);
                    } else {
                        s.restart_at = Some(now + 100);
                    }
                }
            }
            _ => {}
        }
    }

    fn route_events(&mut self) {
        while let Some(ev) = self.amidala.next_event() {
            match ev {
                Event::CallEnded { handle, status } => {
                    self.updater.on_ended(&mut self.server, handle, status);
                }
                Event::Node { .. } => {
                    let Rig {
                        amidala,
                        wa,
                        server,
                        updater,
                        ..
                    } = self;
                    updater.on_event(&mut amidala.on_bus(wa), server, &ev);
                }
            }
        }
        while let Some(ev) = self.body.next_event() {
            if let Event::CallEnded { handle, .. } = ev
                && self.script.call == Some(handle)
            {
                self.script.call = None;
            }
        }
    }

    fn roll_back(&mut self) {
        self.body.stop();
        self.boots_into = OLD;
        self.boot_at = Some(self.now + self.boot_delay);
    }
}

fn rig() -> Rig {
    Rig::new(image_with(Some(&NEW), 3000, 1))
}

#[test]
fn a_full_update() {
    let mut r = rig();
    assert_eq!(r.start(), UpdateResult::None);
    assert_eq!(r.updater.state(), State::Beginning);
    assert!(r.updater.busy());
    assert_eq!(r.updater.size(), 3000);
    assert_eq!(r.updater.descriptor().unwrap().sw_major, 2);
    assert_eq!(r.updater.target(), 61);
    r.run_for(100);
    assert_eq!(r.updater.state(), State::Transferring);
    assert!(r.server.serving());
    r.run_for(5000); // read, restart, identified again
    assert_eq!(r.updater.state(), State::Settling);
    assert_eq!(r.updater.sent(), 3000);
    assert_eq!(r.script.data, r.image.bytes);
    assert!(!r.server.serving()); // no longer served
    assert!(r.updater.busy()); // still watching for a rollback
    assert!(!r.updater.handed_off());
    r.run_for(SETTLE_MS);
    assert_eq!(r.updater.state(), State::Done);
    assert_eq!(r.updater.result(), UpdateResult::Ok);
    assert!(!r.updater.busy());
}

#[test]
fn progress_moves_with_the_reads() {
    let mut r = Rig::new(image_with(Some(&NEW), 20000, 1));
    r.start();
    r.run_for(300);
    let a = r.updater.sent();
    assert!(a > 0 && a < 20000);
    r.run_for(300);
    assert!(r.updater.sent() > a);
}

#[test]
fn start_refusals_change_nothing() {
    let mut r = rig();
    let mut none = MemImage {
        bytes: image_with(None, 1000, 0),
        ..Default::default()
    };
    assert_eq!(r.start_with(&mut none, 61), UpdateResult::NoDescriptor);
    let mut two = MemImage {
        bytes: image_with(Some(&NEW), 1000, 2),
        ..Default::default()
    };
    assert_eq!(r.start_with(&mut two, 61), UpdateResult::NoDescriptor);
    let mut broken = MemImage {
        bytes: image_with(Some(&NEW), 1000, 1),
        fail_read: true,
    };
    assert_eq!(r.start_with(&mut broken, 61), UpdateResult::NoDescriptor);
    let mut good = MemImage {
        bytes: image_with(Some(&NEW), 1000, 1),
        ..Default::default()
    };
    assert_eq!(r.start_with(&mut good, 99), UpdateResult::NoTarget);
    let mut wireless = MemImage {
        bytes: image_with(Some(&WIRELESS), 1000, 1),
        ..Default::default()
    };
    assert_eq!(r.start_with(&mut wireless, 61), UpdateResult::WrongBoard);
    assert_eq!(r.updater.state(), State::Idle);
    assert!(!r.server.serving());

    assert_eq!(r.start(), UpdateResult::None);
    assert_eq!(r.start(), UpdateResult::Busy);
}

#[test]
fn a_target_offline_is_no_target() {
    let mut r = rig();
    r.body.stop();
    r.run_for(OFFLINE_MS + 500);
    assert_eq!(r.start(), UpdateResult::NoTarget);
}

#[test]
fn a_begin_that_cannot_be_queued() {
    let mut r = rig();
    // Fill Amidala's pending-call table with calls nobody answers.
    let spec = CallSpec {
        timeout_ms: 600_000,
        ..CallSpec::to::<GetNodeInfo>(99)
    };
    while r.amidala.call(&spec, &[], &mut r.wa).is_some() {}
    assert_eq!(r.start(), UpdateResult::SendFailed);
    assert!(!r.server.serving());
    assert!(!r.updater.busy());
}

#[test]
fn the_board_refuses() {
    let mut r = rig();
    r.script.refusal = Some(b"rollback disabled in this build");
    r.start();
    r.run_for(100);
    assert_eq!(r.updater.state(), State::Done);
    assert_eq!(r.updater.result(), UpdateResult::Refused);
    assert_eq!(r.updater.refusal(), b"rollback disabled in this build");
    assert!(!r.server.serving());
}

#[test]
fn no_answer_to_begin() {
    let mut r = rig();
    r.wb.refuse = true; // the body can't answer
    r.start();
    r.run_for(BEGIN_TIMEOUT_MS + 200);
    assert_eq!(r.updater.result(), UpdateResult::NoAnswer);
}

#[test]
fn the_board_stops_reading() {
    let mut r = Rig::new(image_with(Some(&NEW), 40000, 1));
    r.restarts_at_all = false;
    r.start();
    r.run_for(500);
    assert_eq!(r.updater.state(), State::Transferring);
    r.body.stop(); // dies mid-transfer, never comes back
    r.script.reading = false;
    r.run_for(NO_READ_MS + 100);
    assert_eq!(r.updater.result(), UpdateResult::NoReads);
    assert!(!r.server.serving());
}

#[test]
fn the_board_gives_up_after_the_last_read() {
    let mut r = rig();
    r.script.gives_up = true;
    assert_eq!(r.start(), UpdateResult::None);
    r.run_for(4000);
    assert_eq!(r.updater.state(), State::Done);
    assert_eq!(r.updater.result(), UpdateResult::Aborted);
}

#[test]
fn the_board_does_not_come_back() {
    let mut r = rig();
    r.boot_delay = BACK_MS + 5000;
    r.start();
    r.run_for(BACK_MS + 3000);
    assert_eq!(r.updater.result(), UpdateResult::NotBack);
}

#[test]
fn the_board_comes_back_with_the_old_version() {
    let mut r = rig();
    r.boots_into = OLD;
    r.start();
    r.run_for(6000);
    assert_eq!(r.updater.result(), UpdateResult::OldVersion);
}

#[test]
fn the_board_comes_back_with_another_version() {
    let mut r = rig();
    r.boots_into = OTHER;
    r.start();
    r.run_for(6000);
    assert_eq!(r.updater.result(), UpdateResult::WrongVersion);
}

#[test]
fn a_rollback_while_settling() {
    let mut r = rig();
    r.start();
    r.run_for(5000);
    assert_eq!(r.updater.state(), State::Settling);
    r.roll_back(); // the confirmer's 60 s ran out
    r.run_for(5000);
    assert_eq!(r.updater.result(), UpdateResult::RolledBack);
}

#[test]
fn a_plain_restart_while_settling_keeps_the_deadline() {
    let mut r = rig();
    r.start();
    while r.updater.state() != State::Settling && r.now < T0 + 20000 {
        r.run_for(10);
    }
    assert_eq!(r.updater.state(), State::Settling);
    let settled_at = r.now;
    r.run_for(20000);
    // It restarts into the new version again (a brown-out, say).
    r.body.stop();
    r.boots_into = NEW;
    r.boot_at = Some(r.now + 500);
    r.run_for(5000);
    assert_eq!(r.updater.state(), State::Settling);
    r.run(settled_at + SETTLE_MS + 20); // the first deadline, not one from the restart
    assert_eq!(r.updater.result(), UpdateResult::Ok);
}

#[test]
fn no_answer_to_get_node_info_after_the_restart() {
    let mut r = rig();
    r.start();
    r.run_for(1000); // the image is read, before the restart
    // The body comes back, but its GetNodeInfo answers are lost.
    r.drop = Some(|f| {
        let h = f.header();
        h.kind == TransferKind::Response && h.data_type_id == GetNodeInfo::ID as u16
    });
    r.run_for(BACK_MS);
    assert_eq!(r.updater.state(), State::Done);
    assert_eq!(r.updater.result(), UpdateResult::NotBack);
}

#[test]
fn a_restart_before_the_first_read_is_a_handoff() {
    let mut r = rig();
    r.script.hold = true;
    r.start();
    r.run_for(50);
    assert_eq!(r.updater.state(), State::Transferring);
    // The application hands over to its bootloader, which comes back and reads.
    r.body.stop();
    r.boots_into = OLD;
    r.boot_mode = mode::SOFTWARE_UPDATE;
    r.boot_at = Some(r.now + 300);
    // It listens 1.5 s before its first NodeStatus, and stays up long enough that the
    // application's first uptime after it is lower.
    r.run_for(4000);
    assert_eq!(r.updater.state(), State::Transferring);
    assert!(r.updater.handed_off());
    r.script.hold = false;
    r.boot_mode = mode::OPERATIONAL;
    r.boots_into = NEW;
    r.run_for(6000);
    assert_eq!(r.updater.state(), State::Settling);
    assert_eq!(r.updater.sent(), 3000);
}

#[test]
fn fits_checks_name_hardware_and_identity() {
    let mut n = NodeInfo {
        info: Info::Known,
        name: BODY.into(),
        hw_major: 1,
        hw_minor: 2,
        ..Default::default()
    };
    assert!(fits(&NEW, &n));
    n.hw_minor = 4;
    assert!(!fits(&NEW, &n));
    n.hw_minor = 2;
    n.info = Info::NoAnswer;
    assert!(!fits(&NEW, &n));
    n.info = Info::Known;
    assert!(!fits(&WIRELESS, &n));
}

#[test]
fn names() {
    assert_eq!(State::Idle.name(), "idle");
    assert_eq!(UpdateResult::Ok.name(), "updated");
    assert_eq!(UpdateResult::None.name(), "none");
    for s in [
        State::Beginning,
        State::Transferring,
        State::Restarting,
        State::Verifying,
        State::Settling,
        State::Done,
    ] {
        assert_ne!(s.name(), "idle");
    }
    for x in [
        UpdateResult::Busy,
        UpdateResult::NoDescriptor,
        UpdateResult::NoTarget,
        UpdateResult::WrongBoard,
        UpdateResult::SendFailed,
        UpdateResult::Refused,
        UpdateResult::NoAnswer,
        UpdateResult::NoReads,
        UpdateResult::Aborted,
        UpdateResult::NotBack,
        UpdateResult::OldVersion,
        UpdateResult::WrongVersion,
        UpdateResult::RolledBack,
    ] {
        assert_ne!(x.name(), "none");
    }
}

#[allow(dead_code)]
fn unused(_: Header) {}
