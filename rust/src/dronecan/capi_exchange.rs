//! CAPI (Capabilities API) lines over CAN (docs/design.md, "CAPI exchange"): the same text lines
//! a board reads and writes on its serial port, sent to one node with `punderworks.capi.Exchange`.
//! A multi-line reply is read one line per call, by index. PunderCAN doesn't parse the lines. The
//! Rust side of C++ `CapiExchangeServer` and `CapiExchangeClient`.

use super::client::{CallHandle, CallSpec, CallStatus};
use super::frame::{Header, TransferKind};
use super::node_core::{Subscription, Transport};
use super::rx::Transfer;
use super::text_command::InFlight;
use super::types::punderworks::capi::{Exchange, ExchangeRequest, ExchangeResponse};
use super::types::{Bytes, Payload, Service};

pub const PRIORITY: u8 = 16;

/// A request taken from the bus, to answer with [`CapiExchangeServer::answer`].
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct CapiRequest {
    pub caller: u8,
    /// 0 runs the request and returns reply line 0; N > 0 returns reply line N and must not run a
    /// write.
    pub index: u8,
    pub line: Bytes<{ ExchangeRequest::MAX_LINE }>,
    request: Header,
    transfer_id: u8,
}

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct ServerStats {
    /// Handled and answered (or tried to).
    pub requests: u32,
    /// Couldn't decode: no answer.
    pub malformed: u32,
    /// The node refused the reply (e.g. the queue is full).
    pub reply_failed: u32,
}

/// The board's side: answers Exchange requests with its CAPI handler.
#[derive(Default)]
pub struct CapiExchangeServer {
    stats: ServerStats,
}

impl CapiExchangeServer {
    pub fn new() -> Self {
        Self::default()
    }

    /// Subscribe the node to this at boot.
    pub fn subscription() -> Subscription {
        Subscription::request::<Exchange>()
    }

    /// The request in a received transfer, or `None` if it isn't an Exchange request or doesn't
    /// decode (counted).
    pub fn take(&mut self, t: &Transfer<'_>) -> Option<CapiRequest> {
        if t.header.kind != TransferKind::Request || t.header.data_type_id != Exchange::ID as u16 {
            return None;
        }
        let Ok(req) = ExchangeRequest::decode(t.payload) else {
            self.stats.malformed += 1;
            return None;
        };
        Some(CapiRequest {
            caller: t.header.source,
            index: req.index,
            line: req.line,
            request: t.header,
            transfer_id: t.transfer_id,
        })
    }

    /// Answers with one reply line (up to 179 bytes, cut beyond), and whether another follows.
    /// Leave the line empty where serial would stay silent: an empty line is always sent with
    /// `more` false.
    pub fn answer(
        &mut self,
        link: &mut impl Transport,
        req: &CapiRequest,
        line: &[u8],
        more: bool,
    ) -> bool {
        self.stats.requests += 1;
        let line: Bytes<{ ExchangeResponse::MAX_LINE }> = Bytes::from_slice(line);
        let res = ExchangeResponse {
            more: more && !line.is_empty(),
            line,
        };
        let mut buf = [0u8; ExchangeResponse::MAX_SIZE];
        let len = res.encode(&mut buf).unwrap_or(0);
        if !link.respond(
            &req.request,
            req.transfer_id,
            Exchange::SIGNATURE,
            &buf[..len],
        ) {
            self.stats.reply_failed += 1;
            return false;
        }
        true
    }

    pub fn stats(&self) -> &ServerStats {
        &self.stats
    }
}

/// A reply line.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct CapiAnswer {
    pub handle: CallHandle,
    /// Empty for a response that didn't decode (counted in `malformed`).
    pub line: Bytes<{ ExchangeResponse::MAX_LINE }>,
    /// Another line follows.
    pub more: bool,
}

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct ClientStats {
    pub sent: u32,
    pub answered: u32,
    /// Answered, but the response didn't decode.
    pub malformed: u32,
    /// Includes cancelled calls.
    pub timeouts: u32,
    /// Too long, no slot, or the node refused.
    pub not_sent: u32,
}

