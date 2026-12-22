//! Firmware update over CAN for a board that receives images (`../docs/design.md`, "Firmware
//! update"): the checks it makes on a received image before switching to it.
//!
//! - [`descriptor`]: the PunderWorks app descriptor, and a scanner that finds it as the image
//!   streams in.
//! - [`image`]: the ESP image check (layout, chip, checksum, SHA-256) that ESP-IDF's
//!   `esp_ota_end` would make.
//! - [`marker`]: the record, written before switching slots, that tells the new image it came
//!   over CAN and from which node.
//! - [`transfer`]: the update itself, from `BeginFirmwareUpdate` to the restart. The board says
//!   when it may start, must stop and may restart ([`transfer::Conditions`]).
//! - [`confirm`]: after the restart, keep the new image or roll it back.
//! - [`bootloader`]: for a board with one image and a CAN bootloader (the STM32 bridge): the
//!   handoff record, the stamped image check and the boot decision.

pub mod bootloader;
pub mod confirm;
pub mod descriptor;
pub mod file_server;
pub mod image;
pub mod marker;
pub mod transfer;
pub mod updater;

#[cfg(test)]
mod testing;
