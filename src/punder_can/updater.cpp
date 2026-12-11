// updater.cpp -- see updater.h.
#include "punder_can/updater.h"

#include <string.h>

#include <uavcan.protocol.NodeStatus.h>
#include <uavcan.protocol.file.BeginFirmwareUpdate.h>

#include "punder_can/node.h"

namespace punder_can {

bool Updater::attach(Node &node, FileServer &server) {
  fNode = &node;
  fServer = &server;
  NodeListener l;
  l.onEvent = onNodeEvent;
  l.ctx = this;
  return node.listen(l);
}

bool Updater::readDescriptor(ImageSource &image, AppDescriptor *out) {
  AppDescriptorScanner scan;
  uint8_t buf[256];
  uint32_t size = image.size();
  for (uint32_t off = 0; off < size;) {
    uint32_t want = size - off < sizeof(buf) ? size - off : sizeof(buf);
    int32_t got = image.read(off, buf, (uint16_t)want);
    if (got <= 0) return false;
    scan.feed(buf, (size_t)got);
    off += (uint32_t)got;
  }
  if (scan.count() != 1) return false;
  *out = scan.found();
  return true;
}

bool Updater::fits(const AppDescriptor &d, const NodeInfo &n) {
  return n.info == NodeInfo::Info::kKnown && d.fits(n.name, n.hwMajor, n.hwMinor);
}

Updater::Result Updater::start(uint8_t target, ImageSource &image, uint32_t nowMs) {
  (void)nowMs;
  if (busy()) return Result::kBusy;
  AppDescriptor d;
  if (!readDescriptor(image, &d)) return Result::kNoDescriptor;
  const NodeInfo *n = fNode->find(target);
  if (!n || !n->online || n->info != NodeInfo::Info::kKnown) return Result::kNoTarget;
  if (!fits(d, *n)) return Result::kWrongBoard;

  uavcan_protocol_file_BeginFirmwareUpdateRequest req;
  req.source_node_id = 0;  // this node
  const char *path = image.path();
  size_t len = path ? strlen(path) : 0;
  if (len > sizeof(req.image_file_remote_path.path.data)) len = sizeof(req.image_file_remote_path.path.data);
  req.image_file_remote_path.path.len = (uint8_t)len;
  if (len) memcpy(req.image_file_remote_path.path.data, path, len);
  uint8_t buf[UAVCAN_PROTOCOL_FILE_BEGINFIRMWAREUPDATE_REQUEST_MAX_SIZE];
  uint32_t size = uavcan_protocol_file_BeginFirmwareUpdateRequest_encode(&req, buf);

  // Serve the image before asking: the target's GetInfo follows its answer.
  fServer->setImage(&image);
  CallSpec spec;
  spec.dest = target;
  spec.serviceId = UAVCAN_PROTOCOL_FILE_BEGINFIRMWAREUPDATE_ID;
  spec.signature = UAVCAN_PROTOCOL_FILE_BEGINFIRMWAREUPDATE_SIGNATURE;
  spec.priority = kPriority;
  spec.tries = 1;  // a command: never resent
  spec.timeoutMs = kBeginTimeoutMs;
  if (!fNode->client().call(spec, buf, (uint16_t)size, onBegin, this)) {
    fServer->setImage(nullptr);
    return Result::kSendFailed;
  }
  fImage = &image;
  fTarget = target;
  fDesc = d;
  fOldMajor = n->swMajor;
  fOldMinor = n->swMinor;
  fOldVcs = n->vcsCommit;
  fSize = image.size();
  fSent = 0;
  fReadSeen = false;
  fHandoffs = 0;
  fSawUpdating = false;
  fRechecking = false;
  fRefusal[0] = '\0';
  fResult = Result::kNone;
  fState = State::kBeginning;
  return Result::kNone;
}

void Updater::onBegin(void *ctx, Node &node, CallStatus st, const CanardRxTransfer *t) {
  Updater &u = *static_cast<Updater *>(ctx);
  if (u.fState != State::kBeginning) return;
  if (st != CallStatus::kOk) return u.finish(Result::kNoAnswer);
  uavcan_protocol_file_BeginFirmwareUpdateResponse res;
  if (uavcan_protocol_file_BeginFirmwareUpdateResponse_decode(t, &res)) return u.finish(Result::kNoAnswer);
  if (res.error != UAVCAN_PROTOCOL_FILE_BEGINFIRMWAREUPDATE_RESPONSE_ERROR_OK) {
    size_t n = res.optional_error_message.len;
    if (n >= sizeof(u.fRefusal)) n = sizeof(u.fRefusal) - 1;
    memcpy(u.fRefusal, res.optional_error_message.data, n);
    u.fRefusal[n] = '\0';
    return u.finish(Result::kRefused);
  }
  u.fState = State::kTransferring;
  u.fLastReadMs = node.nowMs();
  u.fBeganMs = node.nowMs();
}

// ---- Watching the target ------------------------------------------------------

void Updater::onNodeEvent(void *ctx, Node &, const NodeInfo &info, NodeEvent ev) {
  Updater &u = *static_cast<Updater *>(ctx);
  if (info.id == u.fTarget && u.busy()) u.onTargetEvent(info, ev);
}

void Updater::onTargetEvent(const NodeInfo &info, NodeEvent ev) {
  bool transferring = fState == State::kTransferring || fState == State::kRestarting;
  switch (ev) {
  case NodeEvent::kRestarted:
    noteReads();
    if (fState == State::kTransferring && !fReadSeen && fHandoffs == 0) {
      // The application handed the update to its bootloader (docs/design.md,
      // "STM32 bridge CAN bootloader"): keep serving, and give the bootloader
      // the whole kNoReadMs from now. Only once: a second restart is a crash.
      fHandoffs++;
      fLastReadMs = fNode->nowMs();
      fBeganMs = fNode->nowMs();
      fSawUpdating = false;
      break;
    }
    if (transferring || fState == State::kSettling) {
      fRechecking = fState == State::kSettling;
      if (transferring) endTransfer();
      fState = State::kVerifying;
      fRestartMs = fNode->nowMs();
    }
    break;
  case NodeEvent::kStatus:
    // A restart is reported before its status, so this is a status without one.
    if (!transferring) break;
    // The target sets SOFTWARE_UPDATE as it answers, but a status queued
    // before that can still arrive after the answer: a status without it
    // counts once one with it was seen, or kStatusSettleMs after the answer.
    if (info.mode == UAVCAN_PROTOCOL_NODESTATUS_MODE_SOFTWARE_UPDATE) {
      fSawUpdating = true;
    } else if (fSawUpdating || fNode->nowMs() - fBeganMs >= kStatusSettleMs) {
      finish(Result::kAborted);
    }
    break;
  case NodeEvent::kIdentified:
    if (fState == State::kVerifying) verify(info);
    break;
  case NodeEvent::kNoInfo:
    if (fState == State::kVerifying) finish(Result::kNotBack);
    break;
  default:
    break;
  }
}

bool Updater::isNew(const NodeInfo &n) const {
  return n.swMajor == fDesc.swMajor && n.swMinor == fDesc.swMinor && n.vcsCommit == fDesc.vcsCommit;
}

void Updater::verify(const NodeInfo &n) {
  if (isNew(n)) {
    if (!fRechecking) fSettleEndMs = fNode->nowMs() + kSettleMs;
    fState = State::kSettling;
    return;
  }
  bool old = n.swMajor == fOldMajor && n.swMinor == fOldMinor && n.vcsCommit == fOldVcs;
  if (old) return finish(fRechecking ? Result::kRolledBack : Result::kOldVersion);
  finish(Result::kWrongVersion);
}

void Updater::tick(uint32_t nowMs) {
  switch (fState) {
  case State::kTransferring:
  case State::kRestarting: {
    noteReads();
    if (fState == State::kTransferring && fSent >= fSize) fState = State::kRestarting;
    uint32_t limit = fState == State::kTransferring ? kNoReadMs : kBackMs;
    if (nowMs - fLastReadMs >= limit) finish(fState == State::kTransferring ? Result::kNoReads : Result::kNotBack);
    break;
  }
  case State::kVerifying:
    if (nowMs - fRestartMs >= kBackMs) finish(Result::kNotBack);
    break;
  case State::kSettling:
    if ((int32_t)(nowMs - fSettleEndMs) >= 0) finish(Result::kOk);
    break;
  default:
    break;
  }
}

// Picks up the target's latest file.Read from the server's stats.
void Updater::noteReads() {
  const FileServer::Stats &s = fServer->stats();
  if (s.lastClient == fTarget && s.lastReadMs && s.lastReadMs != fLastReadMs) {
    fLastReadMs = s.lastReadMs;
    fReadSeen = true;
    if (s.lastEnd > fSent) fSent = s.lastEnd;
  }
}

void Updater::endTransfer() {
  if (fServer->image() == fImage) fServer->setImage(nullptr);
}

void Updater::finish(Result r) {
  endTransfer();
  fResult = r;
  fState = State::kDone;
}

const char *Updater::stateName(State s) {
  switch (s) {
  case State::kBeginning: return "starting";
  case State::kTransferring: return "sending";
  case State::kRestarting: return "restarting";
  case State::kVerifying: return "checking version";
  case State::kSettling: return "confirming";
  case State::kDone: return "done";
  default: return "idle";
  }
}

const char *Updater::resultName(Result r) {
  switch (r) {
  case Result::kOk: return "updated";
  case Result::kBusy: return "another update is running";
  case Result::kNoDescriptor: return "no app descriptor in the image";
  case Result::kNoTarget: return "board not online";
  case Result::kWrongBoard: return "image is for another board";
  case Result::kSendFailed: return "couldn't send";
  case Result::kRefused: return "board refused";
  case Result::kNoAnswer: return "board didn't answer";
  case Result::kNoReads: return "board stopped reading";
  case Result::kAborted: return "board gave up";
  case Result::kNotBack: return "board didn't come back";
  case Result::kOldVersion: return "board still runs the old version";
  case Result::kWrongVersion: return "board runs an unexpected version";
  case Result::kRolledBack: return "board rolled back";
  default: return "none";
  }
}

}  // namespace punder_can
