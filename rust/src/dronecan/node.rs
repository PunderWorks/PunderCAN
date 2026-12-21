//! What every node puts in NodeStatus and GetNodeInfo, beyond its own state.

use super::types::protocol::{
    GetNodeInfoResponse, HardwareVersion, Health, NodeStatus, SoftwareVersion, mode,
};
use crate::update::descriptor::AppDescriptor;

/// A firmware update's part in NodeStatus: mode SOFTWARE_UPDATE while one runs, and health at
/// least WARNING for a while after one fails ([`crate::update::transfer::WARNING_MS`]).
pub fn with_update(mut status: NodeStatus, updating: bool, failed_recently: bool) -> NodeStatus {
    if updating {
        status.mode = mode::SOFTWARE_UPDATE;
    }
    if failed_recently && status.health == Health::Ok {
        status.health = Health::Warning;
    }
    status
}

/// The GetNodeInfo response: the software version and commit from this build's descriptor, the
/// board's hardware version (`hardware`: major, minor), its `unique_id` (e.g. the eFuse MAC,
/// zero-padded) and its node `name`, the one firmware images are matched on.
pub fn node_info(
    status: NodeStatus,
    descriptor: &AppDescriptor,
    hardware: (u8, u8),
    unique_id: [u8; 16],
    name: &str,
) -> GetNodeInfoResponse {
    GetNodeInfoResponse {
        status,
        software_version: SoftwareVersion {
            major: descriptor.sw_major,
            minor: descriptor.sw_minor,
            optional_field_flags: SoftwareVersion::FLAG_VCS_COMMIT,
            vcs_commit: descriptor.vcs_commit,
            ..Default::default()
        },
        hardware_version: HardwareVersion {
            major: hardware.0,
            minor: hardware.1,
            unique_id,
            ..Default::default()
        },
        name: name.into(),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    const NAME: &str = "com.punderworks.example";

    fn status(uptime_sec: u32) -> NodeStatus {
        NodeStatus {
            uptime_sec,
            health: Health::Ok,
            mode: mode::OPERATIONAL,
            ..Default::default()
        }
    }

    #[test]
    fn node_info_identity() {
        let mut id = [0u8; 16];
        id[..6].copy_from_slice(&[1, 2, 3, 4, 5, 6]);
        let desc = AppDescriptor::new(NAME, 2, 0, 1, 0, 3, 7, 0x1a2b_3c4d);
        let info = node_info(status(42), &desc, (2, 1), id, NAME);
        assert_eq!(info.status.uptime_sec, 42);
        assert_eq!(
            (info.software_version.major, info.software_version.minor),
            (0, 3)
        );
        assert_eq!(
            info.software_version.optional_field_flags,
            SoftwareVersion::FLAG_VCS_COMMIT
        );
        assert_eq!(info.software_version.vcs_commit, 0x1a2b_3c4d);
        assert_eq!(
            (info.hardware_version.major, info.hardware_version.minor),
            (2, 1)
        );
        assert_eq!(info.hardware_version.unique_id, id);
        assert!(info.hardware_version.certificate_of_authenticity.is_empty());
        assert_eq!(info.name.as_slice(), NAME.as_bytes());
    }

    #[test]
    fn an_update_shows_in_node_status() {
        let ok = status(5);
        let s = with_update(ok, true, false);
        assert_eq!((s.mode, s.health), (mode::SOFTWARE_UPDATE, Health::Ok));
        let s = with_update(ok, false, true);
        assert_eq!((s.mode, s.health), (mode::OPERATIONAL, Health::Warning));
        let worse = NodeStatus {
            health: Health::Error,
            ..ok
        };
        assert_eq!(with_update(worse, false, true).health, Health::Error);
        assert_eq!(with_update(ok, false, false), ok);
    }
}