/// The client's side: sends request lines and decodes the reply lines.
pub struct CapiExchangeClient {
    calls: InFlight<{ CapiExchangeClient::SLOTS }>,
    stats: ClientStats,
}

impl Default for CapiExchangeClient {
    fn default() -> Self {
        Self::new()
    }
}

impl CapiExchangeClient {
    /// Calls that may wait for an answer at once. The node needs a free call slot for each.
    pub const SLOTS: usize = 8;

    pub fn new() -> Self {
        Self {
            calls: InFlight::new(),
            stats: ClientStats::default(),
        }
    }

    /// Sends `line` (at most 63 bytes) with reply index `index` to node `dest`, once: a call is
    /// never resent, so a late answer can't run a write twice. `None` if it wasn't sent.
    pub fn send(
        &mut self,
        link: &mut impl Transport,
        dest: u8,
        line: &[u8],
        index: u8,
        timeout_ms: u32,
    ) -> Option<CallHandle> {
        if line.len() > ExchangeRequest::MAX_LINE || !self.calls.has_room() {
            self.stats.not_sent += 1;
            return None;
        }
        let req = ExchangeRequest {
            index,
            line: Bytes::from_slice(line),
        };
        let mut buf = [0u8; ExchangeRequest::MAX_SIZE];
        let len = req.encode(&mut buf).unwrap_or(0);
        let spec = CallSpec {
            priority: PRIORITY,
            tries: 1, // never resent: a late answer must not run a write twice
            timeout_ms,
            ..CallSpec::to::<Exchange>(dest)
        };
        let Some(h) = link.call(&spec, &buf[..len]) else {
            self.stats.not_sent += 1;
            return None;
        };
        self.calls.add(h);
        self.stats.sent += 1;
        Some(h)
    }

    /// Hands it a call's response (`Received::Response`). `None` if the call isn't one of its
    /// own.
    pub fn on_response(&mut self, handle: CallHandle, t: &Transfer<'_>) -> Option<CapiAnswer> {
        if !self.calls.take(handle) {
            return None;
        }
        self.stats.answered += 1;
        let (line, more) = match ExchangeResponse::decode(t.payload) {
            Ok(res) => {
                let more = res.more && !res.line.is_empty();
                (res.line, more)
            }
            Err(_) => {
                self.stats.malformed += 1;
                (Bytes::new(), false)
            }
        };
        Some(CapiAnswer { handle, line, more })
    }

    /// Hands it a call that ended without a response (`Event::CallEnded`). True if it was one of
    /// its own.
    pub fn on_ended(&mut self, handle: CallHandle, _status: CallStatus) -> bool {
        if !self.calls.take(handle) {
            return false;
        }
        self.stats.timeouts += 1;
        true
    }

    pub fn in_flight(&self) -> usize {
        self.calls.count()
    }

