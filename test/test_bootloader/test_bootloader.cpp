// Native tests for the STM32 bridge's bootloader core: the CRC-32 and image
// check, the boot decision, the handoff record and HandoffSink, and a whole
// update on a simulated bus: the application hands off, its bootloader
// reads the image, and the new application comes back.
#include <string.h>
#include <unity.h>

#include <vector>

#include <uavcan.protocol.NodeStatus.h>

#include "punder_can/file_server.h"
#include "punder_can/handoff.h"
#include "punder_can/image_check.h"
#include "punder_can/static_node.h"
#include "punder_can/updatee.h"
#include "punder_can/updater.h"
#include "sim_bus.h"

using namespace punder_can;
using sim::SimBus;
using Status = ImageCheck::Status;

void setUp() {}
void tearDown() {}

namespace {

constexpr uint32_t kT0 = 1000;

PUNDERCAN_APP_DESCRIPTOR(kOld, "com.punderworks.bridge", 1, 0, 3, 1, 0, 0, 0x1111);
PUNDERCAN_APP_DESCRIPTOR(kNew, "com.punderworks.bridge", 1, 0, 3, 1, 1, 0, 0x2222);
PUNDERCAN_APP_DESCRIPTOR(kBoot, "com.punderworks.bridge", 1, 0, 3, 0, 1, 0, 0x0b00);

// An image of `size` bytes with the descriptor at `at`, stamped as
// scripts/stamp_image.py does unless `stamp` is false.
std::vector<uint8_t> image(const AppDescriptor &d, uint32_t size, uint32_t at = 0x200, bool stamp = true) {
  std::vector<uint8_t> img(size);
  for (uint32_t i = 0; i < size; i++) img[i] = (uint8_t)(i * 37 + 11);
  AppDescriptor s = d;
  if (stamp) {
    s.reserved[0] = 0;
    s.reserved[1] = 0;
    s.reserved[2] = kImageStamp;
  }
  memcpy(&img[at], &s, sizeof(s));
  if (stamp) {
    uint32_t crc = imageCrc(img.data(), size, at);
    s.reserved[0] = size;
    s.reserved[1] = crc;
    memcpy(&img[at], &s, sizeof(s));
  }
  return img;
}

// The application's flash: the image, then erased flash.
std::vector<uint8_t> flash(const std::vector<uint8_t> &img, uint32_t regionSize = 16384) {
  std::vector<uint8_t> f(regionSize, 0xFF);
  memcpy(f.data(), img.data(), img.size());
  return f;
}

}  // namespace

// ---- CRC-32 and the image check

static void test_crc32_matches_zlib() {
  const uint8_t check[] = "123456789";
  TEST_ASSERT_EQUAL_HEX32(0xCBF43926, crc32(check, 9));
  TEST_ASSERT_EQUAL_HEX32(0, crc32(check, 0));
  uint32_t part = crc32(check, 4);
  TEST_ASSERT_EQUAL_HEX32(0xCBF43926, crc32(check + 4, 5, part));
}

// scripts/stamp_image.py stamps the same bytes with the same CRC
// (scripts/tests/test_stamp_image.py, test_crc_matches_the_cpp_test).
static void test_crc_matches_stamp_image() {
  std::vector<uint8_t> img = image(kNew, 5000);
  AppDescriptor d;
  memcpy(&d, &img[0x200], sizeof(d));
  TEST_ASSERT_EQUAL_UINT32(5000, d.reserved[0]);
  TEST_ASSERT_EQUAL_HEX32(0x394F0D63, d.reserved[1]);
}

static void test_stamped_image_checks_out() {
  std::vector<uint8_t> img = image(kNew, 5000);
  std::vector<uint8_t> f = flash(img);
  ImageCheck c = checkImage(f.data(), (uint32_t)f.size());
  TEST_ASSERT_EQUAL(Status::kOk, c.status);
  TEST_ASSERT_EQUAL_UINT32(0x200, c.descOffset);
  TEST_ASSERT_EQUAL_UINT32(5000, c.size);
  TEST_ASSERT_EQUAL_UINT8(1, c.desc.swMinor);
  TEST_ASSERT_TRUE(imageStamped(c.desc));
}

