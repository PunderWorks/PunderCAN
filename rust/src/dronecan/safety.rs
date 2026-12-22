//! Safety stop (docs/design.md, "Safety stop"): the controller (Amidala) broadcasts a motion
//! permit, `punderworks.protocol.Safety`, at 10 Hz and on every change; boards that move things
//! move a group only while that permit is fresh and leaves the group unstopped. The Rust side of
//! C++ `SafetyPublisher` and `SafetyMonitor`.

use super::frame::{Header, TransferKind, priority};
use super::node_core::{Subscription, Transport};
use super::rx::Transfer;
use super::tx::TransferId;
use super::types::punderworks::protocol::Safety;
use super::types::{Message, Payload};

/// A reason of the monitor's own, beside the message's `REASON_*`: no fresh permit from the
/// controller (never heard, or timed out).
pub const REASON_NO_PERMIT: u8 = 254;

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct PublisherStats {
    pub sent: u32,
    /// Not online, or the queue was full: sent again next tick.
    pub failed: u32,
}

/// The controller's side: publishes the permit.
pub struct SafetyPublisher {
    stopped: u8,
    reason: u8,
    timeout_ms: u16,
    due: bool,
    last_ms: u32,
    tid: TransferId,
    stats: PublisherStats,
}

impl Default for SafetyPublisher {
    fn default() -> Self {
        Self::new()
    }
}

impl SafetyPublisher {
    pub const PERIOD_MS: u32 = 100;
    pub const PRIORITY: u8 = priority::HIGHEST;
    pub const DEFAULT_TIMEOUT_MS: u16 = 500;

    /// Everything stopped until the first [`set`](Self::set).
    pub fn new() -> Self {
        Self {
            stopped: Safety::GROUP_ALL,
            reason: 0,
            timeout_ms: Self::DEFAULT_TIMEOUT_MS,
            due: true,
            last_ms: 0,
            tid: TransferId::default(),
            stats: PublisherStats::default(),
        }
    }

    /// The groups that must not move, and why. Publishes at once when either changes.
    pub fn set(&mut self, link: &mut impl Transport, stopped: u8, reason: u8) {
        if stopped == self.stopped && reason == self.reason {
            return;
        }
        self.stopped = stopped;
        self.reason = reason;
        self.due = true;
        self.publish(link);
    }

    /// How long boards wait for the next permit before stopping everything.
    pub fn set_timeout(&mut self, link: &mut impl Transport, ms: u16) {
        if ms == self.timeout_ms {
            return;
        }
        self.timeout_ms = ms;
        self.due = true;
        self.publish(link);
    }

    /// Every loop: publishes every [`PERIOD_MS`](Self::PERIOD_MS), and anything `set` couldn't
    /// send.
    pub fn tick(&mut self, link: &mut impl Transport) {
        if self.due || link.now_ms().wrapping_sub(self.last_ms) >= Self::PERIOD_MS {
            self.due = true;
            self.publish(link);
        }
    }

    fn publish(&mut self, link: &mut impl Transport) -> bool {
        let msg = Safety {
            stopped: self.stopped,
            reason: self.reason,
            timeout_ms: self.timeout_ms,
        };
        let mut buf = [0u8; Safety::MAX_SIZE];
        let len = msg.encode(&mut buf).unwrap_or(0);
        if !link.broadcast(
            Safety::ID,
            Safety::SIGNATURE,
            &mut self.tid,
            Self::PRIORITY,
            &buf[..len],
        ) {
            self.stats.failed += 1;
            return false;
        }
        self.stats.sent += 1;
        self.due = false;
        self.last_ms = link.now_ms();
        true
    }

    pub fn stopped(&self) -> u8 {
        self.stopped
    }

    pub fn reason(&self) -> u8 {
        self.reason
    }

    pub fn timeout(&self) -> u16 {
        self.timeout_ms
    }

