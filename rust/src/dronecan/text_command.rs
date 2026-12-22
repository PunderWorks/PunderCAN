//! Text commands over CAN (docs/design.md, "Text commands"): the board's own command strings
//! (`BD:STOP`, `:OP01`), sent to one node with `punderworks.command.Text` and answered with a
//! result and an optional reply. PunderCAN doesn't parse them. The Rust side of C++
//! `TextCommandServer` and `TextCommandSender`.
//!
//! The server takes a request out of the received transfer ([`TextCommandServer::take`]), the
//! board runs its dispatcher, and [`TextCommandServer::answer`] replies. The sender sends
//! ([`TextCommandSender::send`]) and is handed the node's responses and ended calls.

use super::client::{CallHandle, CallSpec, CallStatus};
use super::frame::{Header, TransferKind};
use super::node_core::{Subscription, Transport};
use super::rx::Transfer;
use super::types::punderworks::command::{Text, TextRequest, TextResponse};
use super::types::{Bytes, Payload, Service};

pub const PRIORITY: u8 = 16;

/// A request taken from the bus, to answer with [`TextCommandServer::answer`].
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct TextCommand {
    pub caller: u8,
    pub text: Bytes<{ TextRequest::MAX_TEXT }>,
    request: Header,
    transfer_id: u8,
}

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct ServerStats {
    /// Handled and answered (or tried to).
    pub commands: u32,
    /// Couldn't decode: no answer.
    pub malformed: u32,
    /// The node refused the reply.
    pub reply_failed: u32,
}

/// The board's side: answers Text requests with its dispatcher.
#[derive(Default)]
pub struct TextCommandServer {
    stats: ServerStats,
}

impl TextCommandServer {
    pub fn new() -> Self {
        Self::default()
    }

    /// Subscribe the node to this at boot.
    pub fn subscription() -> Subscription {
        Subscription::request::<Text>()
    }

    /// The command in a received transfer, or `None` if it isn't a Text request or doesn't
    /// decode (counted).
    pub fn take(&mut self, t: &Transfer<'_>) -> Option<TextCommand> {
        if t.header.kind != TransferKind::Request || t.header.data_type_id != Text::ID as u16 {
            return None;
        }
        let Ok(req) = TextRequest::decode(t.payload) else {
            self.stats.malformed += 1;
            return None;
        };
        Some(TextCommand {
            caller: t.header.source,
            text: req.text,
            request: t.header,
            transfer_id: t.transfer_id,
        })
    }

    /// Answers `cmd` with a `TextResponse::RESULT_*` and up to 100 bytes of reply (cut beyond).
    pub fn answer(
        &mut self,
        link: &mut impl Transport,
        cmd: &TextCommand,
        result: u8,
        reply: &[u8],
    ) -> bool {
        self.stats.commands += 1;
        let res = TextResponse {
            result,
            reply: Bytes::from_slice(reply),
        };
        let mut buf = [0u8; TextResponse::MAX_SIZE];
        let len = res.encode(&mut buf).unwrap_or(0);
        if !link.respond(&cmd.request, cmd.transfer_id, Text::SIGNATURE, &buf[..len]) {
            self.stats.reply_failed += 1;
            return false;
        }
        true
    }

    pub fn stats(&self) -> &ServerStats {
        &self.stats
    }
}

/// Calls in flight for a client helper: which of the node's calls are its own.
pub(crate) struct InFlight<const N: usize> {
    handles: [CallHandle; N],
}

impl<const N: usize> InFlight<N> {
    pub const fn new() -> Self {
        Self { handles: [0; N] }
    }

    pub fn has_room(&self) -> bool {
        self.handles.contains(&0)
    }

    pub fn add(&mut self, h: CallHandle) {
        if let Some(s) = self.handles.iter_mut().find(|s| **s == 0) {
            *s = h;
        }
    }

    /// Forgets `h`; true if it was one of these.
    pub fn take(&mut self, h: CallHandle) -> bool {
        match self.handles.iter_mut().find(|s| **s == h && h != 0) {
            Some(s) => {
                *s = 0;
                true
            }
            None => false,
        }
    }

