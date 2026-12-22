//! The hardware-agnostic half of a CAN adapter: it turns the controller's status into bus
//! statistics, decides when to recover from bus-off and when to restart afterwards, and filters
//! received frames down to the ones DroneCAN uses. The Rust side of C++ `BusMonitor`; a TWAI or
//! FDCAN driver is a thin layer over it.

use super::frame::Frame;

/// The controller's state, in the adapter's own terms.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub enum ControllerState {
    #[default]
    Stopped,
    Running,
    BusOff,
    Recovering,
}

/// One reading of the controller. The counters are cumulative since the driver was started.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct ControllerStatus {
    pub state: ControllerState,
    /// Transmit error counter.
    pub tec: u32,
    /// Receive error counter.
    pub rec: u32,
    /// Frames the controller gave up sending.
    pub tx_failed: u32,
    /// Lost because the driver's RX queue was full.
    pub rx_missed: u32,
    /// Lost because the controller's RX FIFO overran.
    pub rx_overrun: u32,
    /// Arbitration losses (normal on a busy bus).
    pub arb_lost: u32,
    pub bus_errors: u32,
}

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct BusStats {
    // Counted by the adapter.
    /// Frames handed to the controller.
    pub tx_frames: u32,
    /// Send refused: TX queue full or bus not running.
    pub tx_refused: u32,
    /// DroneCAN frames received.
    pub rx_frames: u32,
    /// Standard-ID, remote or oversized frames dropped.
    pub rx_ignored: u32,
    // From the controller (cumulative since begin).
    pub tx_failed: u32,
    pub rx_missed: u32,
    pub rx_overrun: u32,
    pub arb_lost: u32,
    pub bus_errors: u32,
    pub tec: u32,
    pub rec: u32,
    // Events.
    /// Times TEC or REC reached 128.
    pub error_passive: u32,
    /// Times the controller went bus-off.
    pub bus_off: u32,
    /// Bus-off recoveries completed.
    pub recoveries: u32,
    /// When it last went bus-off (0: never).
    pub last_bus_off_ms: u32,
}

/// What the adapter must do after a reading.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Action {
    None,
    /// Bus-off: start the 128 x 11 recessive bits recovery.
    StartRecovery,
    /// Recovery done, the controller is stopped: start it again.
    Restart,
}

const ERROR_PASSIVE: u32 = 128;

#[derive(Default)]
pub struct BusMonitor {
    stats: BusStats,
    passive: bool,
    off_bus: bool,
    recovery_started: bool,
    recovered: bool,
}

impl BusMonitor {
    pub fn new() -> Self {
        Self::default()
    }

    /// A fresh start (driver installed): forgets every count.
    pub fn reset(&mut self) {
        *self = Self::default();
    }

    /// Call with each status reading; do what it returns.
    pub fn update(&mut self, s: &ControllerStatus, now_ms: u32) -> Action {
        let st = &mut self.stats;
        st.tec = s.tec;
        st.rec = s.rec;
        st.tx_failed = s.tx_failed;
        st.rx_missed = s.rx_missed;
        st.rx_overrun = s.rx_overrun;
        st.arb_lost = s.arb_lost;
        st.bus_errors = s.bus_errors;

        let passive = s.state == ControllerState::Running
            && (s.tec >= ERROR_PASSIVE || s.rec >= ERROR_PASSIVE);
        if passive && !self.passive {
            st.error_passive += 1;
        }
        self.passive = passive;

        match s.state {
            ControllerState::BusOff => {
                if !self.off_bus {
                    self.off_bus = true;
                    st.bus_off += 1;
                    st.last_bus_off_ms = now_ms.max(1);
                }
                if self.recovery_started {
                    return Action::None;
                }
                self.recovery_started = true;
                Action::StartRecovery
            }
            ControllerState::Recovering => Action::None,
            ControllerState::Stopped => {
                if !self.off_bus {
                    return Action::None; // stopped on purpose
                }
                // Recovery finished: the controller waits, stopped, to be started. Asked again
                // on every reading until it is running.
                if !self.recovered {
                    st.recoveries += 1;
                }
                self.recovered = true;
                Action::Restart
            }
            ControllerState::Running => {
                self.off_bus = false;
                self.recovery_started = false;
                self.recovered = false;
                Action::None
            }
        }
    }

    pub fn count_tx(&mut self, accepted: bool) {
        if accepted {
            self.stats.tx_frames += 1;
        } else {
            self.stats.tx_refused += 1;
        }
    }

    pub fn count_rx(&mut self, dronecan: bool) {
        if dronecan {
            self.stats.rx_frames += 1;
        } else {
            self.stats.rx_ignored += 1;
        }
    }