// The scanner reads past a small image's end finding its descriptor.
static void test_small_image_ignores_what_follows_it() {
  std::vector<uint8_t> img = image(kNew, 600);
  std::vector<uint8_t> f = flash(img);
  memcpy(&f[640], &kOld, sizeof(kOld));  // a stale descriptor after the image
  TEST_ASSERT_EQUAL(Status::kOk, checkImage(f.data(), (uint32_t)f.size()).status);
  // The image exactly fills the region.
  TEST_ASSERT_EQUAL(Status::kOk, checkImage(img.data(), (uint32_t)img.size()).status);
}

static void test_bad_images_are_caught() {
  std::vector<uint8_t> erased(4096, 0xFF);
  TEST_ASSERT_EQUAL(Status::kNoDescriptor, checkImage(erased.data(), 4096).status);

  std::vector<uint8_t> f = flash(image(kNew, 5000, 0x200, false));
  TEST_ASSERT_EQUAL(Status::kNotStamped, checkImage(f.data(), (uint32_t)f.size()).status);

  f = flash(image(kNew, 5000));
  f[4000] ^= 1;  // a flipped bit
  TEST_ASSERT_EQUAL(Status::kBadCrc, checkImage(f.data(), (uint32_t)f.size()).status);

  // Cut off: half the image erased, as after a power cut mid-update.
  f = flash(image(kNew, 5000));
  memset(&f[2500], 0xFF, 2500);
  TEST_ASSERT_EQUAL(Status::kBadCrc, checkImage(f.data(), (uint32_t)f.size()).status);

  // Two descriptors inside the image.
  std::vector<uint8_t> two = image(kNew, 5000);
  memcpy(&two[3000], &kOld, sizeof(kOld));
  f = flash(two);
  TEST_ASSERT_EQUAL(Status::kNoDescriptor, checkImage(f.data(), (uint32_t)f.size()).status);
}

static void test_stamped_size_must_fit() {
  std::vector<uint8_t> img = image(kNew, 5000);
  AppDescriptor d;
  memcpy(&d, &img[0x200], sizeof(d));
  d.reserved[0] = 20000;  // past the region
  memcpy(&img[0x200], &d, sizeof(d));
  std::vector<uint8_t> f = flash(img);
  ImageCheck c = checkImage(f.data(), (uint32_t)f.size());
  TEST_ASSERT_EQUAL(Status::kBadSize, c.status);
  TEST_ASSERT_EQUAL_UINT32(20000, c.size);
  d.reserved[0] = 0x200 + 40;  // ends inside the descriptor
  memcpy(&img[0x200], &d, sizeof(d));
  f = flash(img);
  TEST_ASSERT_EQUAL(Status::kBadSize, checkImage(f.data(), (uint32_t)f.size()).status);
}

static void test_boot_decision() {
  TEST_ASSERT_EQUAL(BootAction::kUpdate, bootDecision(true, Status::kOk));
  TEST_ASSERT_EQUAL(BootAction::kUpdate, bootDecision(true, Status::kBadCrc));
  TEST_ASSERT_EQUAL(BootAction::kRunApp, bootDecision(false, Status::kOk));
  TEST_ASSERT_EQUAL(BootAction::kMaintenance, bootDecision(false, Status::kBadCrc));
  TEST_ASSERT_EQUAL(BootAction::kMaintenance, bootDecision(false, Status::kNoDescriptor));
  TEST_ASSERT_EQUAL(BootAction::kMaintenance, bootDecision(false, Status::kNotStamped));
}

// ---- The handoff record

static void test_handoff_record_is_taken_once() {
  uint8_t ram[sizeof(HandoffRecord) + 1];
  void *area = ram + 1;  // any alignment
  HandoffRecord::write(area, 10, (const uint8_t *)"f3", 2);
  HandoffRecord r;
  TEST_ASSERT_TRUE(HandoffRecord::take(area, &r));
  TEST_ASSERT_EQUAL_UINT8(10, r.source);
  TEST_ASSERT_EQUAL_UINT8(2, r.pathLen);
  TEST_ASSERT_EQUAL_MEMORY("f3", r.path, 2);
  TEST_ASSERT_FALSE(HandoffRecord::take(area, &r));  // cleared
}

