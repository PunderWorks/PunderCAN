// Native tests for the generated DroneCAN code (src/dronecan/): the frozen
// PunderWorks IDs and signatures, and each punderworks.power type sent
// through two real libcanard instances, so multi-frame transfers (whose CRC
// is seeded with the signature) are covered too.
#include <string.h>
#include <unity.h>

#include <canard.h>
#include <punderworks.audio.Control.h>
#include <punderworks.audio.Play.h>
#include <punderworks.audio.Status.h>
#include <punderworks.command.Text.h>
#include <punderworks.power.BoardStatus.h>
#include <punderworks.protocol.Safety.h>
#include <punderworks.serial.Configure.h>
#include <punderworks.serial.Credit.h>
#include <punderworks.serial.Data.h>
#include <punderworks.serial.GetPortInfo.h>
#include <punderworks.wireless.LinkStatus.h>
#include <punderworks.power.Command.h>
#include <punderworks.power.Event.h>
#include <punderworks.power.GetBatteryPreset.h>

void setUp() {}
void tearDown() {}

// ---- Two nodes joined by a wire ---------------------------------------------

namespace {

struct Wire;

struct Peer {
  CanardInstance ins;
  alignas(8) uint8_t pool[2048];
  Wire *wire = nullptr;
};

struct Wire {
  Peer a, b;
  // What b last received. libcanard frees a multi-frame transfer's buffers
  // when the callback returns, so it is decoded there, into these.
  bool got = false;
  bool decodeFailed = false;
  CanardRxTransfer last;  // header fields only: its payload is gone
  punderworks_power_Event event;
  punderworks_power_BoardStatus status;
  punderworks_power_CommandRequest commandReq;
  punderworks_power_CommandResponse commandRes;
  punderworks_power_GetBatteryPresetResponse presetRes;
  punderworks_audio_Status audioStatus;
  punderworks_audio_PlayRequest playReq;
  punderworks_audio_ControlRequest controlReq;
  punderworks_protocol_Safety safety;
  punderworks_command_TextRequest textReq;
  punderworks_serial_Data serialData;
  punderworks_serial_Credit credit;
  punderworks_serial_ConfigureRequest configureReq;
  punderworks_wireless_LinkStatus linkStatus;

