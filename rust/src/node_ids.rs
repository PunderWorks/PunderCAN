//! The bus's static node IDs (`../docs/design.md`, "The bus"), the same numbers as the C++
//! library's `src/punder_can/node_ids.h`.

/// Amidala's default.
pub const AMIDALA: u8 = 10;
/// WirelessCAN gateways' block: every gateway takes an ID here, and no other board may.
pub const WIRELESS_MIN: u8 = 40;
pub const WIRELESS_MAX: u8 = 49;
/// Vocalizer CAN (the HCR vocalizer's own CAN node): one ID, no other board may take it.
pub const VOCALIZER: u8 = 50;
/// DroidPowerSense; its circuits follow (61, 62).
pub const DPS_BASE: u8 = 60;
/// DroidCANBridge's block: every bridge takes an ID here, and no other board may.
pub const BRIDGE_MIN: u8 = 70;
pub const BRIDGE_MAX: u8 = 99;
/// MaestroCAN's block: every MaestroCAN picks a free ID here for itself and keeps it, and no
/// other board may take one.
pub const MAESTRO_MIN: u8 = 100;
pub const MAESTRO_MAX: u8 = 119;

pub const fn is_wireless(id: u8) -> bool {
    id >= WIRELESS_MIN && id <= WIRELESS_MAX
}

pub const fn is_bridge(id: u8) -> bool {
    id >= BRIDGE_MIN && id <= BRIDGE_MAX
}

pub const fn is_maestro(id: u8) -> bool {
    id >= MAESTRO_MIN && id <= MAESTRO_MAX
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn blocks() {
        assert!(!is_wireless(39) && is_wireless(40) && is_wireless(49) && !is_wireless(50));
        assert!(!is_bridge(69) && is_bridge(70) && is_bridge(99) && !is_bridge(100));
        assert!(!is_maestro(99) && is_maestro(100) && is_maestro(119) && !is_maestro(120));
        for id in [AMIDALA, VOCALIZER, DPS_BASE, DPS_BASE + 2] {
            assert!(!is_wireless(id) && !is_bridge(id) && !is_maestro(id));
        }
    }

    /// The same numbers as the C++ header.
    #[test]
    fn match_the_cpp_header() {
        let header = concat!(env!("CARGO_MANIFEST_DIR"), "/../src/punder_can/node_ids.h");
        let text = std::fs::read_to_string(header).unwrap();
        let value = |name: &str| -> u8 {
            let rest = text.split(&format!("{name} = ")).nth(1).unwrap();
            rest.split(';').next().unwrap().parse().unwrap()
        };
        assert_eq!(value("kAmidala"), AMIDALA);
        assert_eq!(value("kWirelessMin"), WIRELESS_MIN);
        assert_eq!(value("kWirelessMax"), WIRELESS_MAX);
        assert_eq!(value("kVocalizer"), VOCALIZER);
        assert_eq!(value("kDpsBase"), DPS_BASE);
        assert_eq!(value("kBridgeMin"), BRIDGE_MIN);
        assert_eq!(value("kBridgeMax"), BRIDGE_MAX);
        assert_eq!(value("kMaestroMin"), MAESTRO_MIN);
        assert_eq!(value("kMaestroMax"), MAESTRO_MAX);
    }
}
