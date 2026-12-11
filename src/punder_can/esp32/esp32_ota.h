// esp32_ota.h
// ESP-IDF OTA for firmware update over CAN: Esp32OtaSink (where Updatee
// writes the image) and Esp32BootState (what ImageConfirmer asks at boot),
// with the update marker in NVS. Thin: the logic is in updatee.h and
// image_confirmer.h. Compiled only for ESP-IDF targets (ESP_PLATFORM).
//
// A board that updates over CAN must build with bootloader rollback on
// (CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE); without it the sink refuses every
// update. It must also stop Arduino confirming a new image at boot, with
// PUNDERCAN_DEFER_OTA_CONFIRM() at namespace scope in one .cpp file, so
// ImageConfirmer decides.
#pragma once

#if defined(ESP_PLATFORM)

#include <esp_ota_ops.h>
#include <sdkconfig.h>

#include "punder_can/image_confirmer.h"
#include "punder_can/updatee.h"

// Overrides Arduino-ESP32's weak hook (C linkage, in esp32-hal-misc.c), so
// initArduino() leaves a pending image for ImageConfirmer.
#define PUNDERCAN_DEFER_OTA_CONFIRM() \
  extern "C" bool verifyRollbackLater(void) { return true; }

namespace punder_can {

class Esp32OtaSink : public FirmwareSink {
public:
  const char *unusableReason() const override;
  uint32_t capacity() const override;
  bool begin(uint32_t size) override;
  bool write(uint32_t offset, const uint8_t *data, uint16_t len) override;
  bool finish(uint8_t sourceNode) override;
  void abort() override;
  void restart() override;

private:
  const esp_partition_t *fPart = nullptr;
  esp_ota_handle_t fHandle = 0;
  bool fOpen = false;
  uint32_t fWritten = 0;
};

class Esp32BootState : public BootState {
public:
  bool pendingVerify() override;
  bool markerForRunning(uint8_t *sourceNode) override;
  void clearMarker() override;
  void confirm() override;
  void rollback() override;
};

}  // namespace punder_can

#endif  // ESP_PLATFORM