  // Moves every frame queued on `from` to the other peer.
  void deliver(Peer &from, uint64_t usec) {
    Peer &to = (&from == &a) ? b : a;
    for (const CanardCANFrame *f; (f = canardPeekTxQueue(&from.ins)) != nullptr;) {
      canardHandleRxFrame(&to.ins, f, usec);
      canardPopTxQueue(&from.ins);
    }
  }
};

// Every PunderWorks type, both ways.
bool accept(const CanardInstance *, uint64_t *sig, uint16_t id, CanardTransferType type, uint8_t) {
  if (type == CanardTransferTypeBroadcast) {
    if (id == PUNDERWORKS_POWER_EVENT_ID) { *sig = PUNDERWORKS_POWER_EVENT_SIGNATURE; return true; }
    if (id == PUNDERWORKS_POWER_BOARDSTATUS_ID) { *sig = PUNDERWORKS_POWER_BOARDSTATUS_SIGNATURE; return true; }
    if (id == PUNDERWORKS_AUDIO_STATUS_ID) { *sig = PUNDERWORKS_AUDIO_STATUS_SIGNATURE; return true; }
    if (id == PUNDERWORKS_PROTOCOL_SAFETY_ID) { *sig = PUNDERWORKS_PROTOCOL_SAFETY_SIGNATURE; return true; }
    if (id == PUNDERWORKS_SERIAL_DATA_ID) { *sig = PUNDERWORKS_SERIAL_DATA_SIGNATURE; return true; }
    if (id == PUNDERWORKS_SERIAL_CREDIT_ID) { *sig = PUNDERWORKS_SERIAL_CREDIT_SIGNATURE; return true; }
    if (id == PUNDERWORKS_WIRELESS_LINKSTATUS_ID) { *sig = PUNDERWORKS_WIRELESS_LINKSTATUS_SIGNATURE; return true; }
    return false;
  }
  if (id == PUNDERWORKS_POWER_COMMAND_ID) { *sig = PUNDERWORKS_POWER_COMMAND_SIGNATURE; return true; }
  if (id == PUNDERWORKS_POWER_GETBATTERYPRESET_ID) { *sig = PUNDERWORKS_POWER_GETBATTERYPRESET_SIGNATURE; return true; }
  if (id == PUNDERWORKS_AUDIO_PLAY_ID) { *sig = PUNDERWORKS_AUDIO_PLAY_SIGNATURE; return true; }
  if (id == PUNDERWORKS_AUDIO_CONTROL_ID) { *sig = PUNDERWORKS_AUDIO_CONTROL_SIGNATURE; return true; }
  if (id == PUNDERWORKS_COMMAND_TEXT_ID) { *sig = PUNDERWORKS_COMMAND_TEXT_SIGNATURE; return true; }
  if (id == PUNDERWORKS_SERIAL_CONFIGURE_ID) { *sig = PUNDERWORKS_SERIAL_CONFIGURE_SIGNATURE; return true; }
  return false;
}

Wire *gWire = nullptr;

void onTransfer(CanardInstance *, CanardRxTransfer *t) {
  Wire &w = *gWire;
  w.got = true;
  w.last = *t;
  bool bad = true;
  switch (t->data_type_id) {
  case PUNDERWORKS_POWER_EVENT_ID: bad = punderworks_power_Event_decode(t, &w.event); break;
  case PUNDERWORKS_POWER_BOARDSTATUS_ID: bad = punderworks_power_BoardStatus_decode(t, &w.status); break;
  case PUNDERWORKS_POWER_COMMAND_ID:
    bad = t->transfer_type == CanardTransferTypeRequest ? punderworks_power_CommandRequest_decode(t, &w.commandReq)
                                                        : punderworks_power_CommandResponse_decode(t, &w.commandRes);
    break;
  case PUNDERWORKS_POWER_GETBATTERYPRESET_ID:
    bad = punderworks_power_GetBatteryPresetResponse_decode(t, &w.presetRes);
    break;
  case PUNDERWORKS_AUDIO_STATUS_ID: bad = punderworks_audio_Status_decode(t, &w.audioStatus); break;
  case PUNDERWORKS_AUDIO_PLAY_ID: bad = punderworks_audio_PlayRequest_decode(t, &w.playReq); break;
  case PUNDERWORKS_AUDIO_CONTROL_ID: bad = punderworks_audio_ControlRequest_decode(t, &w.controlReq); break;
  case PUNDERWORKS_PROTOCOL_SAFETY_ID: bad = punderworks_protocol_Safety_decode(t, &w.safety); break;
  case PUNDERWORKS_COMMAND_TEXT_ID: bad = punderworks_command_TextRequest_decode(t, &w.textReq); break;
  case PUNDERWORKS_SERIAL_DATA_ID: bad = punderworks_serial_Data_decode(t, &w.serialData); break;
  case PUNDERWORKS_SERIAL_CREDIT_ID: bad = punderworks_serial_Credit_decode(t, &w.credit); break;
  case PUNDERWORKS_SERIAL_CONFIGURE_ID: bad = punderworks_serial_ConfigureRequest_decode(t, &w.configureReq); break;
  case PUNDERWORKS_WIRELESS_LINKSTATUS_ID: bad = punderworks_wireless_LinkStatus_decode(t, &w.linkStatus); break;
  default: break;
  }
  w.decodeFailed = bad;
}

void init(Wire &w) {
  gWire = &w;
  canardInit(&w.a.ins, w.a.pool, sizeof(w.a.pool), onTransfer, accept, nullptr);
  canardInit(&w.b.ins, w.b.pool, sizeof(w.b.pool), onTransfer, accept, nullptr);
  canardSetLocalNodeID(&w.a.ins, 61);
  canardSetLocalNodeID(&w.b.ins, 10);
}

}  // namespace

// ---- Frozen IDs and signatures (docs/ids.md) --------------------------------

static void test_frozen_ids_and_signatures() {
  TEST_ASSERT_EQUAL_UINT16(20600, PUNDERWORKS_POWER_EVENT_ID);
  TEST_ASSERT_EQUAL_UINT16(20601, PUNDERWORKS_POWER_BOARDSTATUS_ID);
  TEST_ASSERT_EQUAL_UINT16(220, PUNDERWORKS_POWER_COMMAND_ID);
  TEST_ASSERT_EQUAL_UINT16(221, PUNDERWORKS_POWER_GETBATTERYPRESET_ID);
  TEST_ASSERT_EQUAL_HEX64(0x50A52C45A5503BD1ull, PUNDERWORKS_POWER_EVENT_SIGNATURE);
  TEST_ASSERT_EQUAL_HEX64(0x1B0A60DB071677B7ull, PUNDERWORKS_POWER_BOARDSTATUS_SIGNATURE);
  TEST_ASSERT_EQUAL_HEX64(0x53372AA63BFFA665ull, PUNDERWORKS_POWER_COMMAND_SIGNATURE);
  TEST_ASSERT_EQUAL_HEX64(0xEED447E0DF4DCAB3ull, PUNDERWORKS_POWER_GETBATTERYPRESET_SIGNATURE);
}

// ---- Round trips -------------------------------------------------------------

