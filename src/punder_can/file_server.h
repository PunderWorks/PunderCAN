// file_server.h
// Serves one firmware image to nodes updating over CAN: answers
// uavcan.protocol.file.GetInfo and file.Read for the image's path and
// NOT_FOUND for any other (docs/design.md, "Firmware update"). Only Amidala
// runs one.
#pragma once

#include <stdint.h>

#include "punder_can/types.h"

namespace punder_can {

// What the server reads: the staged image (in Amidala, an upload in PSRAM).
class ImageSource {
public:
  virtual ~ImageSource() {}
  // What BeginFirmwareUpdate names. Two characters ("f" and a digit that
  // differs from the last staged image's), so a file.Read request is one
  // frame.
  virtual const char *path() const = 0;
  virtual uint32_t size() const = 0;
  // Up to len bytes at offset; returns the count (0 at the end), or -1 on
  // error.
  virtual int32_t read(uint32_t offset, uint8_t *buf, uint16_t len) = 0;
};

class FileServer {
public:
  static constexpr uint16_t kChunk = 256;  // file.Read's data capacity

  struct Stats {
    uint32_t infoRequests = 0;
    uint32_t reads = 0;          // file.Read requests answered with data or EOF
    uint32_t notFound = 0;       // no image, or another path
    uint32_t readErrors = 0;     // the source failed or came up short
    uint32_t replyFailed = 0;    // Node::respond refused (not online, pool full)
    // The latest read, for an updater's progress and timeouts.
    uint8_t lastClient = 0;      // node ID; 0 before any read
    uint32_t lastOffset = 0;     // offset of the latest read
    uint32_t lastEnd = 0;        // offset + bytes sent in the latest read
    uint32_t lastReadMs = 0;     // Node::nowMs() at the latest read
  };

  // Registers GetInfo and Read request handlers with the node. Call once at
  // boot, before start(). False if the node's subscription table is full.
  bool attach(Node &node);

  // The image to serve; nullptr serves none (every request: NOT_FOUND).
  // Clears the stats.
  void setImage(ImageSource *image);
  ImageSource *image() const { return fImage; }

  const Stats &stats() const { return fStats; }

private:
  static void onGetInfo(void *ctx, Node &node, const CanardRxTransfer &t);
  static void onRead(void *ctx, Node &node, const CanardRxTransfer &t);
  bool matches(const uint8_t *path, uint8_t len) const;

  ImageSource *fImage = nullptr;
  Stats fStats;
};

}  // namespace punder_can
