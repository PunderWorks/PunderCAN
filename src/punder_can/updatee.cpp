// updatee.cpp -- see updatee.h.
#include "punder_can/updatee.h"

#include <string.h>

#include <uavcan.protocol.NodeStatus.h>
#include <uavcan.protocol.file.BeginFirmwareUpdate.h>
#include <uavcan.protocol.file.GetInfo.h>
#include <uavcan.protocol.file.Read.h>

#include "punder_can/node.h"

namespace punder_can {

bool Updatee::attach(Node &node, FirmwareSink &sink) {
  fNode = &node;
  fSink = &sink;
  Subscription s;
  s.type = CanardTransferTypeRequest;
  s.dataTypeId = UAVCAN_PROTOCOL_FILE_BEGINFIRMWAREUPDATE_ID;
  s.signature = UAVCAN_PROTOCOL_FILE_BEGINFIRMWAREUPDATE_SIGNATURE;
  s.handler = onBegin;
  s.ctx = this;
  return node.subscribe(s);
}

// ---- BeginFirmwareUpdate -------------------------------------------------------

void Updatee::respondBegin(const CanardRxTransfer &t, uint8_t error, const char *message) {
  uavcan_protocol_file_BeginFirmwareUpdateResponse res;
  res.error = error;
  size_t n = message ? strlen(message) : 0;
  if (n > sizeof(res.optional_error_message.data)) n = sizeof(res.optional_error_message.data);
  res.optional_error_message.len = (uint8_t)n;
  if (n) memcpy(res.optional_error_message.data, message, n);
  uint8_t buf[UAVCAN_PROTOCOL_FILE_BEGINFIRMWAREUPDATE_RESPONSE_MAX_SIZE];
  uint32_t len = uavcan_protocol_file_BeginFirmwareUpdateResponse_encode(&res, buf);
  fNode->respond(t, UAVCAN_PROTOCOL_FILE_BEGINFIRMWAREUPDATE_SIGNATURE, buf, (uint16_t)len);
}

void Updatee::onBegin(void *ctx, Node &, const CanardRxTransfer &t) {
  Updatee &u = *static_cast<Updatee *>(ctx);
  uavcan_protocol_file_BeginFirmwareUpdateRequest req;
  if (uavcan_protocol_file_BeginFirmwareUpdateRequest_decode(&t, &req)) return;  // malformed: no answer
  if (const char *why = u.fSink->unusableReason()) {
    u.respondBegin(t, UAVCAN_PROTOCOL_FILE_BEGINFIRMWAREUPDATE_RESPONSE_ERROR_INVALID_MODE, why);
    return;
  }
  if (u.fState != State::kIdle) {
    u.respondBegin(t, UAVCAN_PROTOCOL_FILE_BEGINFIRMWAREUPDATE_RESPONSE_ERROR_IN_PROGRESS, nullptr);
    return;
  }
  if (u.fBusy) {
    if (const char *why = u.fBusy(u.fBusyCtx)) {
      u.respondBegin(t, UAVCAN_PROTOCOL_FILE_BEGINFIRMWAREUPDATE_RESPONSE_ERROR_INVALID_MODE, why);
      return;
    }
  }
  const uavcan_protocol_file_Path &p = req.image_file_remote_path;
  if (p.path.len == 0) {
    u.respondBegin(t, UAVCAN_PROTOCOL_FILE_BEGINFIRMWAREUPDATE_RESPONSE_ERROR_UNKNOWN, "no image path");
    return;
  }
  uint8_t source = req.source_node_id ? req.source_node_id : t.source_node_id;
  u.respondBegin(t, UAVCAN_PROTOCOL_FILE_BEGINFIRMWAREUPDATE_RESPONSE_ERROR_OK, nullptr);
  u.beginUpdate(source, p.path.data, p.path.len);
}

bool Updatee::startFrom(uint8_t source, const uint8_t *path, uint8_t pathLen) {
  if (!fNode || fState != State::kIdle || pathLen == 0 || pathLen > kMaxPath) return false;
  beginUpdate(source, path, pathLen);
  return true;
}

void Updatee::beginUpdate(uint8_t source, const uint8_t *path, uint8_t pathLen) {
  Node &node = *fNode;
  fSource = source;
  fPathLen = pathLen;
  memcpy(fPath, path, pathLen);

  // A new attempt ends an earlier failure's warning.
  if (fWarning) {
    if (node.health() == UAVCAN_PROTOCOL_NODESTATUS_HEALTH_WARNING) node.setHealth(fSavedHealth);
    fWarning = false;
  }
  fSavedMode = node.mode();
  node.setMode(UAVCAN_PROTOCOL_NODESTATUS_MODE_SOFTWARE_UPDATE);
  fSize = 0;
  fOffset = 0;
  fChunkReady = false;
  fScan.reset();
  if (fSink->handoff(fSource, fPath, fPathLen)) {
    // The bootloader reads the image after the restart.
    fResult = Result::kHandedOff;
    fWant = Want::kNothing;
    fState = State::kRestarting;
    fRestartAtMs = node.nowMs() + kRestartDelayMs;
    fRestartCalled = false;
    return;
  }
  fResult = Result::kNone;
  fState = State::kGetInfo;
  fWant = Want::kGetInfo;  // sent from tick(), not from inside a receive callback
  fWantSinceMs = node.nowMs();
}

// ---- Requests -------------------------------------------------------------------

bool Updatee::sendWanted() {
  CallSpec spec;
  spec.dest = fSource;
  spec.priority = kPriority;
  spec.tries = kReadTries;  // reads are idempotent
  spec.timeoutMs = kReadTimeoutMs;
  uint8_t buf[UAVCAN_PROTOCOL_FILE_READ_REQUEST_MAX_SIZE];
  uint32_t len;
  CallCallback cb;
  if (fWant == Want::kGetInfo) {
    uavcan_protocol_file_GetInfoRequest req;
    req.path.path.len = fPathLen;
    memcpy(req.path.path.data, fPath, fPathLen);
    len = uavcan_protocol_file_GetInfoRequest_encode(&req, buf);
    spec.serviceId = UAVCAN_PROTOCOL_FILE_GETINFO_ID;
    spec.signature = UAVCAN_PROTOCOL_FILE_GETINFO_SIGNATURE;
    cb = onInfo;
  } else {
    uavcan_protocol_file_ReadRequest req;
    req.offset = fOffset;
    req.path.path.len = fPathLen;
    memcpy(req.path.path.data, fPath, fPathLen);
    len = uavcan_protocol_file_ReadRequest_encode(&req, buf);
    spec.serviceId = UAVCAN_PROTOCOL_FILE_READ_ID;
    spec.signature = UAVCAN_PROTOCOL_FILE_READ_SIGNATURE;
    cb = onRead;
  }
  return fNode->client().call(spec, buf, (uint16_t)len, cb, this) != 0;
}

void Updatee::onInfo(void *ctx, Node &, CallStatus st, const CanardRxTransfer *t) {
  Updatee &u = *static_cast<Updatee *>(ctx);
  if (u.fState != State::kGetInfo) return;
  if (st != CallStatus::kOk) return u.fail(Result::kNoResponse);
  uavcan_protocol_file_GetInfoResponse res;
  if (uavcan_protocol_file_GetInfoResponse_decode(t, &res) || res.error.value != UAVCAN_PROTOCOL_FILE_ERROR_OK) {
    return u.fail(Result::kServerError);
  }
  if (res.size == 0 || res.size > u.fSink->capacity()) return u.fail(Result::kTooBig);
  if (!u.fSink->begin((uint32_t)res.size)) return u.fail(Result::kSinkFailed);
  u.fSize = (uint32_t)res.size;
  u.fState = State::kReading;
  u.fWant = Want::kRead;
  u.fWantSinceMs = u.fNode->nowMs();
}

// libcanard frees the response when this returns: copy the data out and
// write it from tick(), between reads.
void Updatee::onRead(void *ctx, Node &, CallStatus st, const CanardRxTransfer *t) {
  Updatee &u = *static_cast<Updatee *>(ctx);
  if (u.fState != State::kReading) return;
  if (st != CallStatus::kOk) return u.fail(Result::kNoResponse);
  uavcan_protocol_file_ReadResponse res;
  if (uavcan_protocol_file_ReadResponse_decode(t, &res) || res.error.value != UAVCAN_PROTOCOL_FILE_ERROR_OK) {
    return u.fail(Result::kServerError);
  }
  u.fChunkLen = res.data.len;
  if (res.data.len) memcpy(u.fChunk, res.data.data, res.data.len);
  u.fChunkReady = true;
}

// ---- Progress -------------------------------------------------------------------

void Updatee::gotChunk() {
  fChunkReady = false;
  if (fChunkLen > fSize - fOffset) return fail(Result::kSizeMismatch);
  if (fChunkLen) {
    if (!fSink->write(fOffset, fChunk, fChunkLen)) return fail(Result::kSinkFailed);
    fScan.feed(fChunk, fChunkLen);
    fOffset += fChunkLen;
  }
  if (fChunkLen < kChunk) return finishImage();
  fWant = Want::kRead;
  fWantSinceMs = fNode->nowMs();
}

void Updatee::finishImage() {
  if (fOffset != fSize) return fail(Result::kSizeMismatch);
  if (fScan.count() != 1) return fail(Result::kNoDescriptor);
  const Identity &id = fNode->identity();
  if (!fScan.found().fits(id.name, id.hwMajor, id.hwMinor)) return fail(Result::kWrongBoard);
  if (!fSink->finish(fSource)) return fail(Result::kImageInvalid);
  fResult = Result::kOk;
  fState = State::kRestarting;
  fRestartAtMs = fNode->nowMs() + kRestartDelayMs;
  fRestartCalled = false;
}

void Updatee::fail(Result r) {
  if (fState == State::kReading) fSink->abort();
  fResult = r;
  fState = State::kIdle;
  fWant = Want::kNothing;
  fChunkReady = false;
  fNode->setMode(fSavedMode);
  if (!fWarning) fSavedHealth = fNode->health();
  fNode->setHealth(UAVCAN_PROTOCOL_NODESTATUS_HEALTH_WARNING);
  fWarning = true;
  fWarningEndMs = fNode->nowMs() + kWarningMs;
}

void Updatee::tick(uint32_t nowMs) {
  if (!fNode) return;
  if (fWarning && (int32_t)(nowMs - fWarningEndMs) >= 0) {
    if (fNode->health() == UAVCAN_PROTOCOL_NODESTATUS_HEALTH_WARNING) fNode->setHealth(fSavedHealth);
    fWarning = false;
  }
  if (fState == State::kRestarting) {
    if (!fRestartCalled && (int32_t)(nowMs - fRestartAtMs) >= 0) {
      fRestartCalled = true;  // on hardware restart() doesn't return
      fSink->restart();
    }
    return;
  }
  if (fChunkReady) gotChunk();
  if (fWant == Want::kNothing) return;
  if (sendWanted()) {
    fWant = Want::kNothing;
  } else if (nowMs - fWantSinceMs >= kSendRetryMs) {
    fail(Result::kSendFailed);
  }
}

const char *Updatee::resultName(Result r) {
  switch (r) {
  case Result::kOk: return "ok";
  case Result::kServerError: return "server error";
  case Result::kNoResponse: return "no response";
  case Result::kSendFailed: return "couldn't send";
  case Result::kTooBig: return "image too big or empty";
  case Result::kSizeMismatch: return "size mismatch";
  case Result::kNoDescriptor: return "no app descriptor";
  case Result::kWrongBoard: return "image for another board";
  case Result::kSinkFailed: return "write failed";
  case Result::kImageInvalid: return "image check failed";
  case Result::kHandedOff: return "handed to the bootloader";
  default: return "none";
  }
}

}  // namespace punder_can