static void test_event_round_trip() {
  Wire w;
  init(w);
  punderworks_power_Event msg;
  msg.circuit_id = 2;
  msg.event = 7;
  msg.argument = 0xBEEF;
  uint8_t buf[PUNDERWORKS_POWER_EVENT_MAX_SIZE];
  uint32_t len = punderworks_power_Event_encode(&msg, buf);
  uint8_t tid = 0;
  TEST_ASSERT_TRUE(canardBroadcast(&w.a.ins, PUNDERWORKS_POWER_EVENT_SIGNATURE, PUNDERWORKS_POWER_EVENT_ID, &tid,
                                   CANARD_TRANSFER_PRIORITY_HIGH, buf, (uint16_t)len) > 0);
  w.deliver(w.a, 1000);
  TEST_ASSERT_TRUE(w.got);
  TEST_ASSERT_EQUAL_UINT16(PUNDERWORKS_POWER_EVENT_ID, w.last.data_type_id);
  TEST_ASSERT_EQUAL_UINT8(61, w.last.source_node_id);
  TEST_ASSERT_FALSE(w.decodeFailed);
  const punderworks_power_Event &out = w.event;
  TEST_ASSERT_EQUAL_UINT8(2, out.circuit_id);
  TEST_ASSERT_EQUAL_UINT8(7, out.event);
  TEST_ASSERT_EQUAL_UINT16(0xBEEF, out.argument);
}

static void test_board_status_round_trip() {
  Wire w;
  init(w);
  punderworks_power_BoardStatus msg;
  msg.circuit_id = 1;
  msg.status_flags = 0x0123;
  msg.preset_id = 4;
  msg.board_temp_c = -12;
  msg.vbat_adc = 24.5f;  // exact in float16
  uint8_t buf[PUNDERWORKS_POWER_BOARDSTATUS_MAX_SIZE];
  uint32_t len = punderworks_power_BoardStatus_encode(&msg, buf);
  uint8_t tid = 0;
  canardBroadcast(&w.a.ins, PUNDERWORKS_POWER_BOARDSTATUS_SIGNATURE, PUNDERWORKS_POWER_BOARDSTATUS_ID, &tid,
                  CANARD_TRANSFER_PRIORITY_LOW, buf, (uint16_t)len);
  w.deliver(w.a, 1000);
  TEST_ASSERT_TRUE(w.got);
  TEST_ASSERT_FALSE(w.decodeFailed);
  const punderworks_power_BoardStatus &out = w.status;
  TEST_ASSERT_EQUAL_UINT8(1, out.circuit_id);
  TEST_ASSERT_EQUAL_HEX16(0x0123, out.status_flags);
  TEST_ASSERT_EQUAL_UINT8(4, out.preset_id);
  TEST_ASSERT_EQUAL_INT8(-12, out.board_temp_c);
  TEST_ASSERT_EQUAL_FLOAT(24.5f, out.vbat_adc);
}

static void test_command_request_and_response() {
  Wire w;
  init(w);
  punderworks_power_CommandRequest req;
  req.command = PUNDERWORKS_POWER_COMMAND_REQUEST_RESTORE;
  uint8_t buf[PUNDERWORKS_POWER_COMMAND_REQUEST_MAX_SIZE];
  uint32_t len = punderworks_power_CommandRequest_encode(&req, buf);
  uint8_t tid = 5;
  canardRequestOrRespond(&w.b.ins, 61, PUNDERWORKS_POWER_COMMAND_SIGNATURE, PUNDERWORKS_POWER_COMMAND_ID, &tid,
                         CANARD_TRANSFER_PRIORITY_MEDIUM, CanardRequest, buf, (uint16_t)len);
  w.deliver(w.b, 1000);
  TEST_ASSERT_TRUE(w.got);
  TEST_ASSERT_EQUAL_UINT8(CanardTransferTypeRequest, w.last.transfer_type);
  TEST_ASSERT_EQUAL_UINT8(5, w.last.transfer_id);
  TEST_ASSERT_FALSE(w.decodeFailed);
  const punderworks_power_CommandRequest &gotReq = w.commandReq;
  TEST_ASSERT_EQUAL_UINT8(PUNDERWORKS_POWER_COMMAND_REQUEST_RESTORE, gotReq.command);

  w.got = false;
  punderworks_power_CommandResponse res;
  res.result = PUNDERWORKS_POWER_COMMAND_RESPONSE_RESULT_PENDING_REGEN;
  res.status_flags = 0x8001;
  uint8_t rbuf[PUNDERWORKS_POWER_COMMAND_RESPONSE_MAX_SIZE];
  len = punderworks_power_CommandResponse_encode(&res, rbuf);
  uint8_t rtid = w.last.transfer_id;
  canardRequestOrRespond(&w.a.ins, 10, PUNDERWORKS_POWER_COMMAND_SIGNATURE, PUNDERWORKS_POWER_COMMAND_ID, &rtid,
                         w.last.priority, CanardResponse, rbuf, (uint16_t)len);
  w.deliver(w.a, 2000);
  TEST_ASSERT_TRUE(w.got);
  TEST_ASSERT_EQUAL_UINT8(CanardTransferTypeResponse, w.last.transfer_type);
  TEST_ASSERT_EQUAL_UINT8(5, w.last.transfer_id);
  TEST_ASSERT_FALSE(w.decodeFailed);
  const punderworks_power_CommandResponse &gotRes = w.commandRes;
  TEST_ASSERT_EQUAL_UINT8(PUNDERWORKS_POWER_COMMAND_RESPONSE_RESULT_PENDING_REGEN, gotRes.result);
  TEST_ASSERT_EQUAL_HEX16(0x8001, gotRes.status_flags);
}