    pub fn count(&self) -> usize {
        self.handles.iter().filter(|h| **h != 0).count()
    }
}

/// The answer to a sent command.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct TextAnswer {
    pub handle: CallHandle,
    /// `TextResponse::RESULT_*`; `RESULT_INVALID` for a response that didn't decode.
    pub result: u8,
    pub reply: Bytes<{ TextResponse::MAX_REPLY }>,
}

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SenderStats {
    pub sent: u32,
    pub answered: u32,
    /// Includes cancelled calls.
    pub timeouts: u32,
    /// Too long, no slot, or the node refused.
    pub not_sent: u32,
}

/// The caller's side (Amidala): sends commands and decodes the answers.
pub struct TextCommandSender {
    calls: InFlight<{ TextCommandSender::SLOTS }>,
    stats: SenderStats,
}

impl Default for TextCommandSender {
    fn default() -> Self {
        Self::new()
    }
}

impl TextCommandSender {
    /// Commands that may wait for an answer at once. The node needs a free call slot for each.
    pub const SLOTS: usize = 8;

    pub fn new() -> Self {
        Self {
            calls: InFlight::new(),
            stats: SenderStats::default(),
        }
    }

    /// Sends `text` (at most 120 bytes) to node `dest`, once: a command is never resent. Keep
    /// `timeout_ms` short for a stream of commands, so a lost answer frees its slot quickly.
    /// `None` if it wasn't sent.
    pub fn send(
        &mut self,
        link: &mut impl Transport,
        dest: u8,
        text: &[u8],
        timeout_ms: u32,
    ) -> Option<CallHandle> {
        if text.len() > TextRequest::MAX_TEXT || !self.calls.has_room() {
            self.stats.not_sent += 1;
            return None;
        }
        let req = TextRequest {
            text: Bytes::from_slice(text),
        };
        let mut buf = [0u8; TextRequest::MAX_SIZE];
        let len = req.encode(&mut buf).unwrap_or(0);
        let spec = CallSpec {
            priority: PRIORITY,
            tries: 1, // a command: never resent
            timeout_ms,
            ..CallSpec::to::<Text>(dest)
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
    pub fn on_response(&mut self, handle: CallHandle, t: &Transfer<'_>) -> Option<TextAnswer> {
        if !self.calls.take(handle) {
            return None;
        }
        self.stats.answered += 1;
        let (result, reply) = match TextResponse::decode(t.payload) {
            Ok(res) => (res.result, res.reply),
            Err(_) => (TextResponse::RESULT_INVALID, Bytes::new()),
        };
        Some(TextAnswer {
            handle,
            result,
            reply,
        })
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

    pub fn stats(&self) -> &SenderStats {
        &self.stats
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::dronecan::fake::FakeTransport;
    use crate::dronecan::frame::priority;

    fn request(text: &[u8]) -> (Header, Vec<u8>) {
        let mut buf = [0u8; TextRequest::MAX_SIZE];
        let n = TextRequest {
            text: Bytes::from_slice(text),
        }
        .encode(&mut buf)
        .unwrap();
        (
            Header::request(priority::MEDIUM, Text::ID, 10, 61),
            buf[..n].to_vec(),
        )
    }

    #[test]
    fn server_answers_with_the_dispatcher_result() {
        let mut link = FakeTransport::default();
        let mut s = TextCommandServer::new();
        assert_eq!(
            TextCommandServer::subscription().data_type_id,
            Text::ID as u16
        );
        let (h, p) = request(b"BD:STOP");
        let t = Transfer {
            header: h,
            transfer_id: 7,
            payload: &p,
        };
        let cmd = s.take(&t).unwrap();
        assert_eq!((cmd.caller, cmd.text.as_slice()), (10, &b"BD:STOP"[..]));
        assert!(s.answer(&mut link, &cmd, TextResponse::RESULT_OK, &[b'x'; 150]));
        let r = &link.responses[0];
        assert_eq!(
            (r.request, r.transfer_id, r.signature),
            (h, 7, Text::SIGNATURE)
        );
        let res = TextResponse::decode(&r.payload).unwrap();
        assert_eq!(res.result, TextResponse::RESULT_OK);
        assert_eq!(res.reply.len(), 100); // cut
        link.refuse = true;
        assert!(!s.answer(&mut link, &cmd, TextResponse::RESULT_BUSY, b""));
        assert_eq!(
            *s.stats(),
            ServerStats {
                commands: 2,
                malformed: 0,
                reply_failed: 1
            }
        );
    }

    #[test]
    fn server_skips_other_transfers_and_counts_malformed() {
        let mut s = TextCommandServer::new();
        let (h, _) = request(b"");
        let long = [b'x'; 121]; // more text than the type holds
        let bad = Transfer {
            header: h,
            transfer_id: 0,
            payload: &long,
        };
        assert!(s.take(&bad).is_none());
        let other = Transfer {
            header: Header::request(priority::MEDIUM, Text::ID + 1, 10, 61),
            transfer_id: 0,
            payload: &[],
        };
        assert!(s.take(&other).is_none());
        assert_eq!(s.stats().malformed, 1);
    }

    fn response(result: u8, reply: &[u8]) -> Vec<u8> {
        let mut buf = [0u8; TextResponse::MAX_SIZE];
        let n = TextResponse {
            result,
            reply: Bytes::from_slice(reply),
        }
        .encode(&mut buf)
        .unwrap();
        buf[..n].to_vec()
    }

    fn transfer(payload: &[u8]) -> Transfer<'_> {
        Transfer {
            header: Header::request(priority::MEDIUM, Text::ID, 61, 10),
            transfer_id: 0,
            payload,
        }
    }

    #[test]
    fn sender_sends_once_and_decodes_the_answer() {
        let mut link = FakeTransport::default();
        let mut s = TextCommandSender::new();
        let h = s.send(&mut link, 61, b":OP01", 300).unwrap();
        let (spec, payload) = &link.calls[0];
        assert_eq!((spec.dest, spec.service_id, spec.tries), (61, Text::ID, 1));
        assert_eq!((spec.priority, spec.timeout_ms), (PRIORITY, 300));
        assert_eq!(
            TextRequest::decode(payload).unwrap().text.as_slice(),
            b":OP01"
        );
        assert_eq!(s.in_flight(), 1);
        let p = response(TextResponse::RESULT_REFUSED, b"stopped");
        assert!(s.on_response(h + 1, &transfer(&p)).is_none()); // not its call
        let a = s.on_response(h, &transfer(&p)).unwrap();
        assert_eq!((a.handle, a.result), (h, TextResponse::RESULT_REFUSED));
        assert_eq!(a.reply.as_slice(), b"stopped");
        assert_eq!(s.in_flight(), 0);
        // A response that doesn't decode is RESULT_INVALID.
        let h = s.send(&mut link, 61, b"x", 300).unwrap();
        let a = s.on_response(h, &transfer(&[])).unwrap();
        assert_eq!((a.result, a.reply.len()), (TextResponse::RESULT_INVALID, 0));
        assert_eq!(s.stats().answered, 2);
    }

    #[test]
    fn sender_counts_timeouts_and_refusals() {
        let mut link = FakeTransport::default();
        let mut s = TextCommandSender::new();
        assert!(s.send(&mut link, 61, &[b'x'; 121], 300).is_none());
        let h = s.send(&mut link, 61, b"x", 300).unwrap();
        assert!(!s.on_ended(h + 1, CallStatus::Timeout));
        assert!(s.on_ended(h, CallStatus::Timeout));
        assert!(!s.on_ended(h, CallStatus::Timeout));
        for _ in 0..TextCommandSender::SLOTS {
            assert!(s.send(&mut link, 61, b"x", 300).is_some());
        }
        assert!(s.send(&mut link, 61, b"x", 300).is_none()); // no slot
        link.refuse = true;
        let mut s2 = TextCommandSender::new();
        assert!(s2.send(&mut link, 61, b"x", 300).is_none());
        assert_eq!(s.stats().timeouts, 1);
        assert_eq!(s.stats().not_sent, 2);
        assert_eq!(s2.stats().not_sent, 1);
    }
}
