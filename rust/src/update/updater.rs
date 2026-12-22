//! Amidala's side of a firmware update over CAN (docs/design.md, "Firmware update"): checks the
//! staged image against the target, sends `uavcan.protocol.file.BeginFirmwareUpdate`, serves the
//! image through a [`FileServer`] while watching the target, and verifies the version it comes
//! back with. One update at a time. The Rust side of C++ `Updater`.
//!
//! The application hands it the node's response and ended calls for its BeginFirmwareUpdate
//! ([`Updater::on_response`], [`Updater::on_ended`]) and the node's events
//! ([`Updater::on_event`]), and calls [`Updater::tick`] every loop.

use super::descriptor::{AppDescriptor, Scanner};
use super::file_server::{FileServer, ImageSource};
use crate::dronecan::client::{CallHandle, CallSpec, CallStatus};
use crate::dronecan::frame::priority;
use crate::dronecan::node_core::{Event, Info, NodeEvent, NodeInfo, Transport};
use crate::dronecan::rx::Transfer;
use crate::dronecan::types::file::{
    BeginFirmwareUpdate, BeginFirmwareUpdateRequest, BeginFirmwareUpdateResponse, Path,
};
use crate::dronecan::types::protocol::mode;
use crate::dronecan::types::{Bytes, Payload};

pub const PRIORITY: u8 = priority::LOW;
pub const BEGIN_TIMEOUT_MS: u32 = 1000;
/// No file.Read for this long: failed.
pub const NO_READ_MS: u32 = 10_000;
/// Not back this long after the last read (or a restart).
pub const BACK_MS: u32 = 30_000;
/// After it comes back, watch for a rollback.
pub const SETTLE_MS: u32 = 60_000;
/// A status without SOFTWARE_UPDATE this long after the target accepted means it gave up (its
/// NodeStatus period is 1 s).
pub const STATUS_SETTLE_MS: u32 = 1500;

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub enum State {
    /// Never started.
    #[default]
    Idle,
    /// BeginFirmwareUpdate sent.
    Beginning,
    /// The target is reading the image.
    Transferring,
    /// The last byte was read; waiting for the target to restart.
    Restarting,
    /// It restarted; waiting for its GetNodeInfo.
    Verifying,
    /// The new version is running; watching for a rollback.
    Settling,
    /// See [`Updater::result`].
    Done,
}

impl State {
    pub fn name(self) -> &'static str {
        match self {
            State::Idle => "idle",
            State::Beginning => "starting",
            State::Transferring => "sending",
            State::Restarting => "restarting",
            State::Verifying => "checking version",
            State::Settling => "confirming",
            State::Done => "done",
        }
    }
}

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub enum UpdateResult {
    /// Not finished.
    #[default]
    None,
    /// The new version ran through [`SETTLE_MS`].
    Ok,
    /// `start`: an update is already running.
    Busy,
    /// `start`: the image hasn't exactly one valid app descriptor.
    NoDescriptor,
    /// `start`: the target isn't online and identified.
    NoTarget,
    /// `start`: the image is for another board or hardware.
    WrongBoard,
    /// `start`: BeginFirmwareUpdate couldn't be sent.
    SendFailed,
    /// The target refused; [`Updater::refusal`] says why.
    Refused,
    /// BeginFirmwareUpdate wasn't answered.
    NoAnswer,
    /// The target stopped reading for [`NO_READ_MS`].
    NoReads,
    /// The target left SOFTWARE_UPDATE without restarting.
    Aborted,
    /// The target didn't come back (and identify) in time.
    NotBack,
    /// It came back with the version it had.
    OldVersion,
    /// It came back with neither version.
    WrongVersion,
    /// The new version ran, then the old one came back.
    RolledBack,
}

impl UpdateResult {
    pub fn name(self) -> &'static str {
        match self {
            UpdateResult::None => "none",
            UpdateResult::Ok => "updated",
            UpdateResult::Busy => "another update is running",
            UpdateResult::NoDescriptor => "no app descriptor in the image",
            UpdateResult::NoTarget => "board not online",
            UpdateResult::WrongBoard => "image is for another board",
            UpdateResult::SendFailed => "couldn't send",
            UpdateResult::Refused => "board refused",
            UpdateResult::NoAnswer => "board didn't answer",
            UpdateResult::NoReads => "board stopped reading",
            UpdateResult::Aborted => "board gave up",
            UpdateResult::NotBack => "board didn't come back",
            UpdateResult::OldVersion => "board still runs the old version",
            UpdateResult::WrongVersion => "board runs an unexpected version",
            UpdateResult::RolledBack => "board rolled back",
        }
    }
}

/// The image's descriptor, if it has exactly one valid one. Reads it all.
pub fn read_descriptor(image: &mut dyn ImageSource) -> Option<AppDescriptor> {
    let mut scan = Scanner::default();
    let mut buf = [0u8; 256];
    let size = image.size();
    let mut off = 0;
    while off < size {
        let want = ((size - off) as usize).min(buf.len());
        let got = image.read(off, &mut buf[..want])?;
        if got == 0 {
            return None;
        }
        scan.feed(&buf[..got]);
        off += got as u32;
    }
    if scan.count() != 1 {
        return None;
    }
    scan.found().map(|(d, _)| d)
}