static void test_handoff_record_rejects_noise() {
  uint8_t ram[sizeof(HandoffRecord)];
  for (size_t i = 0; i < sizeof(ram); i++) ram[i] = (uint8_t)(i * 131 + 7);  // RAM after power-up
  HandoffRecord r;
  TEST_ASSERT_FALSE(HandoffRecord::take(ram, &r));

  // Right magic, wrong CRC.
  HandoffRecord::write(ram, 10, (const uint8_t *)"f3", 2);
  ram[offsetof(HandoffRecord, path)] ^= 1;
  TEST_ASSERT_FALSE(HandoffRecord::take(ram, &r));
  // No path.
  HandoffRecord::write(ram, 10, nullptr, 0);
  TEST_ASSERT_FALSE(HandoffRecord::take(ram, &r));
  // An overlong path is clamped.
  uint8_t longPath[255];
  memset(longPath, 'p', sizeof(longPath));
  HandoffRecord::write(ram, 10, longPath, 255);
  TEST_ASSERT_TRUE(HandoffRecord::take(ram, &r));
  TEST_ASSERT_EQUAL_UINT8(HandoffRecord::kMaxPath, r.pathLen);
}

// The Rust crate's update::bootloader writes the same bytes for the same
// record (handoff_record_matches_cpp_bytes checks this CRC).
static void test_handoff_record_matches_rust() {
  uint8_t ram[sizeof(HandoffRecord)];
  memset(ram, 0xAA, sizeof(ram));
  HandoffRecord::write(ram, 10, (const uint8_t *)"f3", 2);
  const uint8_t head[10] = {0x48, 0x44, 0x4F, 0x46, 10, 2, 0, 0, 'f', '3'};
  TEST_ASSERT_EQUAL_HEX8_ARRAY(head, ram, 10);
  for (size_t i = 10; i < offsetof(HandoffRecord, crc); i++) TEST_ASSERT_EQUAL_HEX8(0, ram[i]);
  const uint8_t crc[4] = {0xCC, 0xE5, 0x8E, 0x3F};  // 0x3F8EE5CC, little-endian
  TEST_ASSERT_EQUAL_HEX8_ARRAY(crc, ram + offsetof(HandoffRecord, crc), 4);
}

namespace {
struct Resets {
  int count = 0;
  static void reset(void *ctx) { static_cast<Resets *>(ctx)->count++; }
};
}  // namespace

static void test_handoff_sink() {
  uint8_t ram[sizeof(HandoffRecord)];
  Resets resets;
  HandoffSink sink(ram, Resets::reset, &resets);
  TEST_ASSERT_NULL(sink.unusableReason());
  TEST_ASSERT_EQUAL_UINT32(0, sink.capacity());
  TEST_ASSERT_FALSE(sink.begin(10));
  TEST_ASSERT_FALSE(sink.write(0, ram, 1));
  TEST_ASSERT_FALSE(sink.finish(10));
  sink.abort();
  TEST_ASSERT_TRUE(sink.handoff(12, (const uint8_t *)"f1", 2));
  HandoffRecord r;
  TEST_ASSERT_TRUE(HandoffRecord::take(ram, &r));
  TEST_ASSERT_EQUAL_UINT8(12, r.source);
  sink.restart();
  TEST_ASSERT_EQUAL(1, resets.count);

  HandoffSink none(nullptr, nullptr, nullptr);
  TEST_ASSERT_NOT_NULL(none.unusableReason());
}

// ---- A whole update

namespace {

struct MemImage : ImageSource {
  std::vector<uint8_t> bytes;
  const char *path() const override { return "f3"; }
  uint32_t size() const override { return (uint32_t)bytes.size(); }
  int32_t read(uint32_t offset, uint8_t *buf, uint16_t len) override {
    if (offset >= bytes.size()) return 0;
    uint32_t n = (uint32_t)bytes.size() - offset;
    if (n > len) n = len;
    memcpy(buf, bytes.data() + offset, n);
    return (int32_t)n;
  }
};

// The bootloader's flash sink: erases each 2 KB page before writing into it.
struct FlashSink : FirmwareSink {
  std::vector<uint8_t> &flash;
  int erases = 0;
  int restarts = 0;
  bool finished = false;
  explicit FlashSink(std::vector<uint8_t> &f) : flash(f) {}
  const char *unusableReason() const override { return nullptr; }
  uint32_t capacity() const override { return (uint32_t)flash.size(); }
  bool begin(uint32_t) override { return true; }
  bool write(uint32_t offset, const uint8_t *d, uint16_t len) override {
    for (uint16_t i = 0; i < len; i++) {
      uint32_t a = offset + i;
      if (a % 2048 == 0) {
        memset(&flash[a], 0xFF, 2048);
        erases++;
      }
      flash[a] = d[i];
    }
    return true;
  }
  bool finish(uint8_t) override {
    finished = checkImage(flash.data(), (uint32_t)flash.size()).status == ImageCheck::Status::kOk;
    return finished;
  }
  void abort() override {}
  void restart() override { restarts++; }
};

constexpr uint8_t kBridgeId = 40;

struct Rig {
  SimBus bus;
  AmidalaNode amidala;
  FileServer server;
  Updater updater;
  MemImage staged;

