// The smallest real use of the node core, for scripts/size_m0.sh: a
// SmallNode on a bus that accepts every frame, as the STM32C092 bridge would
// run it. Not meant to run anywhere.
#include "punder_can/static_node.h"

using namespace punder_can;

struct NullBus : CanBus {
  bool send(const CanardCANFrame &) override { return true; }
};

static NullBus bus;
static SmallNode node;
extern "C" volatile uint32_t ticks;
volatile uint32_t ticks;
static CanardCANFrame rx;

int main() {
  Identity id;
  id.name = "com.punderworks.droidcanbridge";
  node.setIdentity(id);
  node.start(20, &bus, ticks);
  for (;;) {
    node.onFrame(rx, ticks);
    node.tick(ticks);
  }
}

extern "C" void _exit(int) {
  for (;;) {
  }
}
