//! A CAN bootloader for a board that can't hold two images (`../docs/design.md`, "STM32 bridge CAN
//! bootloader"): the parts that aren't flash or reset. The C++ side is `handoff.h` and
//! `image_check.h`, and both lay out every byte the same way.
//!
//! - The application accepts `BeginFirmwareUpdate` ([`super::transfer::Update::begin_handoff`]),
//!   writes a [`HandoffRecord`] into RAM that survives a reset (an area both images agree on), and
//!   resets.
//! - The bootloader takes the record ([`HandoffRecord::take`]) and runs the update itself
//!   ([`super::transfer::Update::start_from`]).
//! - At every reset it checks the application ([`check_image`]): `scripts/stamp_image.py` wrote the
//!   image size and a CRC-32 into the app descriptor's reserved words, and only an intact image
//!   runs ([`boot_decision`]).

use super::descriptor::{AppDescriptor, Scanner};
use crate::crc32::{crc32, crc32_update};

/// The longest path a record holds, as C++'s `Updatee::kMaxPath`.
pub const MAX_PATH: usize = 200;

/// `reserved[2]` of a stamped descriptor: "STMP".
pub const IMAGE_STAMP: u32 = 0x5354_4D50;

// ---------------------------------------------------------------------------------------------
// The handoff record

/// What the application leaves for the bootloader: who serves the image and its path.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct HandoffRecord {
    /// The file server's node ID.
    pub source: u8,
    path_len: u8,
    path: [u8; MAX_PATH],
}

impl HandoffRecord {
    /// "HDOF".
    pub const MAGIC: u32 = 0x464F_4448;
    /// Bytes in RAM: magic (u32 LE), source, path length, 2 zero bytes, the path (200 bytes, zero
    /// padded), then a CRC-32 (u32 LE) of everything before it. RAM after power-up is noise.
    pub const SIZE: usize = 212;
    const CRC_AT: usize = Self::SIZE - 4;

    /// A record for `path`, cut to [`MAX_PATH`].
    pub fn new(source: u8, path: &[u8]) -> Self {
        let n = path.len().min(MAX_PATH);
        let mut p = [0u8; MAX_PATH];
        p[..n].copy_from_slice(&path[..n]);
        Self {
            source,
            path_len: n as u8,
            path: p,
        }
    }

    pub fn path(&self) -> &[u8] {
        &self.path[..self.path_len as usize]
    }

    /// Writes the record into `area` (at least [`Self::SIZE`] bytes). Panics if it's shorter.
    pub fn write(&self, area: &mut [u8]) {
        let b = &mut area[..Self::SIZE];
        b.fill(0);
        b[..4].copy_from_slice(&Self::MAGIC.to_le_bytes());
        b[4] = self.source;
        b[5] = self.path_len;
        b[8..8 + MAX_PATH].copy_from_slice(&self.path);
        let crc = crc32(&b[..Self::CRC_AT]);
        b[Self::CRC_AT..].copy_from_slice(&crc.to_le_bytes());
    }

    /// Reads the record in `area` and clears it, so it is used once. `None`, and still cleared, if
    /// there's no valid record (or `area` is shorter than [`Self::SIZE`]).
    pub fn take(area: &mut [u8]) -> Option<Self> {
        let b = area.get_mut(..Self::SIZE)?;
        let mut copy = [0u8; Self::SIZE];
        copy.copy_from_slice(b);
        b.fill(0);
        let word =
            |at: usize| u32::from_le_bytes([copy[at], copy[at + 1], copy[at + 2], copy[at + 3]]);
        let path_len = copy[5] as usize;
        if word(0) != Self::MAGIC
            || path_len == 0
            || path_len > MAX_PATH
            || word(Self::CRC_AT) != crc32(&copy[..Self::CRC_AT])
        {
            return None;
        }
        let mut path = [0u8; MAX_PATH];
        path.copy_from_slice(&copy[8..8 + MAX_PATH]);
        Some(Self {
            source: copy[4],
            path_len: path_len as u8,
            path,
        })
    }
}

// ---------------------------------------------------------------------------------------------
// The stamped image check

/// Where `reserved[0]` and `reserved[1]` sit in a descriptor: read as 0 for the CRC.
const STAMP_AT: usize = 20;
const STAMP_LEN: usize = 8;

/// The descriptor says `stamp_image.py` stamped its image: `reserved[0]` is the image size and
/// `reserved[1]` its CRC.
pub fn image_stamped(d: &AppDescriptor) -> bool {
    d.reserved[2] == IMAGE_STAMP
}

