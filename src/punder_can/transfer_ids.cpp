// transfer_ids.cpp -- see transfer_ids.h.
#include "punder_can/transfer_ids.h"

namespace punder_can {

uint8_t *TransferIds::get(uint8_t dest, uint8_t service) {
  // The pair's own entry if it has one; else a free one; else the one used
  // least recently.
  Entry *victim = nullptr;
  for (uint8_t i = 0; i < fCount; i++) {
    Entry &e = fEntries[i];
    if (e.dest == dest && e.service == service) {
      e.lastUse = ++fUses;
      return &e.tid;
    }
    if (victim && victim->dest == 0) continue;  // already have a free one
    if (!victim || e.dest == 0 || e.lastUse < victim->lastUse) victim = &e;
  }
  if (!victim) return nullptr;
  *victim = Entry();
  victim->dest = dest;
  victim->service = service;
  victim->lastUse = ++fUses;
  return &victim->tid;
}

void TransferIds::clear() {
  for (uint8_t i = 0; i < fCount; i++) fEntries[i] = Entry();
  fUses = 0;
}

}  // namespace punder_can