// The longest PunderWorks transfer: up to 6 frames.
static void test_battery_preset_multi_frame_response() {
  Wire w;
  init(w);
  punderworks_power_GetBatteryPresetResponse res;
  memset(&res, 0, sizeof(res));
  res.index = 3;
  res.count = 9;
  res.preset_id = 12;
  res.chemistry = PUNDERWORKS_POWER_GETBATTERYPRESET_RESPONSE_CHEM_LIFEPO4;
  res.cells = 8;
  res.full_v = 29.0f;
  res.empty_v = 20.0f;
  const char *name = "LiFePO4 8S 24V tool pack 31ch";  // 30 chars, under the 31 limit
  res.name.len = (uint8_t)strlen(name);
  memcpy(res.name.data, name, res.name.len);
  uint8_t buf[PUNDERWORKS_POWER_GETBATTERYPRESET_RESPONSE_MAX_SIZE];
  uint32_t len = punderworks_power_GetBatteryPresetResponse_encode(&res, buf);
  TEST_ASSERT_TRUE(len > 7);  // more than one frame
  uint8_t tid = 9;
  int16_t frames = canardRequestOrRespond(&w.a.ins, 10, PUNDERWORKS_POWER_GETBATTERYPRESET_SIGNATURE,
                                          PUNDERWORKS_POWER_GETBATTERYPRESET_ID, &tid, CANARD_TRANSFER_PRIORITY_MEDIUM,
                                          CanardResponse, buf, (uint16_t)len);
  TEST_ASSERT_TRUE(frames > 1);
  w.deliver(w.a, 1000);
  TEST_ASSERT_TRUE(w.got);
  TEST_ASSERT_FALSE(w.decodeFailed);
  const punderworks_power_GetBatteryPresetResponse &out = w.presetRes;
  TEST_ASSERT_EQUAL_UINT8(3, out.index);
  TEST_ASSERT_EQUAL_UINT8(9, out.count);
  TEST_ASSERT_EQUAL_UINT8(12, out.preset_id);
  TEST_ASSERT_EQUAL_UINT8(PUNDERWORKS_POWER_GETBATTERYPRESET_RESPONSE_CHEM_LIFEPO4, out.chemistry);
  TEST_ASSERT_EQUAL_UINT8(8, out.cells);
  TEST_ASSERT_EQUAL_FLOAT(29.0f, out.full_v);
  TEST_ASSERT_EQUAL_FLOAT(20.0f, out.empty_v);
  TEST_ASSERT_EQUAL_UINT8(strlen(name), out.name.len);
  TEST_ASSERT_EQUAL_MEMORY(name, out.name.data, out.name.len);
}

// A receiver with a different signature drops multi-frame transfers: the CRC
// doesn't match. This is why shipped signatures are frozen.
static bool acceptWrongSig(const CanardInstance *, uint64_t *sig, uint16_t id, CanardTransferType, uint8_t) {
  if (id != PUNDERWORKS_POWER_GETBATTERYPRESET_ID) return false;
  *sig = PUNDERWORKS_POWER_GETBATTERYPRESET_SIGNATURE ^ 1;
  return true;
}

static size_t queued(Peer &p) {
  size_t n = 0;
  for (CanardTxQueueItem *i = p.ins.tx_queue; i; i = i->next) n++;
  return n;
}

static void test_audio_ids() {
  TEST_ASSERT_EQUAL_UINT16(238, PUNDERWORKS_AUDIO_PLAY_ID);
  TEST_ASSERT_EQUAL_UINT16(239, PUNDERWORKS_AUDIO_CONTROL_ID);
  TEST_ASSERT_EQUAL_UINT16(20720, PUNDERWORKS_AUDIO_STATUS_ID);
}