  // The bridge: one CAN port, three firmwares taking turns on it.
  SmallNode app;
  SmallNode boot;
  SmallNode newApp;
  CanBus *pApp, *pBoot, *pNewApp;
  uint8_t noinit[sizeof(HandoffRecord)] = {};
  Resets resets;
  HandoffSink handoffSink{noinit, Resets::reset, &resets};
  Updatee appUpdatee;
  std::vector<uint8_t> appFlash;
  FlashSink flashSink{appFlash};
  Updatee bootUpdatee;
  bool booted = false;
  bool autoBoot = true;  // false: the test runs the bootloader by hand

  uint32_t now = kT0;

  // 40 KB takes a few seconds to read, as a real update does: long enough
  // that the new application's uptime is below the bootloader's, which is
  // how Amidala sees the restart.
  Rig() : appFlash(flash(image(kOld, 6000), 65536)) {
    staged.bytes = image(kNew, 40000);
    TEST_ASSERT_TRUE(server.attach(amidala));
    TEST_ASSERT_TRUE(updater.attach(amidala, server));
    TEST_ASSERT_TRUE(appUpdatee.attach(app, handoffSink));
    TEST_ASSERT_TRUE(bootUpdatee.attach(boot, flashSink));
    app.setIdentity(identityFrom(kOld, 1));
    boot.setIdentity(identityFrom(kBoot, 1));
    newApp.setIdentity(identityFrom(kNew, 1));
    amidala.start(10, bus.attach(amidala), kT0);
    pApp = bus.attach(app);
    pBoot = bus.attach(boot);
    pNewApp = bus.attach(newApp);
    app.start(kBridgeId, pApp, kT0);
    run(kT0 + 5000);
  }

  // The bootloader's reset handler, as the STM32 runs it.
  void bootloaderStarts(uint32_t t) {
    HandoffRecord r;
    bool handoff = HandoffRecord::take(noinit, &r);
    ImageCheck app = checkImage(appFlash.data(), (uint32_t)appFlash.size());
    TEST_ASSERT_EQUAL(BootAction::kUpdate, bootDecision(handoff, app.status));
    boot.start(kBridgeId, pBoot, t);
    TEST_ASSERT_TRUE(bootUpdatee.startFrom(r.source, r.path, r.pathLen));
    TEST_ASSERT_FALSE(bootUpdatee.startFrom(r.source, r.path, r.pathLen));  // one at a time
    booted = true;
  }

  void run(uint32_t to) {
    for (uint32_t t = now + 10; t <= to; t += 10) {
      bus.step(t);
      appUpdatee.tick(t);
      bootUpdatee.tick(t);
      updater.tick(t);
      if (resets.count && !booted && autoBoot) {
        app.stop();
        bootloaderStarts(t);
      }
      if (flashSink.restarts && boot.state() != Node::State::kOff) {
        boot.stop();
        TEST_ASSERT_EQUAL(BootAction::kRunApp,
                          bootDecision(false, checkImage(appFlash.data(), (uint32_t)appFlash.size()).status));
        newApp.start(kBridgeId, pNewApp, t);
      }
      bus.deliver(t);
    }
    now = to;
  }
};

}  // namespace

static void test_application_hands_off_and_bootloader_updates() {
  Rig r;
  TEST_ASSERT_EQUAL(BootAction::kRunApp,
                    bootDecision(false, checkImage(r.appFlash.data(), (uint32_t)r.appFlash.size()).status));
  TEST_ASSERT_EQUAL(Updater::Result::kNone, r.updater.start(kBridgeId, r.staged, r.now));
  r.run(r.now + 200);
  // The application answered, wrote the record and reset; it read nothing.
  TEST_ASSERT_EQUAL(Updatee::Result::kHandedOff, r.appUpdatee.lastResult());
  TEST_ASSERT_EQUAL(1, r.resets.count);
  TEST_ASSERT_TRUE(r.booted);
  TEST_ASSERT_EQUAL_UINT32(0, r.server.stats().reads);

  r.run(r.now + 20000);
  TEST_ASSERT_TRUE(r.updater.handedOff());
  TEST_ASSERT_TRUE(r.flashSink.finished);
  TEST_ASSERT_EQUAL(20, r.flashSink.erases);  // 40000 bytes: twenty 2 KB pages
  TEST_ASSERT_EQUAL(Updater::State::kSettling, r.updater.state());
  r.run(r.now + Updater::kSettleMs + 1000);
  TEST_ASSERT_EQUAL(Updater::Result::kOk, r.updater.result());
  TEST_ASSERT_EQUAL_MEMORY(r.staged.bytes.data(), r.appFlash.data(), r.staged.bytes.size());
}

