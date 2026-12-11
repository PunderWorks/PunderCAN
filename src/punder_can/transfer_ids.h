// transfer_ids.h
// DroneCAN keeps a separate transfer ID for every (destination, service)
// pair a node calls. This is a fixed-size table of them: when it is full, the
// least recently used pair is forgotten and starts again from 0, which is
// harmless because receivers forget a transfer ID within a few seconds.
#pragma once

#include <stdint.h>

namespace punder_can {

class TransferIds {
public:
  struct Entry {
    uint8_t dest = 0;      // 0: free
    uint8_t service = 0;
    uint8_t tid = 0;
    uint32_t lastUse = 0;
  };

  TransferIds(Entry *entries, uint8_t count) : fEntries(entries), fCount(count) {}

  // The transfer ID to use next for (dest, service), which libcanard
  // advances when the request is queued. Never null when count > 0.
  uint8_t *get(uint8_t dest, uint8_t service);

  void clear();

private:
  Entry *fEntries;
  uint8_t fCount;
  uint32_t fUses = 0;
};

}  // namespace punder_can