    pub fn stats(&self) -> &PublisherStats {
        &self.stats
    }
}

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct MonitorStats {
    /// Safety messages from the controller.
    pub permits: u32,
    /// Safety messages from any other node.
    pub ignored: u32,
    /// Times an owned group went from allowed to stopped.
    pub stops: u32,
    /// Of those, because the permit went stale.
    pub timeouts: u32,
}

/// The owned groups that are stopped changed (C++ `SafetyMonitor::Listener`).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct SafetyChange {
    /// The owned groups now stopped.
    pub stopped: u8,
    /// The controller's reason, or [`REASON_NO_PERMIT`].
    pub reason: u8,
}

/// A board's side: follows the controller's permit for the groups the board owns.
pub struct SafetyMonitor {
    controller: u8,
    groups: u8,
    heard: bool,
    last_ms: u32,
    /// From the latest permit.
    permit_stopped: u8,
    reason: u8,
    timeout_ms: u16,
    effective: u8,
    fresh: bool,
    stats: MonitorStats,
}

impl SafetyMonitor {
    /// Until the first permit says otherwise.
    pub const DEFAULT_TIMEOUT_MS: u16 = 500;
    pub const MIN_TIMEOUT_MS: u16 = 100;
    pub const MAX_TIMEOUT_MS: u16 = 2000;

    /// `controller` is the controller's node ID (a board setting, default 10); `groups` the ones
    /// this board moves. Nothing moves before the first permit. Subscribe the node to
    /// [`subscription`](Self::subscription) at boot.
    pub fn new(controller: u8, groups: u8) -> Self {
        Self {
            controller,
            groups,
            heard: false,
            last_ms: 0,
            permit_stopped: Safety::GROUP_ALL,
            reason: 0,
            timeout_ms: Self::DEFAULT_TIMEOUT_MS,
            effective: groups,
            fresh: false,
            stats: MonitorStats::default(),
        }
    }

    pub fn subscription() -> Subscription {
        Subscription::message::<Safety>()
    }

    /// A Safety message.
    pub fn accepts(header: &Header) -> bool {
        header.kind == TransferKind::Message && header.data_type_id == Safety::ID
    }

    pub fn set_controller(&mut self, id: u8) {
        self.controller = id;
    }

    /// Hands it a received Safety message. Returns the change, if the owned groups that are
    /// stopped changed. Anything that isn't a Safety message is ignored.
    pub fn on_transfer(&mut self, t: &Transfer<'_>, now_ms: u32) -> Option<SafetyChange> {
        if !Self::accepts(&t.header) {
            return None;
        }
        if t.header.source != self.controller {
            self.stats.ignored += 1;
            return None;
        }
        let msg = Safety::decode(t.payload).ok()?;
        self.stats.permits += 1;
        self.heard = true;
        self.last_ms = now_ms;
        self.permit_stopped = msg.stopped;
        self.reason = msg.reason;
        self.timeout_ms = msg
            .timeout_ms
            .clamp(Self::MIN_TIMEOUT_MS, Self::MAX_TIMEOUT_MS);
        self.evaluate(now_ms)
    }

    /// Every loop: applies the timeout.
    pub fn tick(&mut self, now_ms: u32) -> Option<SafetyChange> {
        self.evaluate(now_ms)
    }

    fn is_fresh(&self, now_ms: u32) -> bool {
        self.heard && now_ms.wrapping_sub(self.last_ms) < self.timeout_ms as u32
    }

    /// May `group` move now? Checks the permit's age against `now_ms`, so it's right even
    /// between ticks.
    pub fn allowed(&self, group: u8, now_ms: u32) -> bool {
        self.is_fresh(now_ms) && self.permit_stopped & group == 0
    }

    /// The owned groups stopped as of the last message or tick.
    pub fn stopped(&self) -> u8 {
        self.effective
    }

    /// The controller's reason, or [`REASON_NO_PERMIT`].
    pub fn reason(&self) -> u8 {
        if self.fresh {
            self.reason
        } else {
            REASON_NO_PERMIT
        }
    }

    pub fn timeout(&self) -> u16 {
        self.timeout_ms
    }

