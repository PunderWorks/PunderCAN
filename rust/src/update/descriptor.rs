//! The PunderWorks app descriptor: an 80-byte struct in every PunderWorks firmware image saying
//! which board and hardware it's for and which version it is (PunderCAN docs/design.md, "App
//! descriptor", and `src/punder_can/app_descriptor.h`, which this matches byte for byte; both
//! decode the golden `test/fixtures/app_descriptor.hex`).
//!
//! Amidala reads it from an uploaded image before offering it to a node, and the board checks it again
//! in the image it has received before switching to it.

use core::hint::black_box;

/// The descriptor, as it sits in the image: little-endian, 8-byte aligned, 80 bytes.
#[repr(C, align(8))]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct AppDescriptor {
    /// `"PWAppDsc"`, no NUL.
    pub magic: [u8; 8],
    /// [`AppDescriptor::LAYOUT`].
    pub layout: u8,
    /// The hardware this image runs on: `hw_major`, minor `hw_minor_min..=hw_minor_max`.
    pub hw_major: u8,
    pub hw_minor_min: u8,
    pub hw_minor_max: u8,
    /// Reported in GetNodeInfo.
    pub sw_major: u8,
    pub sw_minor: u8,
    /// Shown by Amidala; GetNodeInfo has no field for it.
    pub sw_patch: u8,
    pub reserved0: u8,
    /// Short git hash, reported in GetNodeInfo.
    pub vcs_commit: u32,
    /// 0. Room for a size and CRC stamped after the build, should a bootloader need them.
    pub reserved: [u32; 3],
    /// The node name, e.g. `com.punderworks.droidpowersense`, NUL-padded and NUL-terminated.
    pub board: [u8; AppDescriptor::BOARD_LEN],
}

const _: () = assert!(core::mem::size_of::<AppDescriptor>() == AppDescriptor::SIZE);
const _: () = assert!(core::mem::align_of::<AppDescriptor>() == 8);
const _: () = assert!(core::mem::offset_of!(AppDescriptor, layout) == 8);
const _: () = assert!(core::mem::offset_of!(AppDescriptor, vcs_commit) == 16);
const _: () = assert!(core::mem::offset_of!(AppDescriptor, board) == 32);

/// The magic, bit-inverted, so that the code looking for descriptors doesn't plant a second copy
/// of the magic in the image it is part of.
const MAGIC_INVERTED: [u8; 8] = invert(*b"PWAppDsc");

const fn invert(b: [u8; 8]) -> [u8; 8] {
    let mut out = [0; 8];
    let mut i = 0;
    while i < 8 {
        out[i] = !b[i];
        i += 1;
    }
    out
}

impl AppDescriptor {
    pub const SIZE: usize = 80;
    pub const LAYOUT: u8 = 1;
    pub const BOARD_LEN: usize = 48;

    /// A descriptor for `board`, with the magic and layout filled in. `board` must be shorter
    /// than [`Self::BOARD_LEN`] so it stays NUL-terminated (checked at compile time when used
    /// in a `const`).
    #[allow(clippy::too_many_arguments)]
    pub const fn new(
        board: &str,
        hw_major: u8,
        hw_minor_min: u8,
        hw_minor_max: u8,
        sw_major: u8,
        sw_minor: u8,
        sw_patch: u8,
        vcs_commit: u32,
    ) -> Self {
        let name = board.as_bytes();
        assert!(!name.is_empty() && name.len() < Self::BOARD_LEN);
        let mut board = [0; Self::BOARD_LEN];
        let mut i = 0;
        while i < name.len() {
            board[i] = name[i];
            i += 1;
        }
        Self {
            magic: invert(MAGIC_INVERTED),
            layout: Self::LAYOUT,
            hw_major,
            hw_minor_min,
            hw_minor_max,
            sw_major,
            sw_minor,
            sw_patch,
            reserved0: 0,
            vcs_commit,
            reserved: [0; 3],
            board,
        }
    }

    /// Its 80 bytes, as the C++ struct lays them out (little-endian words).
    pub fn to_bytes(&self) -> [u8; Self::SIZE] {
        let mut b = [0u8; Self::SIZE];
        b[..8].copy_from_slice(&self.magic);
        b[8..16].copy_from_slice(&[
            self.layout,
            self.hw_major,
            self.hw_minor_min,
            self.hw_minor_max,
            self.sw_major,
            self.sw_minor,
            self.sw_patch,
            self.reserved0,
        ]);
        b[16..20].copy_from_slice(&self.vcs_commit.to_le_bytes());
        for (i, w) in self.reserved.iter().enumerate() {
            b[20 + 4 * i..24 + 4 * i].copy_from_slice(&w.to_le_bytes());
        }
        b[32..].copy_from_slice(&self.board);
        b
    }

