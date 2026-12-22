//! Serves one firmware image to nodes updating over CAN: answers `uavcan.protocol.file.GetInfo`
//! and `file.Read` for the image's path, and NOT_FOUND for any other (docs/design.md, "Firmware
//! update"). The Rust side of C++ `FileServer` and `ImageSource`.
//!
//! The server takes a request out of the received transfer ([`FileServer::take`]) and answers it
//! afterwards from the image the board holds ([`FileServer::answer`]). An [`Updater`]
//! (`super::updater`) turns serving on for its update and off when it ends.
//!
//! [`Updater`]: super::updater::Updater

use crate::dronecan::frame::{Header, TransferKind};
use crate::dronecan::node_core::{Subscription, Transport};
use crate::dronecan::rx::Transfer;
use crate::dronecan::types::file::{
    EntryType, Error, GetInfo, GetInfoRequest, GetInfoResponse, Read, ReadRequest, ReadResponse,
};
use crate::dronecan::types::{Bytes, Payload, Service};

/// What the server reads: the staged image.
pub trait ImageSource {
    /// What BeginFirmwareUpdate names: two characters (`f` and a digit that differs from the
    /// last staged image's), so a file.Read request is one frame.
    fn path(&self) -> &[u8];
    fn size(&self) -> u32;
    /// Up to `buf.len()` bytes at `offset`; the count (0 at the end), or `None` on error.
    fn read(&mut self, offset: u32, buf: &mut [u8]) -> Option<usize>;
}

/// file.Read's data capacity.
pub const CHUNK: usize = ReadResponse::MAX_DATA;

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Stats {
    pub info_requests: u32,
    /// file.Read requests answered with data or end of file.
    pub reads: u32,
    /// Not serving, or another path.
    pub not_found: u32,
    /// The source failed or came up short.
    pub read_errors: u32,
    /// The node refused the answer.
    pub reply_failed: u32,
    /// The latest read, for an updater's progress and timeouts: the client's node ID (0 before
    /// any read), the offset, the offset plus the bytes sent, and the node's time.
    pub last_client: u8,
    pub last_offset: u32,
    pub last_end: u32,
    pub last_read_ms: u32,
}

/// A GetInfo or Read request, to [`answer`](FileServer::answer).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct FileRequest {
    pub path: Bytes<200>,
    /// `None` for GetInfo.
    pub offset: Option<u64>,
    request: Header,
    transfer_id: u8,
}

#[derive(Default)]
pub struct FileServer {
    serving: bool,
    stats: Stats,
}

impl FileServer {
    pub fn new() -> Self {
        Self::default()
    }

    /// Subscribe the node to these at boot: GetInfo and Read.
    pub fn subscriptions() -> [Subscription; 2] {
        [
            Subscription::request::<GetInfo>(),
            Subscription::request::<Read>(),
        ]
    }

    /// Serve the image handed to `answer`, or nothing (every request: NOT_FOUND). Clears the
    /// stats (C++ `setImage`).
    pub fn set_serving(&mut self, on: bool) {
        self.serving = on;
        self.stats = Stats::default();
    }

    pub fn serving(&self) -> bool {
        self.serving
    }

    /// The request in a received transfer, or `None` for any other transfer or one that doesn't
    /// decode (no answer).
    pub fn take(&mut self, t: &Transfer<'_>) -> Option<FileRequest> {
        if t.header.kind != TransferKind::Request {
            return None;
        }
        let (path, offset) = match t.header.data_type_id {
            id if id == GetInfo::ID as u16 => (GetInfoRequest::decode(t.payload).ok()?.path, None),
            id if id == Read::ID as u16 => {
                let req = ReadRequest::decode(t.payload).ok()?;
                (req.path, Some(req.offset))
            }
            _ => return None,
        };
        Some(FileRequest {
            path: path.path,
            offset,
            request: t.header,
            transfer_id: t.transfer_id,
        })
    }