/// The image is for this node: identified, same name, hardware in range.
pub fn fits(d: &AppDescriptor, n: &NodeInfo) -> bool {
    n.info == Info::Known && d.fits(n.name.as_slice(), n.hw_major, n.hw_minor)
}

#[derive(Default)]
pub struct Updater {
    state: State,
    result: UpdateResult,
    target: u8,
    desc: Option<AppDescriptor>,
    old: (u8, u8, u32),
    size: u32,
    sent: u32,
    begin_call: Option<CallHandle>,
    /// The target has read the image at least once.
    read_seen: bool,
    /// Restarts before the first read (STM32 bootloader).
    handoffs: u8,
    /// Or when reading may start.
    last_read_ms: u32,
    began_ms: u32,
    restart_ms: u32,
    settle_end_ms: u32,
    saw_updating: bool,
    /// Restarted again while settling.
    rechecking: bool,
    refusal: Bytes<127>,
}

impl Updater {
    pub fn new() -> Self {
        Self::default()
    }

    /// Starts updating `target` with `image`, which the board keeps serving through `server`
    /// until the update is done. [`UpdateResult::None`] when started; otherwise why not, and
    /// nothing changes.
    pub fn start(
        &mut self,
        link: &mut impl Transport,
        server: &mut FileServer,
        target: u8,
        image: &mut dyn ImageSource,
    ) -> UpdateResult {
        if self.busy() {
            return UpdateResult::Busy;
        }
        let Some(d) = read_descriptor(image) else {
            return UpdateResult::NoDescriptor;
        };
        let Some(n) = link
            .node_info(target)
            .filter(|n| n.online && n.info == Info::Known)
        else {
            return UpdateResult::NoTarget;
        };
        if !fits(&d, &n) {
            return UpdateResult::WrongBoard;
        }
        let req = BeginFirmwareUpdateRequest {
            source_node_id: 0, // this node
            image_file_remote_path: Path {
                path: Bytes::from_slice(image.path()),
            },
        };
        let mut buf = [0u8; BeginFirmwareUpdateRequest::MAX_SIZE];
        let len = req.encode(&mut buf).unwrap_or(0);
        // Serve the image before asking: the target's GetInfo follows its answer.
        server.set_serving(true);
        let spec = CallSpec {
            priority: PRIORITY,
            tries: 1, // a command: never resent
            timeout_ms: BEGIN_TIMEOUT_MS,
            ..CallSpec::to::<BeginFirmwareUpdate>(target)
        };
        let Some(h) = link.call(&spec, &buf[..len]) else {
            server.set_serving(false);
            return UpdateResult::SendFailed;
        };
        *self = Self {
            state: State::Beginning,
            target,
            desc: Some(d),
            old: (n.sw_major, n.sw_minor, n.vcs_commit),
            size: image.size(),
            begin_call: Some(h),
            ..Self::default()
        };
        UpdateResult::None
    }

    /// Hands it a call's response (`Received::Response`), with the node's time. False if the call
    /// isn't its own.
    pub fn on_response(
        &mut self,
        server: &mut FileServer,
        handle: CallHandle,
        t: &Transfer<'_>,
        now_ms: u32,
    ) -> bool {
        if self.begin_call != Some(handle) {
            return false;
        }
        self.begin_call = None;
        if self.state != State::Beginning {
            return true;
        }
        let Ok(res) = BeginFirmwareUpdateResponse::decode(t.payload) else {
            self.finish(server, UpdateResult::NoAnswer);
            return true;
        };
        if res.error != BeginFirmwareUpdateResponse::ERROR_OK {
            self.refusal = res.optional_error_message;
            self.finish(server, UpdateResult::Refused);
            return true;
        }
        self.state = State::Transferring;
        self.last_read_ms = now_ms;
        self.began_ms = now_ms;
        true
    }

    /// Hands it a call that ended without a response (`Event::CallEnded`). False if the call
    /// isn't its own.
    pub fn on_ended(
        &mut self,
        server: &mut FileServer,
        handle: CallHandle,
        _status: CallStatus,
    ) -> bool {
        if self.begin_call != Some(handle) {
            return false;
        }
        self.begin_call = None;
        if self.state == State::Beginning {
            self.finish(server, UpdateResult::NoAnswer);
        }
        true
    }

