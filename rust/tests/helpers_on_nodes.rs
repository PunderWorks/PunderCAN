//! The service helpers between two real nodes, through `Node::on_bus`.

use pundercan::dronecan::capi_exchange::{CapiExchangeClient, CapiExchangeServer};
use pundercan::dronecan::frame::Frame;
use pundercan::dronecan::node_core::{CanBus, Event, LISTEN_MS, Node, Received};
use pundercan::dronecan::safety::{SafetyMonitor, SafetyPublisher};
use pundercan::dronecan::text_command::{TextCommandSender, TextCommandServer};
use pundercan::dronecan::types::punderworks::command::TextResponse;
use pundercan::dronecan::types::punderworks::protocol::Safety;

#[derive(Default)]
struct Wire(Vec<Frame>);

impl CanBus for Wire {
    fn send(&mut self, frame: &Frame) -> bool {
        self.0.push(*frame);
        true
    }
}

#[test]
fn text_capi_and_safety_between_two_nodes() {
    let mut amidala = Node::<8>::new();
    let mut board = Node::<8>::new();
    let (mut wa, mut wb) = (Wire::default(), Wire::default());
    assert!(board.subscribe(TextCommandServer::subscription()));
    assert!(board.subscribe(CapiExchangeServer::subscription()));
    assert!(board.subscribe(SafetyMonitor::subscription()));
    amidala.start(10, 0);
    board.start(61, 0);
    amidala.tick(LISTEN_MS, &mut wa);
    board.tick(LISTEN_MS, &mut wb);
    let now = LISTEN_MS;

    let mut sender = TextCommandSender::new();
    let mut client = CapiExchangeClient::new();
    let mut publisher = SafetyPublisher::new();
    let mut text_server = TextCommandServer::new();
    let mut capi_server = CapiExchangeServer::new();
    let mut monitor = SafetyMonitor::new(10, Safety::GROUP_DRIVE);

    let text = sender
        .send(&mut amidala.on_bus(&mut wa), 61, b"BD:STOP", 300)
        .unwrap();
    let line = client
        .send(&mut amidala.on_bus(&mut wa), 61, b"$CAPI,list*00", 0, 300)
        .unwrap();
    publisher.set(&mut amidala.on_bus(&mut wa), 0, Safety::REASON_NONE);

    // The board: take each request, then answer it once the transfer is no longer borrowed.
    let mut commands = Vec::new();
    let mut lines = Vec::new();
    let mut changes = Vec::new();
    for f in std::mem::take(&mut wa.0) {
        match board.on_frame(&f, now, &mut wb) {
            Some(Received::Transfer(t)) => {
                commands.extend(text_server.take(&t));
                lines.extend(capi_server.take(&t));
                changes.extend(monitor.on_transfer(&t, now));
            }
            Some(Received::Response { .. }) | None => {}
        }
    }
    assert_eq!(changes.len(), 1);
    assert!(monitor.allowed(Safety::GROUP_DRIVE, now));
    for c in &commands {
        assert_eq!(c.text.as_slice(), b"BD:STOP");
        assert!(text_server.answer(
            &mut board.on_bus(&mut wb),
            c,
            TextResponse::RESULT_OK,
            b"ok"
        ));
    }
    for r in &lines {
        assert!(capi_server.answer(&mut board.on_bus(&mut wb), r, b"line 0", true));
    }

    // Amidala: hand the responses to the helpers.
    let mut text_answer = None;
    let mut capi_answer = None;
    for f in std::mem::take(&mut wb.0) {
        if let Some(Received::Response { handle, transfer }) = amidala.on_frame(&f, now, &mut wa) {
            text_answer = text_answer.or(sender.on_response(handle, &transfer));
            capi_answer = capi_answer.or(client.on_response(handle, &transfer));
        }
    }
    let a = text_answer.unwrap();
    assert_eq!(
        (a.handle, a.result, a.reply.as_slice()),
        (text, TextResponse::RESULT_OK, &b"ok"[..])
    );
    let c = capi_answer.unwrap();
    assert_eq!(
        (c.handle, c.line.as_slice(), c.more),
        (line, &b"line 0"[..], true)
    );

    // A command nobody answers ends as a timeout event the sender takes.
    let lost = sender
        .send(&mut amidala.on_bus(&mut wa), 99, b"x", 100)
        .unwrap();
    amidala.tick(now + 200, &mut wa);
    let mut timed_out = false;
    while let Some(e) = amidala.next_event() {
        if let Event::CallEnded { handle, status } = e {
            timed_out |= sender.on_ended(handle, status) && handle == lost;
        }
    }
    assert!(timed_out);
    assert_eq!(sender.in_flight(), 0);
}
