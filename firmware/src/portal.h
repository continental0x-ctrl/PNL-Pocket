#pragma once
#include <Preferences.h>
#include <memory>
#include <new>
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <qrcode.h>
#include "exchanges.h"
#include "display.h"
#include "page.h"

struct Creds { char key[129], secret[129], pass[129]; };  // Hyperliquid: key = wallet address
template<unsigned N> struct Profile {
    uint32_t magic;
    char ssid[33], pass[64], ssid2[33], pass2[64];
    Creds ex[N];
};
using Config = Profile<EX_COUNT>;
static const uint32_t PREVIOUS_MAGIC = 0x504E4C33;
static const uint32_t CONFIG_MAGIC = 0x504E4C34;  // changes whenever the layout above changes
static Config cfg{};
static WebServer portal(80);
static DNSServer portalDns;  // answers every name with our address, so phones open the page themselves
static uint32_t portalStarted;
static String token, portalInfo;
static const char PORTAL_URL[] = "http://192.168.4.1";

static String randomHex(unsigned digits) {
    String s;
    for (unsigned i = 0; i < digits; i += 8) { char hex[9]; snprintf(hex, sizeof hex, "%08lx", (unsigned long)esp_random()); s += hex; }
    return s;
}
static String randomDigits(unsigned n) {
    String s;
    while (s.length() < n) s += char('0' + esp_random() % 10);
    return s;
}
static bool exEnabled(unsigned i) {
    const Creds &c = cfg.ex[i];
    return *c.key && (EX_FIELDS[i] < 2 || *c.secret) && (EX_FIELDS[i] < 3 || *c.pass);
}
static bool loadConfig() {
    Preferences p;
    if (!p.begin("pocketwifi", true)) return false;
    // v0.8 stored only five credentials. The common prefix is byte-identical.
    const size_t n = p.getBytesLength("profile");
    const bool previous = n == sizeof(Profile<5>);
    const bool ok = (previous || n == sizeof cfg) && p.getBytes("profile", &cfg, n) == n;
    if (ok && previous && cfg.magic == PREVIOUS_MAGIC) {
        memset(cfg.ex + 5, 0, sizeof(Creds) * (EX_COUNT - 5));
        cfg.magic = CONFIG_MAGIC;
    } else if (previous) cfg.magic = 0;
    p.end();
    if (!ok || cfg.magic != CONFIG_MAGIC) { cfg = Config{}; return false; }
    return true;
}
static bool storeConfig(const Config &c) {
    Preferences p;
    if (!p.begin("pocketwifi", false)) return false;
    bool ok = p.putBytes("profile", &c, sizeof c) == sizeof c;
    p.end();
    return ok;
}

template<size_t N> static bool field(const String &name, char (&out)[N], bool trim) {
    String s = portal.arg(name);
    if (trim) s.trim();
    if (s.length() >= N) return false;
    for (size_t i = 0; i < s.length(); ++i) if ((uint8_t)s[i] < 32) return false;
    s.toCharArray(out, N);
    return true;
}
static void fail(const String &message) {
    portal.send(400, "text/plain; charset=utf-8", message);
}
static bool validAddress(const char *a) {
    if (strlen(a) != 42 || a[0] != '0' || (a[1] != 'x' && a[1] != 'X')) return false;
    for (int i = 2; i < 42; ++i) if (!isxdigit((unsigned char)a[i])) return false;
    return true;
}
static void submit() {
    if (portal.hostHeader() != "192.168.4.1" || portal.arg("token") != token) { portal.send(403); return; }
    // Keep the expanded profile off the 8 KiB Arduino loop stack.
    std::unique_ptr<Config> pending(new (std::nothrow) Config{});
    if (!pending) { portal.send(503); return; }
    Config &next = *pending;
    next.magic = CONFIG_MAGIC;
    if (!field("ssid", next.ssid, false) || !field("pass", next.pass, false) ||
        !field("ssid2", next.ssid2, false) || !field("pass2", next.pass2, false)) {
        fail("У полях Wi-Fi є недопустимі символи або надто довгий текст."); return;
    }
    if (!*next.ssid || strlen(next.pass) < 8) { fail("Wi-Fi: вкажи назву мережі та пароль (мінімум 8 символів)."); return; }
    if (*next.ssid2 ? strlen(next.pass2) < 8 : *next.pass2 != 0) {
        fail("Резервна мережа: вкажи і назву, і пароль (мінімум 8 символів), або залиш обидва поля порожніми."); return;
    }
    unsigned enabled = 0;
    for (unsigned i = 0; i < EX_COUNT; ++i) {
        Creds &c = next.ex[i];
        if (!field("k" + String(i), c.key, true) || !field("s" + String(i), c.secret, true) ||
            !field("p" + String(i), c.pass, true)) {
            fail(String(EX_NAMES[i]) + ": недопустимі символи або надто довгий текст."); return;
        }
        const unsigned filled = (*c.key ? 1 : 0) + (*c.secret && EX_FIELDS[i] >= 2 ? 1 : 0) + (*c.pass && EX_FIELDS[i] >= 3 ? 1 : 0);
        if (!filled) { c = Creds{}; continue; }
        if (filled < EX_FIELDS[i]) { fail(String(EX_NAMES[i]) + ": заповни всі поля цієї біржі або залиш усі порожніми."); return; }
        if (EX_FIELDS[i] == 1 && !validAddress(c.key)) {
            fail(String(EX_NAMES[i]) + ": адреса має мати 42 символи й починатися з 0x."); return;
        }
        if (EX_FIELDS[i] < 2) *c.secret = 0;
        if (EX_FIELDS[i] < 3) *c.pass = 0;
        ++enabled;
    }
    if (!enabled) { fail("Підключи хоча б одну біржу (заповни її поля)."); return; }
    if (!storeConfig(next)) { portal.send(500, "text/plain; charset=utf-8", "Не вдалося зберегти налаштування."); return; }
    portal.send(200, "text/plain; charset=utf-8", "OK");
    delay(600);
    ESP.restart();
}