    fn matches(&self, image: Option<&dyn ImageSource>, path: &[u8]) -> bool {
        self.serving && image.is_some_and(|i| i.path() == path)
    }

    /// Answers from `image` (`None`: no image, NOT_FOUND).
    pub fn answer(
        &mut self,
        link: &mut impl Transport,
        req: &FileRequest,
        image: Option<&mut dyn ImageSource>,
    ) {
        let found = self.matches(image.as_deref(), req.path.as_slice());
        let mut buf = [0u8; ReadResponse::MAX_SIZE];
        let (signature, len) = match req.offset {
            None => {
                self.stats.info_requests += 1;
                let res = match image {
                    Some(img) if found => GetInfoResponse {
                        size: img.size() as u64,
                        error: Error { value: Error::OK },
                        entry_type: EntryType {
                            flags: EntryType::FLAG_FILE | EntryType::FLAG_READABLE,
                        },
                    },
                    _ => {
                        self.stats.not_found += 1;
                        GetInfoResponse {
                            error: Error {
                                value: Error::NOT_FOUND,
                            },
                            ..Default::default()
                        }
                    }
                };
                (GetInfo::SIGNATURE, res.encode(&mut buf).unwrap_or(0))
            }
            Some(offset) => {
                let res = match image {
                    Some(img) if found => self.read(img, offset, req.request.source, link.now_ms()),
                    _ => {
                        self.stats.not_found += 1;
                        ReadResponse {
                            error: Error {
                                value: Error::NOT_FOUND,
                            },
                            data: Bytes::new(),
                        }
                    }
                };
                (Read::SIGNATURE, res.encode(&mut buf).unwrap_or(0))
            }
        };
        if !link.respond(&req.request, req.transfer_id, signature, &buf[..len]) {
            self.stats.reply_failed += 1;
        }
    }

    fn read(
        &mut self,
        img: &mut dyn ImageSource,
        offset: u64,
        client: u8,
        now: u32,
    ) -> ReadResponse {
        let size = img.size() as u64;
        let mut data = [0u8; CHUNK];
        let mut len = 0;
        if offset < size {
            let want = (size - offset).min(CHUNK as u64) as usize;
            // A short read before the end would tell the client the file ended.
            if img.read(offset as u32, &mut data[..want]) != Some(want) {
                self.stats.read_errors += 1;
                return ReadResponse {
                    error: Error {
                        value: Error::IO_ERROR,
                    },
                    data: Bytes::new(),
                };
            }
            len = want;
        }
        self.stats.reads += 1;
        self.stats.last_client = client;
        self.stats.last_offset = offset as u32;
        self.stats.last_end = offset as u32 + len as u32;
        self.stats.last_read_ms = now;
        ReadResponse {
            error: Error { value: Error::OK },
            data: Bytes::from_slice(&data[..len]),
        }
    }

