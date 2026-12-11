// A minimal PunderCAN node on an ESP32-S3 or ESP32-C3: it joins the bus at
// 1 Mbit/s (80 % sample point), sends NodeStatus, answers GetNodeInfo,
// accepts firmware updates over CAN (with rollback), and prints the bus
// stats every few seconds. CI compiles it for both chips.
//
// Wire a CAN transceiver to TX_PIN / RX_PIN and pick a free node ID.
#include <Arduino.h>

#include "punder_can/app_descriptor.h"
#include "punder_can/esp32/esp32_ota.h"
#include "punder_can/esp32/esp32_twai_bus.h"
#include "punder_can/image_confirmer.h"
#include "punder_can/safety.h"
#include "punder_can/updatee.h"
#include "punder_can/static_node.h"

using namespace punder_can;

static const int TX_PIN = 5;
static const int RX_PIN = 4;
static const uint8_t NODE_ID = 100;
static const uint8_t HW_MINOR = 0;  // this board's hardware revision
static const uint8_t CONTROLLER_ID = 10;  // Amidala's node ID (a setting)

// This image's app descriptor: board name, hardware 1.0-1.255, version
// 0.1.0. Amidala reads it from the image before offering an update, and
// GetNodeInfo reports it through identityFrom().
PUNDERCAN_APP_DESCRIPTOR(kAppDesc, "com.punderworks.example", 1, 0, 255, 0, 1, 0, 0);

static Esp32TwaiBus bus;
static SmallNode node;

// Firmware update over CAN. Arduino must not confirm a new image by itself:
// ImageConfirmer keeps it only once it works on the bus, else rolls back.
PUNDERCAN_DEFER_OTA_CONFIRM();
static Esp32OtaSink otaSink;
static Esp32BootState bootState;
static Updatee updatee;
static ImageConfirmer confirmer;

// Safety stop: this board's motion (here, "other") runs only while Amidala's
// permit is fresh and doesn't stop it.
static SafetyMonitor safetyMonitor;

static void onSafety(void *, uint8_t stopped, uint8_t reason) {
  if (stopped) Serial.printf("safety: stopped (reason %u)\n", reason);  // abort motion here
  else Serial.println("safety: motion allowed");
}

void setup() {
  Serial.begin(115200);

  confirmer.begin(bootState, millis());
  updatee.attach(node, otaSink);
  safetyMonitor.attach(node, CONTROLLER_ID, safety::kOther);
  safetyMonitor.setListener(onSafety, nullptr);

  Esp32TwaiConfig cfg;
  cfg.txPin = TX_PIN;
  cfg.rxPin = RX_PIN;
  if (!bus.begin(cfg)) {
    Serial.println("CAN: driver failed to start");
    return;
  }

  node.setIdentity(identityFrom(kAppDesc, HW_MINOR));
  node.start(NODE_ID, &bus, millis());
}

void loop() {
  uint32_t now = millis();
  bus.service(now);
  CanardCANFrame f;
  while (bus.receive(&f)) node.onFrame(f, now);
  node.tick(now);
  updatee.tick(now);
  confirmer.tick(node, now);
  safetyMonitor.tick(now);

  static uint32_t lastPrint = 0;
  if (now - lastPrint >= 5000) {
    lastPrint = now;
    const BusStats &s = bus.stats();
    Serial.printf("CAN %s: tx %lu (refused %lu) rx %lu, TEC %lu REC %lu, bus-off %lu\n",
                  Esp32TwaiBus::stateName(bus.state()), (unsigned long)s.txFrames,
                  (unsigned long)s.txRefused, (unsigned long)s.rxFrames, (unsigned long)s.tec,
                  (unsigned long)s.rec, (unsigned long)s.busOff);
  }
}