    /// Reads one from its 80 bytes; `None` unless [`Self::is_valid`].
    pub fn parse(bytes: &[u8; Self::SIZE]) -> Option<Self> {
        let u32_at =
            |i: usize| u32::from_le_bytes([bytes[i], bytes[i + 1], bytes[i + 2], bytes[i + 3]]);
        let mut magic = [0; 8];
        magic.copy_from_slice(&bytes[..8]);
        let mut board = [0; Self::BOARD_LEN];
        board.copy_from_slice(&bytes[32..]);
        let d = Self {
            magic,
            layout: bytes[8],
            hw_major: bytes[9],
            hw_minor_min: bytes[10],
            hw_minor_max: bytes[11],
            sw_major: bytes[12],
            sw_minor: bytes[13],
            sw_patch: bytes[14],
            reserved0: bytes[15],
            vcs_commit: u32_at(16),
            reserved: [u32_at(20), u32_at(24), u32_at(28)],
            board,
        };
        d.is_valid().then_some(d)
    }

    /// Well formed: the magic, a known layout, and a board name that is non-empty and
    /// NUL-terminated (PunderCAN's `appDescriptorValid`).
    pub fn is_valid(&self) -> bool {
        is_magic(&self.magic)
            && self.layout == Self::LAYOUT
            && self.board[0] != 0
            && self.board.contains(&0)
    }

    /// The board name, up to its first NUL.
    pub fn board_name(&self) -> &[u8] {
        let end = self
            .board
            .iter()
            .position(|&b| b == 0)
            .unwrap_or(Self::BOARD_LEN);
        &self.board[..end]
    }

    /// Runs on hardware `major.minor`.
    pub fn fits_hardware(&self, major: u8, minor: u8) -> bool {
        major == self.hw_major && (self.hw_minor_min..=self.hw_minor_max).contains(&minor)
    }

    /// Is for node `name` and runs on hardware `major.minor`.
    pub fn fits(&self, name: &[u8], major: u8, minor: u8) -> bool {
        self.board_name() == name && self.fits_hardware(major, minor)
    }
}

fn is_magic(bytes: &[u8]) -> bool {
    // black_box keeps the compiler from folding the inverted table back into the magic.
    let inverted = black_box(&MAGIC_INVERTED);
    bytes.len() == 8 && bytes.iter().zip(inverted).all(|(&b, &i)| !b == i)
}

/// Finds descriptors in an image fed to it in order, in pieces of any size. Looks at every 4-byte
/// aligned offset: an ESP image keeps its segments only 4-byte aligned.
#[derive(Clone, Debug)]
pub struct Scanner {
    /// The last [`AppDescriptor::SIZE`] bytes, as a ring.
    ring: [u8; AppDescriptor::SIZE],
    pos: u32,
    count: u32,
    found: Option<(AppDescriptor, u32)>,
}

impl Default for Scanner {
    fn default() -> Self {
        Self {
            ring: [0; AppDescriptor::SIZE],
            pos: 0,
            count: 0,
            found: None,
        }
    }
}

impl Scanner {
    pub fn feed(&mut self, data: &[u8]) {
        for &b in data {
            self.ring[self.pos as usize % AppDescriptor::SIZE] = b;
            self.pos += 1;
            // A descriptor ending here started SIZE bytes back; check it if that was aligned.
            let Some(start) = self.pos.checked_sub(AppDescriptor::SIZE as u32) else {
                continue;
            };
            if start % 4 != 0 {
                continue;
            }
            let mut bytes = [0; AppDescriptor::SIZE];
            for (i, out) in bytes.iter_mut().enumerate() {
                *out = self.ring[(start as usize + i) % AppDescriptor::SIZE];
            }
            if !is_magic(&bytes[..8]) {
                continue;
            }
            if let Some(d) = AppDescriptor::parse(&bytes) {
                self.count += 1;
                self.found.get_or_insert((d, start));
            }
        }
    }

    /// Valid descriptors seen so far. An image is usable only with exactly one.
    pub fn count(&self) -> u32 {
        self.count
    }

    /// The first one and its offset in the image.
    pub fn found(&self) -> Option<(AppDescriptor, u32)> {
        self.found
    }

    /// Bytes fed so far.
    pub fn len(&self) -> u32 {
        self.pos
    }