// audio.Status is broadcast at 1 Hz and on every change: it must stay a
// single frame (7 bytes).
static void test_audio_status_is_one_frame() {
  TEST_ASSERT_EQUAL(7, PUNDERWORKS_AUDIO_STATUS_MAX_SIZE);
  Wire w;
  init(w);
  punderworks_audio_Status msg;
  msg.state = PUNDERWORKS_AUDIO_STATUS_STATE_PLAYING;
  msg.muted = true;
  msg.finished_reason = PUNDERWORKS_AUDIO_STATUS_REASON_ERROR;
  msg.volume = 100;
  msg.queued = 3;
  msg.playing_node = 20;
  msg.playing_token = 0xA5;
  msg.finished_node = 61;
  msg.finished_token = 0x5A;
  uint8_t buf[PUNDERWORKS_AUDIO_STATUS_MAX_SIZE];
  uint32_t len = punderworks_audio_Status_encode(&msg, buf);
  TEST_ASSERT_EQUAL_UINT32(7, len);
  uint8_t tid = 0;
  canardBroadcast(&w.a.ins, PUNDERWORKS_AUDIO_STATUS_SIGNATURE, PUNDERWORKS_AUDIO_STATUS_ID, &tid,
                  CANARD_TRANSFER_PRIORITY_MEDIUM, buf, (uint16_t)len);
  TEST_ASSERT_EQUAL(1, queued(w.a));
  w.deliver(w.a, 1000);
  TEST_ASSERT_TRUE(w.got);
  TEST_ASSERT_FALSE(w.decodeFailed);
  const punderworks_audio_Status &o = w.audioStatus;
  TEST_ASSERT_EQUAL_UINT8(PUNDERWORKS_AUDIO_STATUS_STATE_PLAYING, o.state);
  TEST_ASSERT_TRUE(o.muted);
  TEST_ASSERT_EQUAL_UINT8(PUNDERWORKS_AUDIO_STATUS_REASON_ERROR, o.finished_reason);
  TEST_ASSERT_EQUAL_UINT8(100, o.volume);
  TEST_ASSERT_EQUAL_UINT8(3, o.queued);
  TEST_ASSERT_EQUAL_UINT8(20, o.playing_node);
  TEST_ASSERT_EQUAL_UINT8(0xA5, o.playing_token);
  TEST_ASSERT_EQUAL_UINT8(61, o.finished_node);
  TEST_ASSERT_EQUAL_UINT8(0x5A, o.finished_token);
}

static void test_audio_play_request_carries_a_long_name() {
  Wire w;
  init(w);
  const char *name = "scream/a-long-file-name-for-the-sd-card-test.mp3";  // 48 bytes
  TEST_ASSERT_EQUAL(48, strlen(name));
  punderworks_audio_PlayRequest req;
  req.flags = PUNDERWORKS_AUDIO_PLAY_REQUEST_FLAG_QUEUE;
  req.token = 9;
  req.name.len = (uint8_t)strlen(name);
  memcpy(req.name.data, name, req.name.len);
  uint8_t buf[PUNDERWORKS_AUDIO_PLAY_REQUEST_MAX_SIZE];
  uint32_t len = punderworks_audio_PlayRequest_encode(&req, buf);
  uint8_t tid = 0;
  canardRequestOrRespond(&w.a.ins, 10, PUNDERWORKS_AUDIO_PLAY_SIGNATURE, PUNDERWORKS_AUDIO_PLAY_ID, &tid,
                         CANARD_TRANSFER_PRIORITY_MEDIUM, CanardRequest, buf, (uint16_t)len);
  w.deliver(w.a, 1000);
  TEST_ASSERT_TRUE(w.got);
  TEST_ASSERT_FALSE(w.decodeFailed);
  TEST_ASSERT_EQUAL_UINT8(PUNDERWORKS_AUDIO_PLAY_REQUEST_FLAG_QUEUE, w.playReq.flags);
  TEST_ASSERT_EQUAL_UINT8(9, w.playReq.token);
  TEST_ASSERT_EQUAL_UINT8(48, w.playReq.name.len);
  TEST_ASSERT_EQUAL_MEMORY(name, w.playReq.name.data, 48);
}

static void test_audio_control_request() {
  Wire w;
  init(w);
  punderworks_audio_ControlRequest req;
  req.op = PUNDERWORKS_AUDIO_CONTROL_REQUEST_OP_SET_VOLUME;
  req.value = 42;
  uint8_t buf[PUNDERWORKS_AUDIO_CONTROL_REQUEST_MAX_SIZE];
  uint32_t len = punderworks_audio_ControlRequest_encode(&req, buf);
  uint8_t tid = 0;
  canardRequestOrRespond(&w.a.ins, 10, PUNDERWORKS_AUDIO_CONTROL_SIGNATURE, PUNDERWORKS_AUDIO_CONTROL_ID, &tid,
                         CANARD_TRANSFER_PRIORITY_MEDIUM, CanardRequest, buf, (uint16_t)len);
  w.deliver(w.a, 1000);
  TEST_ASSERT_FALSE(w.decodeFailed);
  TEST_ASSERT_EQUAL_UINT8(PUNDERWORKS_AUDIO_CONTROL_REQUEST_OP_SET_VOLUME, w.controlReq.op);
  TEST_ASSERT_EQUAL_UINT8(42, w.controlReq.value);
}