    pub fn controller(&self) -> u8 {
        self.controller
    }

    pub fn stats(&self) -> &MonitorStats {
        &self.stats
    }

    fn evaluate(&mut self, now_ms: u32) -> Option<SafetyChange> {
        let fresh = self.is_fresh(now_ms);
        let effective = if fresh {
            self.permit_stopped & self.groups
        } else {
            self.groups
        };
        let was_fresh = self.fresh;
        self.fresh = fresh;
        if effective == self.effective {
            return None;
        }
        // Newly stopped groups count as a stop (and a timeout, if the permit went stale).
        if effective & !self.effective != 0 {
            self.stats.stops += 1;
            if !fresh && was_fresh {
                self.stats.timeouts += 1;
            }
        }
        self.effective = effective;
        Some(SafetyChange {
            stopped: effective,
            reason: self.reason(),
        })
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::dronecan::fake::FakeTransport;

    const DRIVE: u8 = Safety::GROUP_DRIVE;
    const DOME: u8 = Safety::GROUP_DOME;

    fn permit(link: &FakeTransport, i: usize) -> Safety {
        Safety::decode(&link.broadcasts[i].payload).unwrap()
    }

    #[test]
    fn publisher_sends_on_change_and_every_period() {
        let mut link = FakeTransport::default();
        let mut p = SafetyPublisher::new();
        assert_eq!(p.stopped(), Safety::GROUP_ALL);
        p.tick(&mut link); // the first one at once
        assert_eq!(link.broadcasts.len(), 1);
        assert_eq!(link.broadcasts[0].prio, priority::HIGHEST);
        assert_eq!(link.broadcasts[0].data_type_id, Safety::ID);
        link.now_ms = 50;
        p.tick(&mut link);
        assert_eq!(link.broadcasts.len(), 1);
        p.set(&mut link, DOME, Safety::REASON_ESTOP);
        assert_eq!(link.broadcasts.len(), 2);
        assert_eq!(permit(&link, 1).stopped, DOME);
        assert_eq!(permit(&link, 1).reason, Safety::REASON_ESTOP);
        p.set(&mut link, DOME, Safety::REASON_ESTOP); // no change
        assert_eq!(link.broadcasts.len(), 2);
        p.set_timeout(&mut link, 800);
        p.set_timeout(&mut link, 800);
        assert_eq!(permit(&link, 2).timeout_ms, 800);
        assert_eq!(p.timeout(), 800);
        link.now_ms = 150;
        p.tick(&mut link);
        assert_eq!(link.broadcasts.len(), 4);
        assert_eq!(link.broadcasts[3].transfer_id, 3);
        assert_eq!((p.reason(), p.stats().sent), (Safety::REASON_ESTOP, 4));
    }

    #[test]
    fn publisher_retries_what_it_could_not_send() {
        let mut link = FakeTransport {
            refuse: true,
            ..Default::default()
        };
        let mut p = SafetyPublisher::new();
        p.set(&mut link, 0, 0);
        assert_eq!(p.stats().failed, 1);
        link.refuse = false;
        link.now_ms = 10;
        p.tick(&mut link); // due, though the period hasn't passed
        assert_eq!(link.broadcasts.len(), 1);
        assert_eq!(permit(&link, 0).stopped, 0);
    }

    fn safety_from(source: u8, stopped: u8, reason: u8, timeout_ms: u16) -> (Header, Vec<u8>) {
        let mut buf = [0u8; Safety::MAX_SIZE];
        let n = Safety {
            stopped,
            reason,
            timeout_ms,
        }
        .encode(&mut buf)
        .unwrap();
        (
            Header::message(priority::HIGHEST, Safety::ID, source),
            buf[..n].to_vec(),
        )
    }

    fn feed(m: &mut SafetyMonitor, msg: &(Header, Vec<u8>), now: u32) -> Option<SafetyChange> {
        m.on_transfer(
            &Transfer {
                header: msg.0,
                transfer_id: 0,
                payload: &msg.1,
            },
            now,
        )
    }

    #[test]
    fn monitor_follows_the_controller() {
        let mut m = SafetyMonitor::new(10, DRIVE | DOME);
        assert!(SafetyMonitor::accepts(&SafetyMonitor::subscription_header()));
        assert_eq!(m.stopped(), DRIVE | DOME); // nothing moves before a permit
        assert_eq!(m.reason(), REASON_NO_PERMIT);
        assert!(!m.allowed(DRIVE, 0));
        let change = feed(
            &mut m,
            &safety_from(10, DOME, Safety::REASON_ESTOP, 500),
            1000,
        );
        assert_eq!(
            change,
            Some(SafetyChange {
                stopped: DOME,
                reason: Safety::REASON_ESTOP
            })
        );
        assert!(m.allowed(DRIVE, 1000));
        assert!(!m.allowed(DOME, 1000));
        assert_eq!(
            feed(
                &mut m,
                &safety_from(10, DOME, Safety::REASON_ESTOP, 500),
                1100
            ),
            None
        );
        // Another node's permit is ignored.
        assert_eq!(feed(&mut m, &safety_from(11, 0, 0, 500), 1100), None);
        assert_eq!(m.stats().ignored, 1);
        // Groups it doesn't own don't matter.
        assert_eq!(
            feed(&mut m, &safety_from(10, Safety::GROUP_BODY, 0, 500), 1200),
            Some(SafetyChange {
                stopped: 0,
                reason: 0
            })
        );
        assert_eq!(m.stats().permits, 3);
        assert_eq!(m.stats().stops, 0);
        assert_eq!(m.controller(), 10);
        m.set_controller(12);
        assert_eq!(feed(&mut m, &safety_from(10, 0, 0, 500), 1300), None);
        assert_eq!(m.stats().ignored, 2);
    }

    #[test]
    fn monitor_stops_everything_when_the_permit_goes_stale() {
        let mut m = SafetyMonitor::new(10, DRIVE | DOME);
        feed(&mut m, &safety_from(10, 0, 0, 300), 1000);
        assert_eq!(m.tick(1299), None);
        assert!(m.allowed(DRIVE, 1299));
        assert!(!m.allowed(DRIVE, 1300)); // right between ticks
        assert_eq!(
            m.tick(1300),
            Some(SafetyChange {
                stopped: DRIVE | DOME,
                reason: REASON_NO_PERMIT
            })
        );
        assert_eq!((m.stats().stops, m.stats().timeouts), (1, 1));
        feed(&mut m, &safety_from(10, DRIVE, 0, 300), 1400);
        assert_eq!(m.stopped(), DRIVE);
        feed(&mut m, &safety_from(10, DRIVE | DOME, 0, 300), 1500);
        assert_eq!((m.stats().stops, m.stats().timeouts), (2, 1));
    }

    #[test]
    fn monitor_clamps_the_timeout_and_skips_other_messages() {
        let mut m = SafetyMonitor::new(10, DRIVE);
        feed(&mut m, &safety_from(10, 0, 0, 10), 0);
        assert_eq!(m.timeout(), SafetyMonitor::MIN_TIMEOUT_MS);
        feed(&mut m, &safety_from(10, 0, 0, 60000), 0);
        assert_eq!(m.timeout(), SafetyMonitor::MAX_TIMEOUT_MS);
        let other = Transfer {
            header: Header::message(priority::HIGHEST, Safety::ID + 1, 10),
            transfer_id: 0,
            payload: &[],
        };
        assert_eq!(m.on_transfer(&other, 0), None);
        let short = Transfer {
            header: Header::message(priority::HIGHEST, Safety::ID, 10),
            transfer_id: 0,
            payload: &[],
        };
        assert_eq!(m.on_transfer(&short, 0), None);
        assert_eq!(m.stats().permits, 2);
    }

    impl SafetyMonitor {
        fn subscription_header() -> Header {
            let s = Self::subscription();
            Header::message(0, s.data_type_id, 10)
        }
    }
}