    pub fn is_empty(&self) -> bool {
        self.pos == 0
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    const DPS: AppDescriptor = AppDescriptor::new(
        "com.punderworks.droidpowersense",
        1,
        0,
        1,
        0,
        2,
        3,
        0x1a2b_3c4d,
    );

    fn bytes(d: &AppDescriptor) -> [u8; 80] {
        super::super::testing::descriptor_bytes(d)
    }

    #[test]
    fn to_bytes_is_the_struct_layout() {
        let mut d = DPS;
        d.reserved = [1, 0x0203_0405, 0x5354_4D50];
        assert_eq!(d.to_bytes(), bytes(&d));
        assert_eq!(AppDescriptor::parse(&d.to_bytes()), Some(d));
    }

    #[test]
    fn layout_matches_pundercan() {
        let b = bytes(&DPS);
        assert_eq!(&b[..8], b"PWAppDsc");
        assert_eq!(b[8..16], [1, 1, 0, 1, 0, 2, 3, 0]);
        assert_eq!(b[16..20], [0x4d, 0x3c, 0x2b, 0x1a]);
        assert_eq!(b[20..32], [0; 12]);
        assert_eq!(&b[32..63], b"com.punderworks.droidpowersense");
        assert!(b[63..].iter().all(|&x| x == 0));
        assert_eq!(AppDescriptor::parse(&b), Some(DPS));
    }

    #[test]
    fn validity_rules() {
        let mut b = bytes(&DPS);
        b[8] = 2; // unknown layout
        assert_eq!(AppDescriptor::parse(&b), None);
        let mut b = bytes(&DPS);
        b[32] = 0; // empty name
        assert_eq!(AppDescriptor::parse(&b), None);
        let mut b = bytes(&DPS);
        b[32..].fill(b'x'); // no NUL
        assert_eq!(AppDescriptor::parse(&b), None);
        let mut b = bytes(&DPS);
        b[0] = b'p';
        assert_eq!(AppDescriptor::parse(&b), None);
    }

    #[test]
    fn fits_name_and_hardware_range() {
        assert!(DPS.fits(b"com.punderworks.droidpowersense", 1, 1));
        assert!(DPS.fits(b"com.punderworks.droidpowersense", 1, 0));
        assert!(!DPS.fits(b"com.punderworks.droidpowersense", 1, 2));
        assert!(!DPS.fits(b"com.punderworks.droidpowersense", 2, 0));
        assert!(!DPS.fits(b"com.punderworks.body", 1, 1));
        assert!(!DPS.fits(b"com.punderworks.droidpowersens", 1, 1));
    }

    fn image_with(at: &[usize], len: usize) -> Vec<u8> {
        let mut img: Vec<u8> = (0..len).map(|i| (i * 7 + 3) as u8).collect();
        for &off in at {
            img[off..off + 80].copy_from_slice(&bytes(&DPS));
        }
        img
    }

    #[test]
    fn scanner_finds_one_in_any_chunking() {
        let img = image_with(&[0x120], 4096);
        for chunk in [1, 3, 79, 80, 256, 4096] {
            let mut s = Scanner::default();
            for piece in img.chunks(chunk) {
                s.feed(piece);
            }
            assert_eq!(s.count(), 1, "chunk {chunk}");
            assert_eq!(s.found(), Some((DPS, 0x120)));
            assert_eq!(s.len(), 4096);
        }
    }

    #[test]
    fn scanner_counts_two_and_skips_unaligned() {
        let mut s = Scanner::default();
        s.feed(&image_with(&[8, 1000], 2048));
        assert_eq!(s.count(), 2);
        assert_eq!(s.found().map(|(_, at)| at), Some(8));
        let mut s = Scanner::default();
        s.feed(&image_with(&[6], 512)); // not 4-byte aligned
        assert_eq!(s.count(), 0);
        assert!(s.found().is_none());
    }

    #[test]
    fn the_scanner_holds_no_plain_magic() {
        assert_ne!(MAGIC_INVERTED, *b"PWAppDsc");
        assert_eq!(invert(MAGIC_INVERTED), *b"PWAppDsc");
    }

    /// The golden descriptor the C++ test decodes too (`../test/fixtures/app_descriptor.hex`).
    #[test]
    fn golden_fixture_decodes() {
        let path = concat!(
            env!("CARGO_MANIFEST_DIR"),
            "/../test/fixtures/app_descriptor.hex"
        );
        let text = std::fs::read_to_string(path).unwrap();
        let hex: String = text
            .lines()
            .filter(|l| !l.starts_with('#'))
            .flat_map(|l| l.trim().chars())
            .collect();
        let b: Vec<u8> = (0..hex.len())
            .step_by(2)
            .map(|i| u8::from_str_radix(&hex[i..i + 2], 16).unwrap())
            .collect();
        let b: [u8; AppDescriptor::SIZE] = b.try_into().unwrap();
        let d = AppDescriptor::parse(&b).expect("valid");
        assert_eq!(d.board_name(), b"com.punderworks.example");
        assert_eq!((d.hw_major, d.hw_minor_min, d.hw_minor_max), (2, 1, 3));
        assert_eq!((d.sw_major, d.sw_minor, d.sw_patch), (1, 2, 3));
        assert_eq!(d.vcs_commit, 0x1a2b_3c4d);
        assert_eq!(
            d,
            AppDescriptor::new("com.punderworks.example", 2, 1, 3, 1, 2, 3, 0x1a2b_3c4d)
        );
    }
}