static String jsonText(const String &s) {
    String out = "\"";
    for (size_t i = 0; i < s.length(); ++i) {
        const unsigned char c = s[i];
        if (c == '"' || c == '\\') { out += '\\'; out += char(c); }
        else if (c < 32) { char u[8]; snprintf(u, sizeof u, "\\u%04x", c); out += u; }
        else out += char(c);
    }
    return out + "\"";
}
// Networks nearby, strongest first and without repeats, for the list on the page.
static String nearbyNetworks() {
    WiFi.mode(WIFI_STA);
    const int found = WiFi.scanNetworks();  // about 2-3 seconds; results come sorted by signal
    String out;
    for (int i = 0, listed = 0; i < found && listed < 12; ++i) {
        const String name = WiFi.SSID(i);
        bool repeat = !name.length() || WiFi.encryptionType(i) == WIFI_AUTH_OPEN;
        for (int k = 0; k < i && !repeat; ++k) repeat = WiFi.SSID(k) == name;
        if (repeat) continue;
        if (listed++) out += ',';
        out += "{\"s\":" + jsonText(name) + ",\"r\":" + WiFi.RSSI(i) + "}";
    }
    WiFi.scanDelete();
    return out;
}
static void makeCode(const char *text) {
    esp_qrcode_config_t config = ESP_QRCODE_CONFIG_DEFAULT();
    config.max_qrcode_version = 5;
    config.display_func = [](esp_qrcode_handle_t q) {
        ui.code.size = std::min(41, esp_qrcode_get_size(q));
        for (int y = 0; y < ui.code.size; ++y) {
            ui.code.rows[y] = 0;
            for (int x = 0; x < ui.code.size; ++x) if (esp_qrcode_get_module(q, x, y)) ui.code.rows[y] |= 1ULL << x;
        }
    };
    ui.code.size = 0;
    esp_qrcode_generate(&config, text);
}
static void portalCode() {
    if (ui.joined) makeCode(PORTAL_URL);
    else makeCode(("WIFI:T:WPA;S:" + ui.apName + ";P:" + ui.apPass + ";;").c_str());
}
static bool startPortal() {
    WiFi.persistent(false);
    const String nets = nearbyNetworks();
    WiFi.mode(WIFI_AP);
    ui.apPass = randomDigits(8).c_str();
    ui.apName = ("PNL-" + randomHex(8).substring(0, 2)).c_str();  // short, so the QR code stays coarse
    for (char &c : ui.apName) c = toupper(c);
    if (!WiFi.softAP(ui.apName.c_str(), ui.apPass.c_str(), 1, 0, 1)) return false;
    token = randomHex(32);
    portalInfo = "{\"token\":\"" + token + "\",\"nets\":[" + nets + "]}";
    portalCode();
    auto ours = [] { return portal.hostHeader() == "192.168.4.1"; };
    portal.on("/", HTTP_GET, [ours] {
        if (!ours()) { portal.sendHeader("Location", String(PORTAL_URL) + "/"); portal.send(302); return; }
        portal.sendHeader("Cache-Control", "no-store");
        portal.sendHeader("Content-Encoding", "gzip");
        portal.sendHeader("Content-Security-Policy", "default-src 'none'; style-src 'unsafe-inline'; script-src 'unsafe-inline'; img-src data:; font-src 'self'; connect-src 'self'; form-action 'none'; base-uri 'none'; frame-ancestors 'none'");
        portal.send_P(200, "text/html; charset=utf-8", reinterpret_cast<const char *>(pageGz), sizeof pageGz);
    });
    portal.on("/onest.woff2", HTTP_GET, [] {
        portal.sendHeader("Cache-Control", "max-age=3600");
        portal.send_P(200, "font/woff2", reinterpret_cast<const char *>(pageFont), sizeof pageFont);
    });
    portal.on("/info", HTTP_GET, [ours] {
        if (!ours()) { portal.send(403); return; }
        portal.sendHeader("Cache-Control", "no-store");
        portal.send(200, "application/json; charset=utf-8", portalInfo);
    });
    portal.on("/save", HTTP_POST, [] { submit(); });
    portal.onNotFound([] { portal.sendHeader("Location", String(PORTAL_URL) + "/"); portal.send(302); });
    portal.begin();
    portalDns.setErrorReplyCode(DNSReplyCode::NoError);
    portalDns.start(53, "*", WiFi.softAPIP());
    portalStarted = millis();
    return true;
}
