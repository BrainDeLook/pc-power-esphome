#include "pc_release.h"
#include "modulus.h"
#include "esphome/components/ota/ota_backend_esp8266.h"
#include "esphome/components/wifi/wifi_component.h"
#include "esphome/core/application.h"
#include "esphome/core/log.h"
#include <WiFiClientSecureBearSSL.h>
#include <ESP8266HTTPClient.h>
#include <bearssl/bearssl.h>
#include <cstring>
#include <StackThunk.h>

namespace esphome::pc_release {
static constexpr char TAG[] = "pc_release";
static constexpr char ROOT[] = "https://raw.githubusercontent.com/BrainDeLook/pc-power-esphome/ota/";
static constexpr uint32_t SIX_HOURS = 21600000;
struct SignedManifest {
  Manifest data;
  uint8_t signature[256];
};

// BearSSL RSA verification needs the ESP8266 secondary stack.
extern "C" bool pc_verify_release(const SignedManifest &m) {
  br_sha256_context sha;
  uint8_t digest[32], signed_digest[32];
  br_sha256_init(&sha);
  br_sha256_update(&sha, &m.data, sizeof(m.data));
  br_sha256_out(&sha, digest);
  uint8_t exponent[] = {1, 0, 1};
  br_rsa_public_key key{const_cast<uint8_t *>(MODULUS), sizeof(MODULUS), exponent, sizeof(exponent)};
  if (!br_rsa_pkcs1_vrfy_get_default()(m.signature, sizeof(m.signature), BR_HASH_OID_SHA256, 32, &key, signed_digest) ||
      memcmp(digest, signed_digest, 32) != 0)
    return false;
  return memcmp(m.data.magic, "PCP1", 4) == 0 && m.data.version[0] && m.data.version[19] == 0 &&
         m.data.size > 0 && m.data.size <= 440320;
}

make_stack_thunk(pc_verify_release);
extern "C" bool thunk_pc_verify_release(const SignedManifest &m);

// No credentials are sent. The pinned release key authenticates both metadata
// and the compressed image independently of the HTTPS transport on ESP8266.
struct Download {
  BearSSL::WiFiClientSecure client;
  HTTPClient http;
  bool open(const char *file, uint32_t expected) {
    client.setInsecure();
    client.setBufferSizes(16384, 512);
    http.setTimeout(10000);
    http.useHTTP10(true);
    if (!http.begin(client, String(ROOT) + file)) return false;
    int status = http.GET();
    if (status != 200 || http.getSize() != int(expected)) {
      ESP_LOGW(TAG, "GET %s: %d length %d, heap %u", file, status, http.getSize(), ESP.getFreeHeap());
      return false;
    }
    return true;
  }
};

void Release::setup() {
  update_info_.current_version = ESPHOME_PROJECT_VERSION;
  update_info_.latest_version = update_info_.current_version;
  update_info_.title = "PC Power";
  state_ = update::UPDATE_STATE_NO_UPDATE;
  publish_state();
  set_timeout("poll", 60000, [this]() { check(); });
}

void Release::check() {
  if (busy_) return;
  busy_ = true;
  defer([this]() {
    const bool success = wifi::global_wifi_component->is_connected() && ready_->state && fetch_();
    busy_ = false;
    set_timeout("poll", success ? SIX_HOURS : 120000, [this]() { check(); });
  });
}

bool Release::fetch_() {
  SignedManifest m{};
  {
    Download req;
    if (!req.open("pcp1.idx", sizeof(m)) ||
        req.http.getStream().readBytes(reinterpret_cast<uint8_t *>(&m), sizeof(m)) != sizeof(m))
      return false;
  }
  stack_thunk_add_ref();
  const bool verified = stack_thunk_get_stack_top() && thunk_pc_verify_release(m);
  stack_thunk_del_ref();
  if (!verified) {
    ESP_LOGE(TAG, "Invalid release signature or format");
    return false;
  }
  ESP_LOGI(TAG, "Verified release %s (#%u)", m.data.version, m.data.sequence);
  if (m.data.sequence <= sequence_ || m.data.sequence < next_.sequence) return true;
  next_ = m.data;
  update_info_.latest_version = next_.version;
  update_info_.release_url = std::string("https://github.com/BrainDeLook/pc-power-esphome/releases/tag/v") + next_.version;
  update_info_.summary = "Устанавливайте при выключенном ПК. Оставьте дежурное питание карты.";
  state_ = update::UPDATE_STATE_AVAILABLE;
  publish_state();
  return true;
}

void Release::perform(bool force) {
  if (busy_ || state_ != update::UPDATE_STATE_AVAILABLE || next_.sequence <= sequence_) return;
  if (!idle_()) {
    ESP_LOGW(TAG, "PC is on or U2 is not ready");
    update_info_.summary = "Сначала выключите ПК и дождитесь готовности карты.";
    publish_state();
    return;
  }
  busy_ = true;
  state_ = update::UPDATE_STATE_INSTALLING;
  publish_state();
  set_timeout("install", 500, [this]() {
    if (idle_() && install_()) {
      App.safe_reboot();
      return;
    }
    ESP_LOGE(TAG, "Update cancelled");
    busy_ = false;
    state_ = update::UPDATE_STATE_AVAILABLE;
    publish_state();
  });
}

bool Release::install_() {
  char file[36];
  snprintf(file, sizeof(file), "pcp1-%u.bin.gz", next_.sequence);
  Download req;
  if (!req.open(file, next_.size)) return false;
  auto backend = ota::make_ota_backend();
  if (!backend || backend->begin(next_.size) != ota::OTA_RESPONSE_OK) return false;
  br_sha256_context sha;
  br_sha256_init(&sha);
  uint8_t buf[512];
  uint32_t start = millis();
  auto &stream = req.http.getStream();
  for (uint32_t left = next_.size; left > 0;) {
    const size_t n = std::min<size_t>(left, sizeof(buf));
    if (millis() - start > 100000 || stream.readBytes(buf, n) != n) {
      backend->abort();
      return false;
    }
    br_sha256_update(&sha, buf, n);
    if (backend->write(buf, n) != ota::OTA_RESPONSE_OK) {
      backend->abort();
      return false;
    }
    left -= n;
    yield();
  }
  uint8_t digest[32];
  br_sha256_out(&sha, digest);
  if (memcmp(digest, next_.digest, sizeof(digest)) != 0) {
    backend->abort();
    ESP_LOGE(TAG, "Release SHA-256 mismatch");
    return false;
  }
  return backend->end() == ota::OTA_RESPONSE_OK;
}
}  // namespace esphome::pc_release
