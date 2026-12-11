// Native tests for punder_can::BusMonitor and canardFrameFrom.
#include <string.h>
#include <unity.h>

#include "punder_can/bus_monitor.h"

using punder_can::BusMonitor;
using punder_can::ControllerStatus;
using State = punder_can::ControllerStatus::State;
using Action = punder_can::BusMonitor::Action;

void setUp() {}
void tearDown() {}

static ControllerStatus status(State state, uint32_t tec = 0, uint32_t rec = 0) {
  ControllerStatus s;
  s.state = state;
  s.tec = tec;
  s.rec = rec;
  return s;
}

static void test_copies_the_controller_counters() {
  BusMonitor m;
  ControllerStatus s = status(State::kRunning, 12, 34);
  s.txFailed = 1;
  s.rxMissed = 2;
  s.rxOverrun = 3;
  s.arbLost = 4;
  s.busErrors = 5;
  TEST_ASSERT_EQUAL(Action::kNone, m.update(s, 10));
  const auto &st = m.stats();
  TEST_ASSERT_EQUAL_UINT32(12, st.tec);
  TEST_ASSERT_EQUAL_UINT32(34, st.rec);
  TEST_ASSERT_EQUAL_UINT32(1, st.txFailed);
  TEST_ASSERT_EQUAL_UINT32(2, st.rxMissed);
  TEST_ASSERT_EQUAL_UINT32(3, st.rxOverrun);
  TEST_ASSERT_EQUAL_UINT32(4, st.arbLost);
  TEST_ASSERT_EQUAL_UINT32(5, st.busErrors);
  TEST_ASSERT_FALSE(m.offBus());
}

static void test_counts_tx_and_rx() {
  BusMonitor m;
  m.countTx(true);
  m.countTx(true);
  m.countTx(false);
  m.countRx(true);
  m.countRx(false);
  m.countRx(false);
  TEST_ASSERT_EQUAL_UINT32(2, m.stats().txFrames);
  TEST_ASSERT_EQUAL_UINT32(1, m.stats().txRefused);
  TEST_ASSERT_EQUAL_UINT32(1, m.stats().rxFrames);
  TEST_ASSERT_EQUAL_UINT32(2, m.stats().rxIgnored);
}

static void test_error_passive_counted_once_per_entry() {
  BusMonitor m;
  m.update(status(State::kRunning, 127), 1);
  TEST_ASSERT_EQUAL_UINT32(0, m.stats().errorPassive);
  m.update(status(State::kRunning, 128), 2);
  m.update(status(State::kRunning, 200), 3);
  TEST_ASSERT_EQUAL_UINT32(1, m.stats().errorPassive);
  m.update(status(State::kRunning, 0, 0), 4);   // back to error active
  m.update(status(State::kRunning, 0, 130), 5); // REC counts too
  TEST_ASSERT_EQUAL_UINT32(2, m.stats().errorPassive);
}

static void test_bus_off_recovers_then_restarts() {
  BusMonitor m;
  m.update(status(State::kRunning), 1);
  TEST_ASSERT_EQUAL(Action::kStartRecovery, m.update(status(State::kBusOff, 256), 500));
  TEST_ASSERT_TRUE(m.offBus());
  TEST_ASSERT_EQUAL_UINT32(1, m.stats().busOff);
  TEST_ASSERT_EQUAL_UINT32(500, m.stats().lastBusOffMs);
  // Recovery is asked for only once, even if the next reading is still bus-off.
  TEST_ASSERT_EQUAL(Action::kNone, m.update(status(State::kBusOff, 256), 501));
  TEST_ASSERT_EQUAL(Action::kNone, m.update(status(State::kRecovering), 502));
  TEST_ASSERT_TRUE(m.offBus());
  TEST_ASSERT_EQUAL(Action::kRestart, m.update(status(State::kStopped), 503));
  TEST_ASSERT_EQUAL_UINT32(1, m.stats().recoveries);
  TEST_ASSERT_EQUAL(Action::kNone, m.update(status(State::kRunning), 504));
  TEST_ASSERT_FALSE(m.offBus());
  TEST_ASSERT_EQUAL_UINT32(1, m.stats().busOff);
  TEST_ASSERT_EQUAL_UINT32(1, m.stats().recoveries);
}

// Regression guard: a restart that fails must be asked for again, not left
// with the controller stopped for good.
static void test_restart_is_asked_again_until_running() {
  BusMonitor m;
  m.update(status(State::kBusOff), 1);
  m.update(status(State::kRecovering), 2);
  TEST_ASSERT_EQUAL(Action::kRestart, m.update(status(State::kStopped), 3));
  TEST_ASSERT_EQUAL(Action::kRestart, m.update(status(State::kStopped), 4));
  TEST_ASSERT_EQUAL_UINT32(1, m.stats().recoveries);
  m.update(status(State::kRunning), 5);
  TEST_ASSERT_EQUAL(Action::kNone, m.update(status(State::kStopped), 6));
}