/// The CRC `stamp_image.py` computes: the whole image (`image`, its stamped size long) with the
/// descriptor's `reserved[0]` and `reserved[1]` read as 0. `desc_offset` is where the descriptor
/// starts. Panics if the descriptor doesn't fit in `image`.
pub fn image_crc(image: &[u8], desc_offset: u32) -> u32 {
    let a = desc_offset as usize + STAMP_AT;
    let crc = crc32_update(0, &image[..a]);
    let crc = crc32_update(crc, &[0; STAMP_LEN]);
    crc32_update(crc, &image[a + STAMP_LEN..])
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum StampStatus {
    Ok,
    /// None, or more than one, within the stamped size.
    NoDescriptor,
    NotStamped,
    /// The stamped size doesn't fit the region or the descriptor.
    BadSize,
    BadCrc,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct StampCheck {
    pub status: StampStatus,
    /// Valid unless [`StampStatus::NoDescriptor`].
    pub desc_offset: u32,
    /// The stamped size, valid from [`StampStatus::BadSize`] on.
    pub size: u32,
    /// Valid unless [`StampStatus::NoDescriptor`].
    pub desc: Option<AppDescriptor>,
}

/// Checks the image at the start of `region` (the application's flash): one valid descriptor,
/// stamped, with a size that fits and a matching CRC. Erased flash (0xFF) has no descriptor.
pub fn check_image(region: &[u8]) -> StampCheck {
    let mut out = StampCheck {
        status: StampStatus::NoDescriptor,
        desc_offset: 0,
        size: 0,
        desc: None,
    };
    // Find the first descriptor; it says how far the image goes.
    const STEP: usize = 256;
    let mut scan = Scanner::default();
    let mut pos = 0;
    while pos < region.len() && scan.count() == 0 {
        let n = (region.len() - pos).min(STEP);
        scan.feed(&region[pos..pos + n]);
        pos += n;
    }
    let Some((desc, at)) = scan.found() else {
        return out;
    };
    out.desc_offset = at;
    out.desc = Some(desc);
    if !image_stamped(&desc) {
        out.status = StampStatus::NotStamped;
        return out;
    }
    out.size = desc.reserved[0];
    let size = out.size as usize;
    if size > region.len() || size < at as usize + AppDescriptor::SIZE {
        out.status = StampStatus::BadSize;
        return out;
    }
    // Exactly one descriptor within the image. The scanner may have read past the image's end
    // looking for the first; count only what lies inside.
    if pos > size {
        scan = Scanner::default();
        scan.feed(&region[..size]);
    } else {
        scan.feed(&region[pos..size]);
    }
    if scan.count() != 1 {
        out.status = StampStatus::NoDescriptor;
        return out;
    }
    out.status = if image_crc(&region[..size], at) == desc.reserved[1] {
        StampStatus::Ok
    } else {
        StampStatus::BadCrc
    };
    out
}

/// What the bootloader does at reset.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum BootAction {
    /// No handoff, and the application checks out.
    RunApp,
    /// A handoff record: update from its source and path.
    Update,
    /// No good application: stay on the bus, accept an update.
    Maintenance,
}

pub fn boot_decision(have_handoff: bool, app: StampStatus) -> BootAction {
    if have_handoff {
        BootAction::Update
    } else if app == StampStatus::Ok {
        BootAction::RunApp
    } else {
        BootAction::Maintenance
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    const OLD: AppDescriptor =
        AppDescriptor::new("com.punderworks.bridge", 1, 0, 3, 1, 0, 0, 0x1111);
    const NEW: AppDescriptor =
        AppDescriptor::new("com.punderworks.bridge", 1, 0, 3, 1, 1, 0, 0x2222);

    /// An image of `size` bytes with the descriptor at `at`, stamped as `stamp_image.py` does
    /// unless `stamp` is false (as the C++ test's `image()`).
    fn image(d: &AppDescriptor, size: u32, at: u32, stamp: bool) -> Vec<u8> {
        let mut img: Vec<u8> = (0..size).map(|i| (i.wrapping_mul(37) + 11) as u8).collect();
        let mut s = *d;
        if stamp {
            s.reserved = [0, 0, IMAGE_STAMP];
        }
        let at = at as usize;
        img[at..at + 80].copy_from_slice(&s.to_bytes());
        if stamp {
            let crc = image_crc(&img, at as u32);
            s.reserved[0] = size;
            s.reserved[1] = crc;
            img[at..at + 80].copy_from_slice(&s.to_bytes());
        }
        img
    }

    /// The application's flash: the image, then erased flash.
    fn flash(img: &[u8], region: usize) -> Vec<u8> {
        let mut f = vec![0xFF; region];
        f[..img.len()].copy_from_slice(img);
        f
    }

    /// The same bytes and CRC as the C++ test and `stamp_image.py`
    /// (`scripts/tests/test_stamp_image.py`, `test_crc_matches_the_cpp_test`).
    #[test]
    fn crc_matches_cpp_and_stamp_image() {
        let img = image(&NEW, 5000, 0x200, true);
        let d = AppDescriptor::parse(img[0x200..0x250].try_into().unwrap()).unwrap();
        assert_eq!(d.reserved[0], 5000);
        assert_eq!(d.reserved[1], 0x394F_0D63);
    }

    #[test]
    fn stamped_image_checks_out() {
        let f = flash(&image(&NEW, 5000, 0x200, true), 16384);
        let c = check_image(&f);
        assert_eq!(c.status, StampStatus::Ok);
        assert_eq!((c.desc_offset, c.size), (0x200, 5000));
        assert_eq!(c.desc.unwrap().sw_minor, 1);
        assert!(image_stamped(&c.desc.unwrap()));
    }

    #[test]
    fn small_image_ignores_what_follows_it() {
        let img = image(&NEW, 600, 0x200, true);
        let mut f = flash(&img, 16384);
        f[640..720].copy_from_slice(&OLD.to_bytes()); // a stale descriptor after the image
        assert_eq!(check_image(&f).status, StampStatus::Ok);
        // The image exactly fills the region.
        assert_eq!(check_image(&img).status, StampStatus::Ok);
    }

    #[test]
    fn bad_images_are_caught() {
        assert_eq!(check_image(&[0xFF; 4096]).status, StampStatus::NoDescriptor);
        let f = flash(&image(&NEW, 5000, 0x200, false), 16384);
        assert_eq!(check_image(&f).status, StampStatus::NotStamped);
        let mut f = flash(&image(&NEW, 5000, 0x200, true), 16384);
        f[4000] ^= 1;
        assert_eq!(check_image(&f).status, StampStatus::BadCrc);
        // Cut off: half the image erased, as after a power cut mid-update.
        let mut f = flash(&image(&NEW, 5000, 0x200, true), 16384);
        f[2500..5000].fill(0xFF);
        assert_eq!(check_image(&f).status, StampStatus::BadCrc);
        // Two descriptors inside the image.
        let mut two = image(&NEW, 5000, 0x200, true);
        two[3000..3080].copy_from_slice(&OLD.to_bytes());
        assert_eq!(
            check_image(&flash(&two, 16384)).status,
            StampStatus::NoDescriptor
        );
    }

    #[test]
    fn stamped_size_must_fit() {
        let mut img = image(&NEW, 5000, 0x200, true);
        let mut d = AppDescriptor::parse(img[0x200..0x250].try_into().unwrap()).unwrap();
        d.reserved[0] = 20000; // past the region
        img[0x200..0x250].copy_from_slice(&d.to_bytes());
        let c = check_image(&flash(&img, 16384));
        assert_eq!((c.status, c.size), (StampStatus::BadSize, 20000));
        d.reserved[0] = 0x200 + 40; // ends inside the descriptor
        img[0x200..0x250].copy_from_slice(&d.to_bytes());
        assert_eq!(
            check_image(&flash(&img, 16384)).status,
            StampStatus::BadSize
        );
    }

    #[test]
    fn boot_decisions() {
        use BootAction::*;
        use StampStatus::*;
        assert_eq!(boot_decision(true, Ok), Update);
        assert_eq!(boot_decision(true, BadCrc), Update);
        assert_eq!(boot_decision(false, Ok), RunApp);
        for s in [BadCrc, NoDescriptor, NotStamped, BadSize] {
            assert_eq!(boot_decision(false, s), Maintenance);
        }
    }

    #[test]
    fn handoff_record_is_taken_once() {
        let mut ram = [0u8; HandoffRecord::SIZE + 1];
        HandoffRecord::new(10, b"f3").write(&mut ram[1..]); // any alignment
        let r = HandoffRecord::take(&mut ram[1..]).unwrap();
        assert_eq!((r.source, r.path()), (10, &b"f3"[..]));
        assert_eq!(HandoffRecord::take(&mut ram[1..]), None); // cleared
        assert_eq!(HandoffRecord::take(&mut [0u8; 10]), None); // too short
    }

    #[test]
    fn handoff_record_rejects_noise() {
        let mut ram: Vec<u8> = (0..HandoffRecord::SIZE)
            .map(|i| (i * 131 + 7) as u8)
            .collect();
        assert_eq!(HandoffRecord::take(&mut ram), None);
        // Right magic, wrong CRC.
        HandoffRecord::new(10, b"f3").write(&mut ram);
        ram[8] ^= 1;
        assert_eq!(HandoffRecord::take(&mut ram), None);
        // No path.
        HandoffRecord::new(10, b"").write(&mut ram);
        assert_eq!(HandoffRecord::take(&mut ram), None);
        // An overlong path is clamped.
        HandoffRecord::new(10, &[b'p'; 255]).write(&mut ram);
        assert_eq!(
            HandoffRecord::take(&mut ram).unwrap().path().len(),
            MAX_PATH
        );
    }

    /// The bytes the C++ `HandoffRecord::write` produces for the same record
    /// (test/test_bootloader, `test_handoff_record_matches_rust`).
    #[test]
    fn handoff_record_matches_cpp_bytes() {
        let mut ram = [0xAAu8; HandoffRecord::SIZE];
        HandoffRecord::new(10, b"f3").write(&mut ram);
        assert_eq!(ram[..8], [0x48, 0x44, 0x4F, 0x46, 10, 2, 0, 0]);
        assert_eq!(&ram[8..10], b"f3");
        assert!(ram[10..208].iter().all(|&b| b == 0));
        assert_eq!(ram[208..], crc32(&ram[..208]).to_le_bytes());
        assert_eq!(crc32(&ram[..208]), HANDOFF_F3_CRC);
    }

    /// CRC of the record above; the C++ test checks the same value.
    const HANDOFF_F3_CRC: u32 = 0x3F8E_E5CC;
}