    /// Hands it a node event; only the target's matter.
    pub fn on_event(&mut self, link: &mut impl Transport, server: &mut FileServer, ev: &Event) {
        let Event::Node { id, event } = *ev else {
            return;
        };
        if id != self.target || !self.busy() {
            return;
        }
        let Some(info) = link.node_info(id) else {
            return;
        };
        let now = link.now_ms();
        let transferring = matches!(self.state, State::Transferring | State::Restarting);
        match event {
            NodeEvent::Restarted => {
                self.note_reads(server);
                if self.state == State::Transferring && !self.read_seen && self.handoffs == 0 {
                    // The application handed the update to its bootloader (docs/design.md,
                    // "STM32 bridge CAN bootloader"): keep serving, and give the bootloader the
                    // whole NO_READ_MS from now. Only once: a second restart is a crash.
                    self.handoffs += 1;
                    self.last_read_ms = now;
                    self.began_ms = now;
                    self.saw_updating = false;
                    return;
                }
                if transferring || self.state == State::Settling {
                    self.rechecking = self.state == State::Settling;
                    if transferring {
                        server.set_serving(false);
                    }
                    self.state = State::Verifying;
                    self.restart_ms = now;
                }
            }
            NodeEvent::Status => {
                // A restart is reported before its status, so this is a status without one.
                if !transferring {
                    return;
                }
                // The target sets SOFTWARE_UPDATE as it answers, but a status queued before that
                // can still arrive after the answer: a status without it counts once one with it
                // was seen, or STATUS_SETTLE_MS after the answer.
                if info.mode == mode::SOFTWARE_UPDATE {
                    self.saw_updating = true;
                } else if self.saw_updating || now.wrapping_sub(self.began_ms) >= STATUS_SETTLE_MS {
                    self.finish(server, UpdateResult::Aborted);
                }
            }
            NodeEvent::Identified if self.state == State::Verifying => {
                self.verify(server, &info, now)
            }
            NodeEvent::NoInfo if self.state == State::Verifying => {
                self.finish(server, UpdateResult::NotBack)
            }
            _ => {}
        }
    }

    fn verify(&mut self, server: &mut FileServer, n: &NodeInfo, now: u32) {
        let version = (n.sw_major, n.sw_minor, n.vcs_commit);
        let d = self.desc.expect("started");
        if version == (d.sw_major, d.sw_minor, d.vcs_commit) {
            if !self.rechecking {
                self.settle_end_ms = now.wrapping_add(SETTLE_MS);
            }
            self.state = State::Settling;
        } else if version == self.old {
            let r = if self.rechecking {
                UpdateResult::RolledBack
            } else {
                UpdateResult::OldVersion
            };
            self.finish(server, r);
        } else {
            self.finish(server, UpdateResult::WrongVersion);
        }
    }

    /// Call every loop.
    pub fn tick(&mut self, server: &mut FileServer, now_ms: u32) {
        match self.state {
            State::Transferring | State::Restarting => {
                self.note_reads(server);
                if self.state == State::Transferring && self.sent >= self.size {
                    self.state = State::Restarting;
                }
                let (limit, r) = if self.state == State::Transferring {
                    (NO_READ_MS, UpdateResult::NoReads)
                } else {
                    (BACK_MS, UpdateResult::NotBack)
                };
                if now_ms.wrapping_sub(self.last_read_ms) >= limit {
                    self.finish(server, r);
                }
            }
            State::Verifying if now_ms.wrapping_sub(self.restart_ms) >= BACK_MS => {
                self.finish(server, UpdateResult::NotBack);
            }
            State::Settling if now_ms.wrapping_sub(self.settle_end_ms) as i32 >= 0 => {
                self.finish(server, UpdateResult::Ok);
            }
            _ => {}
        }
    }

    /// Picks up the target's latest file.Read from the server's stats.
    fn note_reads(&mut self, server: &FileServer) {
        let s = server.stats();
        if s.last_client == self.target
            && s.last_read_ms != 0
            && s.last_read_ms != self.last_read_ms
        {
            self.last_read_ms = s.last_read_ms;
            self.read_seen = true;
            self.sent = self.sent.max(s.last_end);
        }
    }

    fn finish(&mut self, server: &mut FileServer, r: UpdateResult) {
        server.set_serving(false);
        self.result = r;
        self.state = State::Done;
    }

    pub fn state(&self) -> State {
        self.state
    }

    pub fn result(&self) -> UpdateResult {
        self.result
    }

    /// Until the target settles: block Amidala's own OTA and restart meanwhile.
    pub fn busy(&self) -> bool {
        !matches!(self.state, State::Idle | State::Done)
    }

    pub fn target(&self) -> u8 {
        self.target
    }

    /// The image's descriptor, once started.
    pub fn descriptor(&self) -> Option<&AppDescriptor> {
        self.desc.as_ref()
    }

    pub fn size(&self) -> u32 {
        self.size
    }

    /// Bytes the target has read.
    pub fn sent(&self) -> u32 {
        self.sent
    }

    /// A target that restarted before reading anything handed the update to its bootloader (the
    /// STM32 bridge); the update carries on.
    pub fn handed_off(&self) -> bool {
        self.handoffs != 0
    }

    /// With [`UpdateResult::Refused`].
    pub fn refusal(&self) -> &[u8] {
        self.refusal.as_slice()
    }
}