static void test_protocol_command_serial_ids() {
  TEST_ASSERT_EQUAL_UINT16(20620, PUNDERWORKS_PROTOCOL_SAFETY_ID);
  TEST_ASSERT_EQUAL_UINT16(232, PUNDERWORKS_COMMAND_TEXT_ID);
  TEST_ASSERT_EQUAL_UINT16(20640, PUNDERWORKS_SERIAL_DATA_ID);
  TEST_ASSERT_EQUAL_UINT16(20641, PUNDERWORKS_SERIAL_CREDIT_ID);
  TEST_ASSERT_EQUAL_UINT16(228, PUNDERWORKS_SERIAL_CONFIGURE_ID);
  TEST_ASSERT_EQUAL_UINT16(229, PUNDERWORKS_SERIAL_GETPORTINFO_ID);
}

// Bridges store profile numbers in their settings, and Amidala reads them:
// a value never changes meaning.
static void test_port_info_profiles_are_frozen() {
  TEST_ASSERT_EQUAL_UINT8(0, PUNDERWORKS_SERIAL_GETPORTINFO_RESPONSE_PROFILE_CUSTOM);
  TEST_ASSERT_EQUAL_UINT8(1, PUNDERWORKS_SERIAL_GETPORTINFO_RESPONSE_PROFILE_ASTROPIXELS);
  TEST_ASSERT_EQUAL_UINT8(2, PUNDERWORKS_SERIAL_GETPORTINFO_RESPONSE_PROFILE_PSI_PRO);
  TEST_ASSERT_EQUAL_UINT8(3, PUNDERWORKS_SERIAL_GETPORTINFO_RESPONSE_PROFILE_MAESTRO);
  TEST_ASSERT_EQUAL_UINT8(4, PUNDERWORKS_SERIAL_GETPORTINFO_RESPONSE_PROFILE_HCR);
  // The label is the tail array: no length byte. 6 frames at most.
  TEST_ASSERT_EQUAL(41, PUNDERWORKS_SERIAL_GETPORTINFO_RESPONSE_MAX_SIZE);
}

// Safety goes out 10 times a second: it must stay one frame.
static void test_safety_is_one_frame() {
  TEST_ASSERT_EQUAL(4, PUNDERWORKS_PROTOCOL_SAFETY_MAX_SIZE);
  Wire w;
  init(w);
  punderworks_protocol_Safety msg;
  msg.stopped = PUNDERWORKS_PROTOCOL_SAFETY_GROUP_DRIVE | PUNDERWORKS_PROTOCOL_SAFETY_GROUP_BODY;
  msg.reason = PUNDERWORKS_PROTOCOL_SAFETY_REASON_REMOTE_LOST;
  msg.timeout_ms = 500;
  uint8_t buf[PUNDERWORKS_PROTOCOL_SAFETY_MAX_SIZE];
  uint32_t len = punderworks_protocol_Safety_encode(&msg, buf);
  uint8_t tid = 0;
  canardBroadcast(&w.a.ins, PUNDERWORKS_PROTOCOL_SAFETY_SIGNATURE, PUNDERWORKS_PROTOCOL_SAFETY_ID, &tid,
                  CANARD_TRANSFER_PRIORITY_HIGHEST, buf, (uint16_t)len);
  TEST_ASSERT_EQUAL(1, queued(w.a));
  w.deliver(w.a, 1000);
  TEST_ASSERT_FALSE(w.decodeFailed);
  TEST_ASSERT_EQUAL_UINT8(5, w.safety.stopped);
  TEST_ASSERT_EQUAL_UINT8(PUNDERWORKS_PROTOCOL_SAFETY_REASON_REMOTE_LOST, w.safety.reason);
  TEST_ASSERT_EQUAL_UINT16(500, w.safety.timeout_ms);
  TEST_ASSERT_EQUAL_UINT8(0, w.last.priority);
}

static void test_text_command_request() {
  Wire w;
  init(w);
  const char *cmd = "BD:TOPARMPCT50";
  punderworks_command_TextRequest req;
  req.text.len = (uint8_t)strlen(cmd);
  memcpy(req.text.data, cmd, req.text.len);
  uint8_t buf[PUNDERWORKS_COMMAND_TEXT_REQUEST_MAX_SIZE];
  uint32_t len = punderworks_command_TextRequest_encode(&req, buf);
  TEST_ASSERT_EQUAL_UINT32(14, len);  // tail array: no length byte
  uint8_t tid = 0;
  canardRequestOrRespond(&w.a.ins, 10, PUNDERWORKS_COMMAND_TEXT_SIGNATURE, PUNDERWORKS_COMMAND_TEXT_ID, &tid,
                         CANARD_TRANSFER_PRIORITY_MEDIUM, CanardRequest, buf, (uint16_t)len);
  TEST_ASSERT_EQUAL(3, queued(w.a));  // 14 bytes + CRC in 3 frames, as the design says
  w.deliver(w.a, 1000);
  TEST_ASSERT_FALSE(w.decodeFailed);
  TEST_ASSERT_EQUAL_UINT8(14, w.textReq.text.len);
  TEST_ASSERT_EQUAL_MEMORY(cmd, w.textReq.text.data, 14);
}