    pub fn stats(&self) -> &Stats {
        &self.stats
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::dronecan::fake::FakeTransport;
    use crate::dronecan::tx_queue::frames_for;
    use crate::dronecan::types::file::Path;

    struct MemImage {
        path: &'static [u8],
        bytes: Vec<u8>,
        fail: bool,
        short: bool,
    }

    impl MemImage {
        fn new(size: usize) -> Self {
            Self {
                path: b"f1",
                bytes: (0..size).map(|i| (i * 7) as u8).collect(),
                fail: false,
                short: false,
            }
        }
    }

    impl ImageSource for MemImage {
        fn path(&self) -> &[u8] {
            self.path
        }
        fn size(&self) -> u32 {
            self.bytes.len() as u32
        }
        fn read(&mut self, offset: u32, buf: &mut [u8]) -> Option<usize> {
            if self.fail {
                return None;
            }
            let from = (offset as usize).min(self.bytes.len());
            let mut n = buf.len().min(self.bytes.len() - from);
            if self.short {
                n = n.saturating_sub(1);
            }
            buf[..n].copy_from_slice(&self.bytes[from..from + n]);
            Some(n)
        }
    }

    fn path(p: &[u8]) -> Path {
        Path {
            path: Bytes::from_slice(p),
        }
    }

    /// Asks `s` and returns the request's encoded length.
    fn ask(
        s: &mut FileServer,
        link: &mut FakeTransport,
        image: Option<&mut dyn ImageSource>,
        p: &[u8],
        offset: Option<u64>,
    ) -> usize {
        let mut buf = [0u8; ReadRequest::MAX_SIZE];
        let (id, n) = match offset {
            None => (
                GetInfo::ID,
                GetInfoRequest { path: path(p) }.encode(&mut buf).unwrap(),
            ),
            Some(offset) => (
                Read::ID,
                ReadRequest {
                    offset,
                    path: path(p),
                }
                .encode(&mut buf)
                .unwrap(),
            ),
        };
        let t = Transfer {
            header: Header::request(24, id, 61, 10),
            transfer_id: 3,
            payload: &buf[..n],
        };
        let req = s.take(&t).unwrap();
        s.answer(link, &req, image);
        n
    }

    fn info(link: &FakeTransport) -> GetInfoResponse {
        let r = link.responses.last().unwrap();
        assert_eq!(r.signature, GetInfo::SIGNATURE);
        GetInfoResponse::decode(&r.payload).unwrap()
    }

    fn read(link: &FakeTransport) -> ReadResponse {
        let r = link.responses.last().unwrap();
        assert_eq!(r.signature, Read::SIGNATURE);
        ReadResponse::decode(&r.payload).unwrap()
    }

    fn serving() -> (FileServer, FakeTransport) {
        let mut s = FileServer::new();
        s.set_serving(true);
        (s, FakeTransport::new())
    }

    #[test]
    fn subscribes_to_get_info_and_read() {
        let subs = FileServer::subscriptions();
        assert_eq!(subs.len(), 2);
    }

    #[test]
    fn get_info_reports_the_image() {
        let (mut s, mut link) = serving();
        let mut img = MemImage::new(1234);
        ask(&mut s, &mut link, Some(&mut img), b"f1", None);
        let r = info(&link);
        assert_eq!((r.error.value, r.size), (Error::OK, 1234));
        assert_eq!(
            r.entry_type.flags,
            EntryType::FLAG_FILE | EntryType::FLAG_READABLE
        );
        let sent = &link.responses[0];
        assert_eq!((sent.request.source, sent.transfer_id), (61, 3));
        assert_eq!(s.stats().info_requests, 1);
    }

    #[test]
    fn other_paths_and_no_image_are_not_found() {
        let (mut s, mut link) = serving();
        let mut img = MemImage::new(100);
        ask(&mut s, &mut link, Some(&mut img), b"f2", None);
        assert_eq!(info(&link).error.value, Error::NOT_FOUND);
        ask(&mut s, &mut link, Some(&mut img), b"f2", Some(0));
        assert_eq!(read(&link).error.value, Error::NOT_FOUND);
        assert!(read(&link).data.as_slice().is_empty());
        ask(&mut s, &mut link, None, b"f1", None);
        assert_eq!(info(&link).error.value, Error::NOT_FOUND);
        ask(&mut s, &mut link, None, b"f1", Some(0));
        assert_eq!(read(&link).error.value, Error::NOT_FOUND);
        // Not serving: the image's own path too.
        s.set_serving(false);
        assert!(!s.serving());
        ask(&mut s, &mut link, Some(&mut img), b"f1", Some(0));
        assert_eq!(read(&link).error.value, Error::NOT_FOUND);
        assert_eq!(s.stats().not_found, 1);
        assert_eq!(s.stats().reads, 0);
    }

    #[test]
    fn reads_the_whole_image_in_chunks() {
        let (mut s, mut link) = serving();
        let mut img = MemImage::new(600);
        let mut got = Vec::new();
        loop {
            link.now_ms += 5;
            ask(
                &mut s,
                &mut link,
                Some(&mut img),
                b"f1",
                Some(got.len() as u64),
            );
            let r = read(&link);
            assert_eq!(r.error.value, Error::OK);
            got.extend_from_slice(r.data.as_slice());
            if r.data.len() < CHUNK {
                break;
            }
        }
        assert_eq!(got, img.bytes);
        let st = s.stats();
        assert_eq!(st.reads, 3);
        assert_eq!(
            (st.last_client, st.last_offset, st.last_end, st.last_read_ms),
            (61, 512, 600, 15)
        );
    }

    #[test]
    fn exact_multiple_ends_with_an_empty_read() {
        let (mut s, mut link) = serving();
        let mut img = MemImage::new(2 * CHUNK);
        ask(&mut s, &mut link, Some(&mut img), b"f1", Some(CHUNK as u64));
        assert_eq!(read(&link).data.len(), CHUNK);
        ask(
            &mut s,
            &mut link,
            Some(&mut img),
            b"f1",
            Some(2 * CHUNK as u64),
        );
        let r = read(&link);
        assert_eq!((r.error.value, r.data.len()), (Error::OK, 0));
        // Past the end, too.
        ask(&mut s, &mut link, Some(&mut img), b"f1", Some(9999));
        assert_eq!(read(&link).data.len(), 0);
        assert_eq!(s.stats().reads, 3);
    }

    // The design relies on this: a read request with a 2-byte path is one frame.
    #[test]
    fn read_request_is_one_frame() {
        let (mut s, mut link) = serving();
        let mut img = MemImage::new(300);
        let n = ask(&mut s, &mut link, Some(&mut img), b"f1", Some(0));
        assert_eq!(frames_for(n), 1);
        assert_eq!(link.responses[0].request.priority, 24);
    }

    #[test]
    fn source_errors_are_io_errors_not_eof() {
        let (mut s, mut link) = serving();
        let mut img = MemImage::new(600);
        img.fail = true;
        ask(&mut s, &mut link, Some(&mut img), b"f1", Some(0));
        let r = read(&link);
        assert_eq!((r.error.value, r.data.len()), (Error::IO_ERROR, 0));
        img.fail = false;
        img.short = true;
        ask(&mut s, &mut link, Some(&mut img), b"f1", Some(256));
        assert_eq!(read(&link).error.value, Error::IO_ERROR);
        assert_eq!((s.stats().read_errors, s.stats().reads), (2, 0));
    }

    #[test]
    fn set_serving_clears_the_stats() {
        let (mut s, mut link) = serving();
        let mut img = MemImage::new(100);
        ask(&mut s, &mut link, Some(&mut img), b"f1", Some(0));
        assert_eq!(s.stats().reads, 1);
        s.set_serving(true);
        assert_eq!(*s.stats(), Stats::default());
    }

    #[test]
    fn a_reply_that_cannot_be_queued_is_counted() {
        let (mut s, mut link) = serving();
        let mut img = MemImage::new(100);
        link.refuse = true;
        ask(&mut s, &mut link, Some(&mut img), b"f1", Some(0));
        ask(&mut s, &mut link, Some(&mut img), b"f1", None);
        assert_eq!(s.stats().reply_failed, 2);
        assert!(link.responses.is_empty());
    }

    #[test]
    fn other_transfers_are_not_taken() {
        let mut s = FileServer::new();
        let other = Transfer {
            header: Header::request(24, Read::ID + 1, 61, 10),
            transfer_id: 0,
            payload: &[],
        };
        assert!(s.take(&other).is_none());
        let mut response = Header::request(24, Read::ID, 61, 10);
        response.kind = TransferKind::Response;
        let resp = Transfer {
            header: response,
            transfer_id: 0,
            payload: &[0, 0],
        };
        assert!(s.take(&resp).is_none());
        // Over-long: a path longer than the type holds.
        let long = [b'x'; 210];
        let bad = Transfer {
            header: Header::request(24, GetInfo::ID, 61, 10),
            transfer_id: 0,
            payload: &long,
        };
        assert!(s.take(&bad).is_none());
    }
}
