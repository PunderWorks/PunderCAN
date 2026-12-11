// file_server.cpp -- see file_server.h.
#include "punder_can/file_server.h"

#include <string.h>

#include <uavcan.protocol.file.GetInfo.h>
#include <uavcan.protocol.file.Read.h>

#include "punder_can/node.h"

namespace punder_can {

bool FileServer::attach(Node &node) {
  Subscription info;
  info.type = CanardTransferTypeRequest;
  info.dataTypeId = UAVCAN_PROTOCOL_FILE_GETINFO_ID;
  info.signature = UAVCAN_PROTOCOL_FILE_GETINFO_SIGNATURE;
  info.handler = onGetInfo;
  info.ctx = this;
  Subscription read = info;
  read.dataTypeId = UAVCAN_PROTOCOL_FILE_READ_ID;
  read.signature = UAVCAN_PROTOCOL_FILE_READ_SIGNATURE;
  read.handler = onRead;
  return node.subscribe(info) && node.subscribe(read);
}

void FileServer::setImage(ImageSource *image) {
  fImage = image;
  fStats = Stats();
}

bool FileServer::matches(const uint8_t *path, uint8_t len) const {
  if (!fImage) return false;
  const char *mine = fImage->path();
  return mine && strlen(mine) == len && memcmp(mine, path, len) == 0;
}

void FileServer::onGetInfo(void *ctx, Node &node, const CanardRxTransfer &t) {
  FileServer &s = *static_cast<FileServer *>(ctx);
  uavcan_protocol_file_GetInfoRequest req;
  if (uavcan_protocol_file_GetInfoRequest_decode(&t, &req)) return;  // malformed: no answer
  s.fStats.infoRequests++;
  uavcan_protocol_file_GetInfoResponse res;
  memset(&res, 0, sizeof(res));
  if (s.matches(req.path.path.data, req.path.path.len)) {
    res.size = s.fImage->size();
    res.error.value = UAVCAN_PROTOCOL_FILE_ERROR_OK;
    res.entry_type.flags = UAVCAN_PROTOCOL_FILE_ENTRYTYPE_FLAG_FILE | UAVCAN_PROTOCOL_FILE_ENTRYTYPE_FLAG_READABLE;
  } else {
    s.fStats.notFound++;
    res.error.value = UAVCAN_PROTOCOL_FILE_ERROR_NOT_FOUND;
  }
  uint8_t buf[UAVCAN_PROTOCOL_FILE_GETINFO_RESPONSE_MAX_SIZE];
  uint32_t len = uavcan_protocol_file_GetInfoResponse_encode(&res, buf);
  if (!node.respond(t, UAVCAN_PROTOCOL_FILE_GETINFO_SIGNATURE, buf, (uint16_t)len)) s.fStats.replyFailed++;
}

void FileServer::onRead(void *ctx, Node &node, const CanardRxTransfer &t) {
  FileServer &s = *static_cast<FileServer *>(ctx);
  uavcan_protocol_file_ReadRequest req;
  if (uavcan_protocol_file_ReadRequest_decode(&t, &req)) return;  // malformed: no answer
  uavcan_protocol_file_ReadResponse res;
  res.data.len = 0;
  if (!s.matches(req.path.path.data, req.path.path.len)) {
    s.fStats.notFound++;
    res.error.value = UAVCAN_PROTOCOL_FILE_ERROR_NOT_FOUND;
  } else {
    res.error.value = UAVCAN_PROTOCOL_FILE_ERROR_OK;
    uint32_t size = s.fImage->size();
    if (req.offset < size) {
      uint32_t want = size - (uint32_t)req.offset;
      if (want > kChunk) want = kChunk;
      int32_t got = s.fImage->read((uint32_t)req.offset, res.data.data, (uint16_t)want);
      // A short read before the end would tell the client the file ended.
      if (got != (int32_t)want) {
        s.fStats.readErrors++;
        res.error.value = UAVCAN_PROTOCOL_FILE_ERROR_IO_ERROR;
      } else {
        res.data.len = (uint16_t)want;
      }
    }
    if (res.error.value == UAVCAN_PROTOCOL_FILE_ERROR_OK) {
      s.fStats.reads++;
      s.fStats.lastClient = t.source_node_id;
      s.fStats.lastOffset = (uint32_t)req.offset;
      s.fStats.lastEnd = (uint32_t)req.offset + res.data.len;
      s.fStats.lastReadMs = node.nowMs();
    }
  }
  uint8_t buf[UAVCAN_PROTOCOL_FILE_READ_RESPONSE_MAX_SIZE];
  uint32_t len = uavcan_protocol_file_ReadResponse_encode(&res, buf);
  if (!node.respond(t, UAVCAN_PROTOCOL_FILE_READ_SIGNATURE, buf, (uint16_t)len)) s.fStats.replyFailed++;
}

}  // namespace punder_can