static void test_serial_data_credit_and_configure() {
  Wire w;
  init(w);
  punderworks_serial_Data d;
  d.peer = 10;
  d.port = 0;
  d.seq = 255;
  d.data.len = 64;
  for (int i = 0; i < 64; i++) d.data.data[i] = (uint8_t)(i ^ 0x5A);
  uint8_t buf[PUNDERWORKS_SERIAL_DATA_MAX_SIZE];
  uint32_t len = punderworks_serial_Data_encode(&d, buf);
  uint8_t tid = 0;
  canardBroadcast(&w.a.ins, PUNDERWORKS_SERIAL_DATA_SIGNATURE, PUNDERWORKS_SERIAL_DATA_ID, &tid,
                  CANARD_TRANSFER_PRIORITY_MEDIUM, buf, (uint16_t)len);
  w.deliver(w.a, 1000);
  TEST_ASSERT_FALSE(w.decodeFailed);
  TEST_ASSERT_EQUAL_UINT8(255, w.serialData.seq);
  TEST_ASSERT_EQUAL_UINT8(64, w.serialData.data.len);
  TEST_ASSERT_EQUAL_MEMORY(d.data.data, w.serialData.data.data, 64);

  punderworks_serial_Credit c;
  c.peer = 10;
  c.port = 1;
  c.next_seq = 7;
  c.window = 1024;
  uint8_t cbuf[PUNDERWORKS_SERIAL_CREDIT_MAX_SIZE];
  len = punderworks_serial_Credit_encode(&c, cbuf);
  canardBroadcast(&w.a.ins, PUNDERWORKS_SERIAL_CREDIT_SIGNATURE, PUNDERWORKS_SERIAL_CREDIT_ID, &tid,
                  CANARD_TRANSFER_PRIORITY_MEDIUM, cbuf, (uint16_t)len);
  TEST_ASSERT_EQUAL(1, queued(w.a));
  w.deliver(w.a, 2000);
  TEST_ASSERT_FALSE(w.decodeFailed);
  TEST_ASSERT_EQUAL_UINT8(7, w.credit.next_seq);
  TEST_ASSERT_EQUAL_UINT16(1024, w.credit.window);

  punderworks_serial_ConfigureRequest cfg;
  cfg.port = 0;
  cfg.baud = 115200;
  cfg.format = PUNDERWORKS_SERIAL_CONFIGURE_REQUEST_FORMAT_8E1;
  uint8_t qbuf[PUNDERWORKS_SERIAL_CONFIGURE_REQUEST_MAX_SIZE];
  len = punderworks_serial_ConfigureRequest_encode(&cfg, qbuf);
  canardRequestOrRespond(&w.a.ins, 10, PUNDERWORKS_SERIAL_CONFIGURE_SIGNATURE, PUNDERWORKS_SERIAL_CONFIGURE_ID,
                         &tid, CANARD_TRANSFER_PRIORITY_LOW, CanardRequest, qbuf, (uint16_t)len);
  w.deliver(w.a, 3000);
  TEST_ASSERT_FALSE(w.decodeFailed);
  TEST_ASSERT_EQUAL_UINT32(115200, w.configureReq.baud);
  TEST_ASSERT_EQUAL_UINT8(PUNDERWORKS_SERIAL_CONFIGURE_REQUEST_FORMAT_8E1, w.configureReq.format);
}

static void test_signature_mismatch_drops_multi_frame() {
  Wire w;
  init(w);
  canardInit(&w.b.ins, w.b.pool, sizeof(w.b.pool), onTransfer, acceptWrongSig, nullptr);
  canardSetLocalNodeID(&w.b.ins, 10);
  punderworks_power_GetBatteryPresetResponse res;
  memset(&res, 0, sizeof(res));
  res.name.len = 20;
  uint8_t buf[PUNDERWORKS_POWER_GETBATTERYPRESET_RESPONSE_MAX_SIZE];
  uint32_t len = punderworks_power_GetBatteryPresetResponse_encode(&res, buf);
  uint8_t tid = 0;
  canardRequestOrRespond(&w.a.ins, 10, PUNDERWORKS_POWER_GETBATTERYPRESET_SIGNATURE,
                         PUNDERWORKS_POWER_GETBATTERYPRESET_ID, &tid, CANARD_TRANSFER_PRIORITY_MEDIUM, CanardResponse,
                         buf, (uint16_t)len);
  w.deliver(w.a, 1000);
  TEST_ASSERT_FALSE(w.got);
}