    /// In bus-off or recovering from it: sending is pointless.
    pub fn off_bus(&self) -> bool {
        self.off_bus
    }

    pub fn stats(&self) -> &BusStats {
        &self.stats
    }
}

/// A received frame as the node wants it (C++ `canardFrameFrom`). `None` for a frame DroneCAN
/// never uses: a standard (11-bit) ID, a remote frame, or more than 8 data bytes (`data` holds at
/// least `dlc` bytes).
pub fn frame_from(id: u32, extended: bool, remote: bool, dlc: u8, data: &[u8]) -> Option<Frame> {
    if !extended || remote || dlc > 8 {
        return None;
    }
    Frame::new(id, data.get(..dlc as usize)?)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn status(state: ControllerState) -> ControllerStatus {
        ControllerStatus {
            state,
            ..Default::default()
        }
    }

    #[test]
    fn bus_off_recovers_and_restarts_once() {
        let mut m = BusMonitor::new();
        assert_eq!(
            m.update(&status(ControllerState::Running), 10),
            Action::None
        );
        assert_eq!(
            m.update(&status(ControllerState::Stopped), 20),
            Action::None
        ); // on purpose
        assert_eq!(
            m.update(&status(ControllerState::BusOff), 0),
            Action::StartRecovery
        );
        assert!(m.off_bus());
        assert_eq!(m.stats().last_bus_off_ms, 1); // 0 means never
        assert_eq!(m.update(&status(ControllerState::BusOff), 40), Action::None);
        assert_eq!(
            m.update(&status(ControllerState::Recovering), 50),
            Action::None
        );
        assert_eq!(
            m.update(&status(ControllerState::Stopped), 60),
            Action::Restart
        );
        assert_eq!(
            m.update(&status(ControllerState::Stopped), 70),
            Action::Restart
        );
        assert_eq!(
            m.update(&status(ControllerState::Running), 80),
            Action::None
        );
        assert!(!m.off_bus());
        assert_eq!((m.stats().bus_off, m.stats().recoveries), (1, 1));
        assert_eq!(
            m.update(&status(ControllerState::BusOff), 90),
            Action::StartRecovery
        );
        assert_eq!(m.stats().last_bus_off_ms, 90);
        m.reset();
        assert_eq!(*m.stats(), BusStats::default());
    }

    #[test]
    fn counters_and_error_passive() {
        let mut m = BusMonitor::new();
        let mut s = ControllerStatus {
            state: ControllerState::Running,
            tec: 127,
            rec: 3,
            tx_failed: 1,
            rx_missed: 2,
            rx_overrun: 3,
            arb_lost: 4,
            bus_errors: 5,
        };
        m.update(&s, 0);
        assert_eq!(m.stats().error_passive, 0);
        s.tec = 128;
        m.update(&s, 0);
        m.update(&s, 0);
        assert_eq!(m.stats().error_passive, 1);
        s.tec = 0;
        s.rec = 130;
        m.update(&s, 0);
        assert_eq!(m.stats().error_passive, 1); // still passive
        s.rec = 0;
        m.update(&s, 0);
        s.rec = 200;
        m.update(&s, 0);
        assert_eq!(m.stats().error_passive, 2);
        let st = m.stats();
        assert_eq!(
            (
                st.tx_failed,
                st.rx_missed,
                st.rx_overrun,
                st.arb_lost,
                st.bus_errors,
                st.rec
            ),
            (1, 2, 3, 4, 5, 200)
        );
        m.count_tx(true);
        m.count_tx(false);
        m.count_rx(true);
        m.count_rx(false);
        m.count_rx(false);
        let st = m.stats();
        assert_eq!(
            (st.tx_frames, st.tx_refused, st.rx_frames, st.rx_ignored),
            (1, 1, 1, 2)
        );
    }

    #[test]
    fn only_dronecan_frames_pass() {
        let data = [1, 2, 3, 4, 5, 6, 7, 8, 9];
        let f = frame_from(0x1FFF_FFFF, true, false, 3, &data).unwrap();
        assert_eq!((f.id, f.data()), (0x1FFF_FFFF, &data[..3]));
        assert!(frame_from(0x123, false, false, 3, &data).is_none());
        assert!(frame_from(0x123, true, true, 0, &data).is_none());
        assert!(frame_from(0x123, true, false, 9, &data).is_none());
        assert!(frame_from(0x123, true, false, 4, &data[..2]).is_none());
        assert_eq!(frame_from(0x123, true, false, 0, &[]).unwrap().len, 0);
    }
}