    pub fn stats(&self) -> &ClientStats {
        &self.stats
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::dronecan::fake::FakeTransport;
    use crate::dronecan::frame::priority;

    fn request(index: u8, line: &[u8]) -> (Header, Vec<u8>) {
        let mut buf = [0u8; ExchangeRequest::MAX_SIZE];
        let n = ExchangeRequest {
            index,
            line: Bytes::from_slice(line),
        }
        .encode(&mut buf)
        .unwrap();
        (
            Header::request(priority::MEDIUM, Exchange::ID, 10, 61),
            buf[..n].to_vec(),
        )
    }

    #[test]
    fn server_answers_one_line_at_a_time() {
        let mut link = FakeTransport::default();
        let mut s = CapiExchangeServer::new();
        assert_eq!(
            CapiExchangeServer::subscription().data_type_id,
            Exchange::ID as u16
        );
        let (h, p) = request(2, b"$CAPI,list*00");
        let t = Transfer {
            header: h,
            transfer_id: 4,
            payload: &p,
        };
        let req = s.take(&t).unwrap();
        assert_eq!((req.caller, req.index), (10, 2));
        assert_eq!(req.line.as_slice(), b"$CAPI,list*00");
        assert!(s.answer(&mut link, &req, &[b'y'; 200], true));
        assert!(s.answer(&mut link, &req, b"", true)); // empty: more is dropped
        let first = ExchangeResponse::decode(&link.responses[0].payload).unwrap();
        assert_eq!((first.line.len(), first.more), (179, true));
        assert_eq!(link.responses[0].transfer_id, 4);
        let second = ExchangeResponse::decode(&link.responses[1].payload).unwrap();
        assert!(!second.more);
        link.refuse = true;
        assert!(!s.answer(&mut link, &req, b"x", false));
        // Other transfers are skipped; a bad one is counted.
        assert!(
            s.take(&Transfer {
                header: Header::request(priority::MEDIUM, Exchange::ID - 1, 10, 61),
                transfer_id: 0,
                payload: &[],
            })
            .is_none()
        );
        assert!(
            s.take(&Transfer {
                header: h,
                transfer_id: 0,
                payload: &[1; 65], // a longer line than the type holds
            })
            .is_none()
        );
        assert_eq!(
            *s.stats(),
            ServerStats {
                requests: 3,
                malformed: 1,
                reply_failed: 1
            }
        );
    }

    fn response(line: &[u8], more: bool) -> Vec<u8> {
        let mut buf = [0u8; ExchangeResponse::MAX_SIZE];
        let n = ExchangeResponse {
            more,
            line: Bytes::from_slice(line),
        }
        .encode(&mut buf)
        .unwrap();
        buf[..n].to_vec()
    }

    fn transfer(payload: &[u8]) -> Transfer<'_> {
        Transfer {
            header: Header::request(priority::MEDIUM, Exchange::ID, 61, 10),
            transfer_id: 0,
            payload,
        }
    }

    #[test]
    fn client_reads_reply_lines() {
        let mut link = FakeTransport::default();
        let mut c = CapiExchangeClient::new();
        let h = c.send(&mut link, 61, b"$CAPI,get*00", 1, 500).unwrap();
        let (spec, payload) = &link.calls[0];
        assert_eq!(
            (spec.dest, spec.service_id, spec.tries, spec.priority),
            (61, Exchange::ID, 1, PRIORITY)
        );
        let req = ExchangeRequest::decode(payload).unwrap();
        assert_eq!((req.index, req.line.as_slice()), (1, &b"$CAPI,get*00"[..]));
        assert_eq!(c.in_flight(), 1);
        let p = response(b"line one", true);
        assert!(c.on_response(h + 1, &transfer(&p)).is_none());
        let a = c.on_response(h, &transfer(&p)).unwrap();
        assert_eq!((a.line.as_slice(), a.more), (&b"line one"[..], true));
        // An empty line never has more; a bad response is an empty line, counted.
        let h = c.send(&mut link, 61, b"x", 0, 500).unwrap();
        let a = c.on_response(h, &transfer(&response(b"", true))).unwrap();
        assert!(!a.more);
        let h = c.send(&mut link, 61, b"x", 0, 500).unwrap();
        let a = c.on_response(h, &transfer(&[])).unwrap();
        assert!(a.line.is_empty());
        assert_eq!((c.stats().answered, c.stats().malformed), (3, 1));
    }

    #[test]
    fn client_counts_timeouts_and_refusals() {
        let mut link = FakeTransport::default();
        let mut c = CapiExchangeClient::new();
        assert!(c.send(&mut link, 61, &[b'x'; 64], 0, 500).is_none());
        let h = c.send(&mut link, 61, b"x", 0, 500).unwrap();
        assert!(c.on_ended(h, CallStatus::Cancelled));
        assert!(!c.on_ended(h, CallStatus::Cancelled));
        for _ in 0..CapiExchangeClient::SLOTS {
            assert!(c.send(&mut link, 61, b"x", 0, 500).is_some());
        }
        assert!(c.send(&mut link, 61, b"x", 0, 500).is_none());
        link.refuse = true;
        let mut c2 = CapiExchangeClient::new();
        assert!(c2.send(&mut link, 61, b"x", 0, 500).is_none());
        assert_eq!(
            (c.stats().timeouts, c.stats().not_sent, c.stats().sent),
            (1, 2, 9)
        );
        assert_eq!(c2.stats().not_sent, 1);
    }
}