// LinkStatus at its 6-peer cap: the peers are the tail array (no length
// prefix), so 19 + 6 * 17 = 121 bytes on the wire, 18 frames. The generated
// MAX_SIZE (122) counts the prefix a nested copy would have.
static void test_wireless_link_status_full() {
  TEST_ASSERT_EQUAL_UINT16(20700, PUNDERWORKS_WIRELESS_LINKSTATUS_ID);
  TEST_ASSERT_EQUAL_HEX64(0x93741448FD1375F5ull, PUNDERWORKS_WIRELESS_LINKSTATUS_SIGNATURE);
  // WirelessCAN's HELLO role byte uses the same numbers.
  TEST_ASSERT_EQUAL_UINT8(0, PUNDERWORKS_WIRELESS_PEER_ROLE_GATEWAY);
  TEST_ASSERT_EQUAL_UINT8(1, PUNDERWORKS_WIRELESS_PEER_ROLE_AIR_NODE);
  TEST_ASSERT_EQUAL_UINT8(2, PUNDERWORKS_WIRELESS_PEER_ROLE_MONITOR);
  TEST_ASSERT_EQUAL(17, PUNDERWORKS_WIRELESS_PEER_MAX_SIZE);
  TEST_ASSERT_EQUAL(122, PUNDERWORKS_WIRELESS_LINKSTATUS_MAX_SIZE);

  Wire w;
  init(w);
  punderworks_wireless_LinkStatus msg;
  memset(&msg, 0, sizeof(msg));
  msg.frames_to_air = 0xDEADBEEF;
  msg.frames_from_air = 12345;
  msg.wire_tx_dropped = 3;
  msg.air_tx_failed = 4;
  msg.loop_suspect = 0xFFFF;
  msg.channel = 11;
  msg.peers.len = 6;
  for (uint8_t i = 0; i < 6; i++) {
    punderworks_wireless_Peer &p = msg.peers.data[i];
    p.node_id = (uint8_t)(40 + i);
    p.role = (uint8_t)(i % 3);
    p.rssi_dbm = (int8_t)(-40 - i * 10);
    p.last_heard_ms = i == 5 ? 65535 : (uint16_t)(i * 100);
    p.packets_rx = 1000u * i;
    p.packets_lost = i;
    p.packets_duplicate = 0x80000000u + i;
  }
  uint8_t buf[PUNDERWORKS_WIRELESS_LINKSTATUS_MAX_SIZE];
  uint32_t len = punderworks_wireless_LinkStatus_encode(&msg, buf);
  TEST_ASSERT_EQUAL_UINT32(121, len);
  uint8_t tid = 0;
  canardBroadcast(&w.a.ins, PUNDERWORKS_WIRELESS_LINKSTATUS_SIGNATURE, PUNDERWORKS_WIRELESS_LINKSTATUS_ID, &tid,
                  CANARD_TRANSFER_PRIORITY_LOW, buf, (uint16_t)len);
  TEST_ASSERT_EQUAL(18, queued(w.a));
  w.deliver(w.a, 1000);
  TEST_ASSERT_TRUE(w.got);
  TEST_ASSERT_FALSE(w.decodeFailed);
  const punderworks_wireless_LinkStatus &got = w.linkStatus;
  TEST_ASSERT_EQUAL_HEX32(0xDEADBEEF, got.frames_to_air);
  TEST_ASSERT_EQUAL_UINT16(0xFFFF, got.loop_suspect);
  TEST_ASSERT_EQUAL_UINT8(11, got.channel);
  TEST_ASSERT_EQUAL_UINT8(6, got.peers.len);
  TEST_ASSERT_EQUAL_INT8(-90, got.peers.data[5].rssi_dbm);
  TEST_ASSERT_EQUAL_UINT16(65535, got.peers.data[5].last_heard_ms);
  TEST_ASSERT_EQUAL_UINT8(45, got.peers.data[5].node_id);
  TEST_ASSERT_EQUAL_UINT8(2, got.peers.data[5].role);
  TEST_ASSERT_EQUAL_HEX32(0x80000005u, got.peers.data[5].packets_duplicate);

  // No peers: the 19-byte fixed part, 3 frames.
  msg.peers.len = 0;
  TEST_ASSERT_EQUAL_UINT32(19, punderworks_wireless_LinkStatus_encode(&msg, buf));
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_frozen_ids_and_signatures);
  RUN_TEST(test_event_round_trip);
  RUN_TEST(test_board_status_round_trip);
  RUN_TEST(test_command_request_and_response);
  RUN_TEST(test_battery_preset_multi_frame_response);
  RUN_TEST(test_signature_mismatch_drops_multi_frame);
  RUN_TEST(test_audio_ids);
  RUN_TEST(test_audio_status_is_one_frame);
  RUN_TEST(test_audio_play_request_carries_a_long_name);
  RUN_TEST(test_audio_control_request);
  RUN_TEST(test_protocol_command_serial_ids);
  RUN_TEST(test_safety_is_one_frame);
  RUN_TEST(test_text_command_request);
  RUN_TEST(test_serial_data_credit_and_configure);
  RUN_TEST(test_port_info_profiles_are_frozen);
  RUN_TEST(test_wireless_link_status_full);
  return UNITY_END();
}
