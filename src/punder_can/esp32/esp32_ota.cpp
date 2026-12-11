// esp32_ota.cpp -- see esp32_ota.h.
#include "punder_can/esp32/esp32_ota.h"

#if defined(ESP_PLATFORM)

#include <esp_system.h>
#include <nvs.h>

namespace punder_can {

namespace {

// The update marker: which slot was written over CAN, and by whom.
struct Marker {
  uint32_t magic;
  uint32_t slotAddress;  // esp_partition_t::address of the new image's slot
  uint8_t sourceNode;
};
constexpr uint32_t kMarkerMagic = 0x50434d31;  // "PCM1"
constexpr const char *kNamespace = "pundercan";
constexpr const char *kKey = "updmark";

bool writeMarker(const Marker &m) {
  nvs_handle_t h;
  if (nvs_open(kNamespace, NVS_READWRITE, &h) != ESP_OK) return false;
  bool ok = nvs_set_blob(h, kKey, &m, sizeof(m)) == ESP_OK && nvs_commit(h) == ESP_OK;
  nvs_close(h);
  return ok;
}

bool readMarker(Marker *m) {
  nvs_handle_t h;
  if (nvs_open(kNamespace, NVS_READONLY, &h) != ESP_OK) return false;
  size_t len = sizeof(*m);
  bool ok = nvs_get_blob(h, kKey, m, &len) == ESP_OK && len == sizeof(*m) && m->magic == kMarkerMagic;
  nvs_close(h);
  return ok;
}

}  // namespace

// ---- Esp32OtaSink ---------------------------------------------------------------

const char *Esp32OtaSink::unusableReason() const {
#if defined(CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE) && CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE
  if (!esp_ota_get_next_update_partition(nullptr)) return "no OTA slot";
  return nullptr;
#else
  return "rollback disabled in this build";
#endif
}

uint32_t Esp32OtaSink::capacity() const {
  const esp_partition_t *p = esp_ota_get_next_update_partition(nullptr);
  return p ? p->size : 0;
}

bool Esp32OtaSink::begin(uint32_t size) {
  abort();
  fPart = esp_ota_get_next_update_partition(nullptr);
  if (!fPart || size > fPart->size) return false;
  // Sequential: erases sector by sector inside write(), between reads,
  // never the whole slot at once (seconds of silence on the bus).
  if (esp_ota_begin(fPart, OTA_WITH_SEQUENTIAL_WRITES, &fHandle) != ESP_OK) return false;
  fOpen = true;
  fWritten = 0;
  return true;
}

bool Esp32OtaSink::write(uint32_t offset, const uint8_t *data, uint16_t len) {
  if (!fOpen || offset != fWritten) return false;
  if (esp_ota_write(fHandle, data, len) != ESP_OK) return false;
  fWritten += len;
  return true;
}

bool Esp32OtaSink::finish(uint8_t sourceNode) {
  if (!fOpen) return false;
  fOpen = false;
  // ESP-IDF's own check: segments, checksum and SHA-256.
  if (esp_ota_end(fHandle) != ESP_OK) return false;
  // The marker first: a power cut before the next line leaves the old image
  // running with a marker for the other slot, which the next boot clears.
  Marker m = {kMarkerMagic, fPart->address, sourceNode};
  if (!writeMarker(m)) return false;
  return esp_ota_set_boot_partition(fPart) == ESP_OK;
}

void Esp32OtaSink::abort() {
  if (fOpen) esp_ota_abort(fHandle);
  fOpen = false;
}

void Esp32OtaSink::restart() { esp_restart(); }

// ---- Esp32BootState -------------------------------------------------------------

bool Esp32BootState::pendingVerify() {
  esp_ota_img_states_t st;
  const esp_partition_t *running = esp_ota_get_running_partition();
  return running && esp_ota_get_state_partition(running, &st) == ESP_OK && st == ESP_OTA_IMG_PENDING_VERIFY;
}

bool Esp32BootState::markerForRunning(uint8_t *sourceNode) {
  Marker m;
  const esp_partition_t *running = esp_ota_get_running_partition();
  if (!running || !readMarker(&m) || m.slotAddress != running->address) return false;
  *sourceNode = m.sourceNode;
  return true;
}

void Esp32BootState::clearMarker() {
  nvs_handle_t h;
  if (nvs_open(kNamespace, NVS_READWRITE, &h) != ESP_OK) return;
  if (nvs_erase_key(h, kKey) == ESP_OK) nvs_commit(h);
  nvs_close(h);
}

void Esp32BootState::confirm() { esp_ota_mark_app_valid_cancel_rollback(); }

void Esp32BootState::rollback() { esp_ota_mark_app_invalid_rollback_and_reboot(); }

}  // namespace punder_can

#endif  // ESP_PLATFORM