// Runs the application's handoff with the bootloader left to the test.
static void handOff(Rig &r) {
  r.autoBoot = false;
  TEST_ASSERT_EQUAL(Updater::Result::kNone, r.updater.start(kBridgeId, r.staged, r.now));
  r.run(r.now + 200);
  TEST_ASSERT_EQUAL(1, r.resets.count);
  r.app.stop();
}

// A bootloader that lost the record comes up in maintenance, not
// SOFTWARE_UPDATE: Amidala sees the board gave up.
static void test_bootloader_in_maintenance_means_the_board_gave_up() {
  Rig r;
  handOff(r);
  r.boot.setMode(UAVCAN_PROTOCOL_NODESTATUS_MODE_MAINTENANCE);
  r.boot.start(kBridgeId, r.pBoot, r.now);
  r.run(r.now + 6000);
  TEST_ASSERT_TRUE(r.updater.handedOff());
  TEST_ASSERT_EQUAL(Updater::Result::kAborted, r.updater.result());
}

// Only the first restart before a read is a handoff; a second is a crash,
// and the version that comes back is checked.
static void test_a_second_restart_before_reading_is_not_a_handoff() {
  Rig r;
  handOff(r);
  r.boot.setMode(UAVCAN_PROTOCOL_NODESTATUS_MODE_SOFTWARE_UPDATE);
  r.boot.start(kBridgeId, r.pBoot, r.now);
  r.run(r.now + 4000);
  TEST_ASSERT_TRUE(r.updater.handedOff());
  TEST_ASSERT_EQUAL(Updater::State::kTransferring, r.updater.state());
  r.boot.stop();
  r.boot.start(kBridgeId, r.pBoot, r.now);
  r.run(r.now + 5000);
  TEST_ASSERT_EQUAL(Updater::Result::kWrongVersion, r.updater.result());  // the bootloader's own
}

// The bootloader gets kNoReadMs from its restart, not from the answer.
static void test_a_silent_bootloader_times_out() {
  Rig r;
  handOff(r);
  r.boot.setMode(UAVCAN_PROTOCOL_NODESTATUS_MODE_SOFTWARE_UPDATE);
  r.run(r.now + 3000);  // a slow reset
  r.boot.start(kBridgeId, r.pBoot, r.now);
  // Its first NodeStatus, after the 1.5 s listening phase, is the restart.
  r.run(r.now + Node::kListenMs + Updater::kNoReadMs - 500);
  TEST_ASSERT_TRUE(r.updater.handedOff());
  TEST_ASSERT_EQUAL(Updater::State::kTransferring, r.updater.state());
  r.run(r.now + 1500);
  TEST_ASSERT_EQUAL(Updater::Result::kNoReads, r.updater.result());
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_crc32_matches_zlib);
  RUN_TEST(test_crc_matches_stamp_image);
  RUN_TEST(test_stamped_image_checks_out);
  RUN_TEST(test_small_image_ignores_what_follows_it);
  RUN_TEST(test_bad_images_are_caught);
  RUN_TEST(test_stamped_size_must_fit);
  RUN_TEST(test_boot_decision);
  RUN_TEST(test_handoff_record_is_taken_once);
  RUN_TEST(test_handoff_record_rejects_noise);
  RUN_TEST(test_handoff_record_matches_rust);
  RUN_TEST(test_handoff_sink);
  RUN_TEST(test_application_hands_off_and_bootloader_updates);
  RUN_TEST(test_bootloader_in_maintenance_means_the_board_gave_up);
  RUN_TEST(test_a_second_restart_before_reading_is_not_a_handoff);
  RUN_TEST(test_a_silent_bootloader_times_out);
  return UNITY_END();
}