static void test_a_second_bus_off_is_handled_again() {
  BusMonitor m;
  m.update(status(State::kBusOff), 1);
  m.update(status(State::kStopped), 2);
  m.update(status(State::kRunning), 3);
  TEST_ASSERT_EQUAL(Action::kStartRecovery, m.update(status(State::kBusOff), 4000));
  m.update(status(State::kStopped), 4001);
  TEST_ASSERT_EQUAL_UINT32(2, m.stats().busOff);
  TEST_ASSERT_EQUAL_UINT32(2, m.stats().recoveries);
  TEST_ASSERT_EQUAL_UINT32(4000, m.stats().lastBusOffMs);
}

static void test_stopped_on_purpose_needs_nothing() {
  BusMonitor m;
  TEST_ASSERT_EQUAL(Action::kNone, m.update(status(State::kStopped), 1));
  TEST_ASSERT_FALSE(m.offBus());
}

static void test_bus_off_at_time_zero_still_records_a_time() {
  BusMonitor m;
  m.update(status(State::kBusOff), 0);
  TEST_ASSERT_NOT_EQUAL(0, m.stats().lastBusOffMs);
}

static void test_reset_forgets_everything() {
  BusMonitor m;
  m.countTx(true);
  m.update(status(State::kBusOff), 5);
  m.reset();
  TEST_ASSERT_EQUAL_UINT32(0, m.stats().txFrames);
  TEST_ASSERT_EQUAL_UINT32(0, m.stats().busOff);
  TEST_ASSERT_FALSE(m.offBus());
  TEST_ASSERT_EQUAL(Action::kStartRecovery, m.update(status(State::kBusOff), 6));
}

static void test_frame_conversion_keeps_extended_data_frames() {
  const uint8_t data[8] = {1, 2, 3, 4, 5, 6, 7, 0xC0};
  CanardCANFrame f;
  TEST_ASSERT_TRUE(punder_can::canardFrameFrom(0x1F0A2B3C, true, false, 8, data, &f));
  TEST_ASSERT_EQUAL_HEX32(0x1F0A2B3C | CANARD_CAN_FRAME_EFF, f.id);
  TEST_ASSERT_EQUAL_UINT8(8, f.data_len);
  TEST_ASSERT_EQUAL_MEMORY(data, f.data, 8);
}

static void test_frame_conversion_masks_the_id_and_allows_empty() {
  CanardCANFrame f;
  TEST_ASSERT_TRUE(punder_can::canardFrameFrom(0xFFFFFFFF, true, false, 0, nullptr, &f));
  TEST_ASSERT_EQUAL_HEX32(CANARD_CAN_EXT_ID_MASK | CANARD_CAN_FRAME_EFF, f.id);
  TEST_ASSERT_EQUAL_UINT8(0, f.data_len);
}

static void test_frame_conversion_drops_what_dronecan_never_uses() {
  const uint8_t data[8] = {};
  CanardCANFrame f;
  memset(&f, 0xAA, sizeof(f));
  TEST_ASSERT_FALSE(punder_can::canardFrameFrom(0x123, false, false, 1, data, &f));  // 11-bit
  TEST_ASSERT_FALSE(punder_can::canardFrameFrom(0x123, true, true, 0, data, &f));    // remote
  TEST_ASSERT_FALSE(punder_can::canardFrameFrom(0x123, true, false, 9, data, &f));   // FD length
  TEST_ASSERT_EQUAL_HEX8(0xAA, f.data_len);  // left alone
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_copies_the_controller_counters);
  RUN_TEST(test_counts_tx_and_rx);
  RUN_TEST(test_error_passive_counted_once_per_entry);
  RUN_TEST(test_bus_off_recovers_then_restarts);
  RUN_TEST(test_restart_is_asked_again_until_running);
  RUN_TEST(test_a_second_bus_off_is_handled_again);
  RUN_TEST(test_stopped_on_purpose_needs_nothing);
  RUN_TEST(test_bus_off_at_time_zero_still_records_a_time);
  RUN_TEST(test_reset_forgets_everything);
  RUN_TEST(test_frame_conversion_keeps_extended_data_frames);
  RUN_TEST(test_frame_conversion_masks_the_id_and_allows_empty);
  RUN_TEST(test_frame_conversion_drops_what_dronecan_never_uses);
  return UNITY_END();
}
