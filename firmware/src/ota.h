#pragma once
// Over-the-air updates from the public GitHub repository (see version.h for the address).
// Included by exchange_net.h, after `call`, `lockState`, `revision` and `sdkRoots` are declared.
#include <Preferences.h>
#include <Update.h>
#include <esp_ota_ops.h>
#include "ota_core.h"
#include "ota_key.h"
#include "version.h"

static const uint32_t OTA_CHECK_MS = 6UL * 3600UL * 1000UL;  // automatic check every 6 hours
static const uint32_t OTA_GOOD_MS = 45000;                   // a new version must run this long to be "good"
static const uint8_t OTA_MAX_TRIES = 3;                      // boots allowed before falling back
static int otaProgress = -1;       // -1 idle, 0..100 while downloading; guarded by lockState
static String otaNotice;           // short message for the screen; guarded by lockState
static uint32_t otaNoticeAt = 0;   // guarded by lockState

static void otaSetNotice(const String &s) {
    xSemaphoreTake(lockState, portMAX_DELAY);
    otaNotice = s; otaNoticeAt = millis(); ++revision;
    xSemaphoreGive(lockState);
}
static void otaSetProgress(int p) {
    xSemaphoreTake(lockState, portMAX_DELAY);
    if (otaProgress != p) { otaProgress = p; ++revision; }
    xSemaphoreGive(lockState);
}

// Call first thing in setup(). After an update the new version must prove itself; if it keeps
// restarting before it is marked good, the device switches back to the previous version.
static void otaBootGuard() {
    Preferences p;
    if (!p.begin("ota", false)) return;
    if (p.getUChar("pend", 0)) {
        const uint8_t tries = p.getUChar("tries", 0) + 1;
        p.putUChar("tries", tries);
        if (tries > OTA_MAX_TRIES) {
            const String prev = p.getString("prev", "");
            p.putString("bad", p.getString("target", ""));
            p.putUChar("pend", 0); p.putUChar("tries", 0);
            const esp_partition_t *part = prev.length()
                ? esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_ANY, prev.c_str()) : nullptr;
            if (part && esp_ota_set_boot_partition(part) == ESP_OK) { p.end(); ESP.restart(); }
        }
    }
    p.end();
}
// Call regularly from loop(): after OTA_GOOD_MS of uptime the running version counts as good.
static void otaMarkGoodWhenStable() {
    static bool done = false;
    if (done || millis() < OTA_GOOD_MS) return;
    done = true;
    Preferences p;
    if (!p.begin("ota", false)) return;
    if (p.getUChar("pend", 0)) { p.putUChar("pend", 0); p.putUChar("tries", 0); }
    p.end();
}

static bool otaFail(const char *why) { otaSetProgress(-1); otaSetNotice(String("Не оновлено: ") + why); return false; }

// Checks the manifest and installs a newer, correctly signed version. Never throws away the
// running version: the new image goes to the other slot and is activated only after verification.
static void otaCheck() {
    if (!*OTA_PUBLIC_KEY) return;
    String text;
    if (call(String(OTA_BASE_URL) + "manifest.json", Headers(), nullptr, text).length()) return;
    Manifest m; std::string error;
    if (!parseManifest(text.c_str(), m, error)) return;
    if (!versionNewer(m.version.c_str(), FW_VERSION)) return;
    Preferences p;
    if (p.begin("ota", true)) { const bool bad = p.getString("bad", "") == m.version.c_str(); p.end(); if (bad) return; }

    closeConnections();  // the download needs the memory
    otaSetProgress(0);
    WiFiClientSecure tls;
    tls.setCACertBundle(sdkRoots);
    tls.setHandshakeTimeout(8);
    HTTPClient http;
    http.setConnectTimeout(8000);
    http.setTimeout(15000);
    if (!http.begin(tls, String(OTA_BASE_URL) + m.file.c_str())) { otaFail("мережа"); return; }
    if (http.GET() != 200) { http.end(); otaFail("завантаження"); return; }
    const int len = http.getSize();
    if (len <= 0 || (unsigned long)len != m.size) { http.end(); otaFail("розмір"); return; }
    if (!Update.begin(len)) { http.end(); otaFail("немає місця"); return; }

    mbedtls_md_context_t md;
    mbedtls_md_init(&md);
    if (mbedtls_md_setup(&md, mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), 0) ||
        mbedtls_md_starts(&md)) {
        mbedtls_md_free(&md); Update.abort(); http.end(); otaFail("пам’ять"); return;
    }
    uint8_t *buf = (uint8_t *)malloc(1024);
    WiFiClient *stream = http.getStreamPtr();
    int got = 0, shown = 0;
    uint32_t lastData = millis();
    bool writeOk = buf != nullptr;
    while (writeOk && got < len) {
        const size_t avail = stream->available();
        if (avail) {
            size_t n = avail < 1024 ? avail : 1024;
            if ((int)n > len - got) n = len - got;
            n = stream->readBytes(buf, n);
            if (!n || Update.write(buf, n) != n) { writeOk = false; break; }
            if (mbedtls_md_update(&md, buf, n)) { writeOk = false; break; }
            got += n; lastData = millis();
            const int pct = (int)((int64_t)got * 100 / len);
            if (pct != shown) { shown = pct; otaSetProgress(pct); }
        } else {
            if (!http.connected() || millis() - lastData > 15000) break;
            delay(5);
        }
    }
    unsigned char hash[32];
    if (mbedtls_md_finish(&md, hash)) writeOk = false;
    mbedtls_md_free(&md);
    free(buf);
    http.end();
    if (!writeOk || got != len) { Update.abort(); otaFail("завантаження"); return; }
    if (!verifyRelease(OTA_PUBLIC_KEY, m.version, hash, m.sig)) { Update.abort(); otaFail("підпис"); return; }

    if (p.begin("ota", false)) {
        p.putString("prev", esp_ota_get_running_partition()->label);
        p.putString("target", m.version.c_str());
        p.putUChar("pend", 1); p.putUChar("tries", 0);
        p.end();
    }
    if (!Update.end(true)) {
        if (p.begin("ota", false)) { p.putUChar("pend", 0); p.end(); }
        otaFail("запис"); return;
    }
    otaSetProgress(100);
    otaSetNotice(String("Запускаю v") + m.version.c_str());
    delay(2000);
    ESP.restart();
}
