#pragma once
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <WiFiMulti.h>
#include <mbedtls/md.h>
#include <mbedtls/base64.h>
#include <sys/time.h>
#include <time.h>
#include <memory>
#include <utility>
#include <vector>
#include "exchange_parse.h"
#include "exchanges.h"
#include "equity.h"

extern const uint8_t sdkRoots[] asm("_binary_x509_crt_bundle_start");
static WiFiMulti networks;
// A single byte encodes the last working profile (bit 4) and channel.
static uint8_t lastRoute;
static uint32_t joinStarted;
static bool directJoin;

static bool startStation() {
    Preferences prefs;
    if (prefs.begin("wifi-route", true)) {
        lastRoute = prefs.getUChar("last", 0);
        prefs.end();
    }
    const bool backup = (lastRoute & 16) && *cfg.ssid2;
    const uint8_t channel = lastRoute & 15;
    WiFi.persistent(false);
    if (!WiFi.mode(WIFI_STA) || !networks.addAP(cfg.ssid, cfg.pass)) return false;
    if (*cfg.ssid2 && !networks.addAP(cfg.ssid2, cfg.pass2)) return false;
    WiFi.begin(backup ? cfg.ssid2 : cfg.ssid, backup ? cfg.pass2 : cfg.pass,
               channel <= 14 ? channel : 0);
    joinStarted = millis();
    directJoin = true;
    configTime(0, 0, "pool.ntp.org", "time.cloudflare.com");
    return true;
}

static void rememberRoute() {
    const uint8_t route = WiFi.channel() | ((*cfg.ssid2 && WiFi.SSID() == cfg.ssid2) ? 16 : 0);
    if (route == lastRoute) return;
    lastRoute = route;
    Preferences prefs;
    if (prefs.begin("wifi-route", false)) {
        prefs.putUChar("last", route);
        prefs.end();
    }
}

static SemaphoreHandle_t lockState;

struct ExState {
    String equity, err; uint32_t equityAt = 0, stamp = 0;
    bool used = false;
    std::shared_ptr<const Frame> frame;  // never changed after it is published, so the screen shares it
};
static ExState exState[EX_COUNT];              // guarded by lockState
static String wifiState = "Connecting Wi-Fi";  // guarded by lockState
static unsigned fetching = EX_COUNT;  // guarded by lockState
static uint32_t revision = 0;                  // guarded by lockState; bumped on every visible change

static const uint32_t LIVE_MS = 3000;          // pause between updates of the exchange on the screen
static const uint32_t REFRESH_MS = 15000;      // the other exchanges, and everything while the screen is off
static const uint32_t RETRY_MS = 15000;        // after an error
static const uint32_t LIMIT_MS = 60000;        // after "too many requests"
static volatile unsigned shown = 0;            // exchange on the screen
static volatile bool screenOff = false;
static TaskHandle_t worker = nullptr;
static const uint32_t STALE_MS = 60000;        // data older than this is marked STALE

static void setWifiState(const String &s) {
    xSemaphoreTake(lockState, portMAX_DELAY);
    if (wifiState != s) { wifiState = s; ++revision; }
    xSemaphoreGive(lockState);
}

typedef std::vector<std::pair<String, String>> Headers;

static bool hmac(const String &secret, const String &message, unsigned char out[32]) {
    return !mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256),
        (const unsigned char *)secret.c_str(), secret.length(),
        (const unsigned char *)message.c_str(), message.length(), out);
}
static String hmacHex(const String &secret, const String &message) {
    unsigned char bytes[32];
    char hex[65];
    if (!hmac(secret, message, bytes)) return "";
    for (size_t i = 0; i < 32; ++i) snprintf(hex + 2 * i, 3, "%02x", bytes[i]);
    return String(hex);
}
static String hmacBase64(const String &secret, const String &message) {
    unsigned char bytes[32], out[64];
    size_t len = 0;
    if (!hmac(secret, message, bytes)) return "";
    if (mbedtls_base64_encode(out, sizeof out - 1, &len, bytes, sizeof bytes)) return "";
    out[len] = 0;
    return String((const char *)out);
}
static String encoded(const String &s) {
    String out;
    for (size_t i = 0; i < s.length(); ++i) {
        unsigned char c = s[i];
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') out += char(c);
        else { char hex[4]; snprintf(hex, sizeof hex, "%%%02X", (unsigned)c); out += hex; }
    }
    return out;
}
static uint64_t nowMs() {
    timeval tv{};
    gettimeofday(&tv, nullptr);
    return (uint64_t)tv.tv_sec * 1000 + tv.tv_usec / 1000;
}
static String msText() {
    char b[24];
    snprintf(b, sizeof b, "%llu", (unsigned long long)nowMs());
    return String(b);
}
static String isoText() {  // 2020-12-08T09:08:57.715Z
    const uint64_t ms = nowMs();
    time_t s = (time_t)(ms / 1000);
    struct tm t{};
    gmtime_r(&s, &t);
    char b[32];
    snprintf(b, sizeof b, "%04d-%02d-%02dT%02d:%02d:%02d.%03uZ", t.tm_year + 1900, t.tm_mon + 1, t.tm_mday,
        t.tm_hour, t.tm_min, t.tm_sec, (unsigned)(ms % 1000));
    return String(b);
}

// Bound the decoded body even for chunked replies without a Content-Length.
class ReplyBuffer : public Stream {
public:
    explicit ReplyBuffer(String &out) : body(out) {}
    static constexpr size_t limit = 32768;
    bool tooLarge = false;
    size_t write(uint8_t byte) override { return write(&byte, 1); }
    size_t write(const uint8_t *bytes, size_t count) override {
        if (count > limit - body.length()) { tooLarge = true; return 0; }
        return body.concat(reinterpret_cast<const char *>(bytes), count) ? count : 0;
    }
    int available() override { return 0; }
    int read() override { return -1; }
    int peek() override { return -1; }
    void flush() override {}
private:
    String &body;
};

// A TLS handshake costs the ESP32 far more time than a request, so connections stay open between
// requests. Two are kept when there is memory for them, otherwise one.
struct Link {
    String host;
    std::unique_ptr<WiFiClientSecure> tls;
    std::unique_ptr<HTTPClient> http;
    uint32_t used = 0;
    void close() { http.reset(); tls.reset(); host = ""; }  // http refers to tls, so it goes first
};
static Link links[2];
static const uint32_t LINK_HEAP = 100000, LINK_BLOCK = 45000;  // free memory needed to open a second one
static void closeConnections() { for (auto &l : links) l.close(); }

static Link &linkFor(const String &host) {
    for (auto &l : links) if (l.http && l.host == host) return l;
    Link *pick = &links[0];
    for (auto &l : links) {
        if (!l.http) { pick = &l; break; }
        if (int32_t(l.used - pick->used) < 0) pick = &l;
    }
    pick->close();
    if (ESP.getFreeHeap() < LINK_HEAP || ESP.getMaxAllocHeap() < LINK_BLOCK) closeConnections();
    pick->tls.reset(new WiFiClientSecure);
    pick->tls->setCACertBundle(sdkRoots);
    pick->tls->setHandshakeTimeout(8);
    pick->http.reset(new HTTPClient);
    pick->http->setReuse(true);
    pick->http->setConnectTimeout(8000);
    pick->http->setTimeout(8000);
    pick->host = host;
    return *pick;
}

// One HTTPS request with certificate checking. Returns "" and fills `body` on success.
static String call(const String &url, const Headers &headers, const char *postBody, String &body) {
    const int from = url.indexOf("://") + 3, slash = url.indexOf('/', from);
    const String host = url.substring(from, slash);
    for (int attempt = 0;; ++attempt) {
        Link &l = linkFor(host);
        const bool reused = l.used && l.tls->connected();
        HTTPClient &http = *l.http;
        if (!http.begin(*l.tls, url)) { l.close(); return "HTTPS setup error"; }
        for (const auto &h : headers) http.addHeader(h.first, h.second);
        const int code = postBody ? http.POST(postBody) : http.GET();
        if (code < 0 && reused && !attempt) { l.close(); l.used = 0; continue; }  // the server had closed an idle connection
        if (code != 200) { l.close(); return String("HTTPS ") + code; }
        const int expected = http.getSize();
        if (expected > static_cast<int>(ReplyBuffer::limit)) { l.close(); return "Response too large"; }
        body = "";
        if (expected > 0) body.reserve(expected);
        ReplyBuffer reply(body);
        const int received = http.writeToStream(&reply);
        if (reply.tooLarge || received < 0 || (expected >= 0 && received != expected)) {
            l.close();
            return reply.tooLarge ? "Response too large" : "Incomplete reply";
        }
        http.end();  // keeps the connection when the server allows it
        l.used = millis() | 1;
        return "";
    }
}

static String bybitGet(const Creds &c, const String &path, const String &query, String &body) {
    const String ts = msText();
    const String sig = hmacHex(c.secret, ts + c.key + "5000" + query);
    if (!sig.length()) return "Signing error";
    return call("https://api.bybit.com" + path + "?" + query,
        {{"X-BAPI-API-KEY", c.key}, {"X-BAPI-SIGN", sig}, {"X-BAPI-TIMESTAMP", ts}, {"X-BAPI-RECV-WINDOW", "5000"}},
        nullptr, body);
}

static String binanceGet(const Creds &c, const String &path, String &body) {
    const String query = "recvWindow=5000&timestamp=" + msText();
    const String sig = hmacHex(c.secret, query);
    if (!sig.length()) return "Signing error";
    return call("https://fapi.binance.com" + path + "?" + query + "&signature=" + sig,
        {{"X-MBX-APIKEY", c.key}}, nullptr, body);
}

static String okxGet(const Creds &c, const String &path, String &body) {
    const String ts = isoText();
    const String sig = hmacBase64(c.secret, ts + "GET" + path);
    if (!sig.length()) return "Signing error";
    return call("https://www.okx.com" + path,
        {{"OK-ACCESS-KEY", c.key}, {"OK-ACCESS-SIGN", sig}, {"OK-ACCESS-TIMESTAMP", ts}, {"OK-ACCESS-PASSPHRASE", c.pass}},
        nullptr, body);
}

static String bitgetGet(const Creds &c, const String &path, const String &query, String &body) {
    const String ts = msText();
    const String sig = hmacBase64(c.secret, ts + "GET" + path + "?" + query);
    if (!sig.length()) return "Signing error";
    return call("https://api.bitget.com" + path + "?" + query,
        {{"ACCESS-KEY", c.key}, {"ACCESS-SIGN", sig}, {"ACCESS-TIMESTAMP", ts}, {"ACCESS-PASSPHRASE", c.pass},
         {"Content-Type", "application/json"}, {"locale", "en-US"}},
        nullptr, body);
}

static String fetchBybit(Frame &f, const Creds &c) {
    String cursor;
    double total = 0;
    for (unsigned pageNo = 0; pageNo < 64; ++pageNo) {
        String query = "category=linear&limit=20&settleCoin=USDT";
        if (cursor.length()) query += "&cursor=" + encoded(cursor);
        String body;
        String err = bybitGet(c, "/v5/position/list", query, body);
        if (err.length()) return err;
        std::string next;
        std::string error = readPage(body.c_str(), f, total, next);
        if (!error.empty()) return String(error.c_str());
        if (next.empty()) { f.total = formatMoney(total); return ""; }
        if (cursor == next.c_str() || next.size() > 1024) return "Cursor error";
        cursor = next.c_str();
    }
    return "Page limit";
}

static String fetchBinance(Frame &f, const Creds &c) {
    String body;
    String err = binanceGet(c, "/fapi/v3/positionRisk", body);
    if (err.length()) return err;
    double total = 0;
    std::string error = readBinance(body.c_str(), f, total);
    if (!error.empty()) return String(error.c_str());
    f.total = formatMoney(total);
    return "";
}

static String fetchOkx(Frame &f, const Creds &c) {
    const String path = "/api/v5/account/positions?instType=SWAP";
    String body;
    String err = okxGet(c, path, body);
    if (err.length()) return err;
    double total = 0;
    std::string error = readOkx(body.c_str(), f, total);
    if (!error.empty()) return String(error.c_str());
    f.total = formatMoney(total);
    return "";
}

static String fetchBitget(Frame &f, const Creds &c) {
    const String path = "/api/v2/mix/position/all-position";
    const String query = "marginCoin=USDT&productType=USDT-FUTURES";
    String body;
    String err = bitgetGet(c, path, query, body);
    if (err.length()) return err;
    double total = 0;
    std::string error = readBitget(body.c_str(), f, total);
    if (!error.empty()) return String(error.c_str());
    f.total = formatMoney(total);
    return "";
}

static String fetchHyperliquid(Frame &f, const Creds &c) {
    const String request = String("{\"type\":\"clearinghouseState\",\"user\":\"") + c.key + "\"}";
    String body;
    String err = call("https://api.hyperliquid.xyz/info", {{"Content-Type", "application/json"}}, request.c_str(), body);
    if (err.length()) return err;
    double total = 0;
    std::string error = readHyperliquid(body.c_str(), f, total);
    if (!error.empty()) return String(error.c_str());
    f.total = formatMoney(total);
    return "";
}

#include "markets_net.h"

static String fetchExchange(unsigned i, Frame &f, const Creds &c) {
    switch (i) {
        case (unsigned)Ex::Bybit: return fetchBybit(f, c);
        case (unsigned)Ex::Binance: return fetchBinance(f, c);
        case (unsigned)Ex::Okx: return fetchOkx(f, c);
        case (unsigned)Ex::Bitget: return fetchBitget(f, c);
        case (unsigned)Ex::Hyperliquid: return fetchHyperliquid(f, c);
        default: return fetchMarkets(Ex(i), f, c);
    }
}

#include "ota.h"

// Public quote only. No exchange credentials or account amounts leave the device here.
static String asUsdt(double amount, const char *quote) {
    if (!quote || amount == 0) return formatMoney(amount).c_str();
    struct Rate { double price = 0; uint32_t at = 0; };
    static Rate usd, usdc;
    Rate &rate = !strcmp(quote, "USD") ? usd : usdc;
    if (!rate.price || millis() - rate.at >= 60000) {
        String body;
        const String url = String("https://api.coinbase.com/v2/prices/USDT-") + quote + "/spot";
        double price;
        if (call(url, {}, nullptr, body).length() || !readSpot(body.c_str(), quote, price)) return "";
        rate.price = price;
        rate.at = millis();
    }
    double value = amount / rate.price;
    if (!std::isfinite(value)) return "";
    return String("~") + formatMoney(value).c_str();
}

static String fetchEquity(Ex ex, const Creds &c) {
    String body;
    const char *quote = nullptr;
    switch (ex) {
        case Ex::Bybit:
            if (bybitGet(c, "/v5/account/wallet-balance", "accountType=UNIFIED&coin=USDT", body).length()) return "";
            quote = "USD";
            break;
        case Ex::Okx:
            if (okxGet(c, "/api/v5/account/balance", body).length()) return "";
            quote = "USD";
            break;
        case Ex::Binance: {
            if (binanceGet(c, "/fapi/v1/multiAssetsMargin", body).length()) return "";
            JsonDoc mode(cJSON_Parse(body.c_str()), cJSON_Delete);
            auto multi = field(mode.get(), "multiAssetsMargin");
            if (!cJSON_IsBool(multi)) return "";
            if (cJSON_IsTrue(multi)) quote = "USD";
            if (binanceGet(c, "/fapi/v3/account", body).length()) return "";
            break;
        }
        case Ex::Bitget:
            if (bitgetGet(c, "/api/v2/mix/account/accounts", "productType=USDT-FUTURES", body).length()) return "";
            break;
        case Ex::Polymarket:
            if (call(String("https://data-api.polymarket.com/v2/value?user=") + c.key, {}, nullptr, body).length()) return "";
            quote = "USDC";
            break;
        case Ex::Kraken:
            if (krakenGet(c, "/api/v3/accounts", body).length()) return "";
            quote = "USD";
            break;
        case Ex::BingX:
            if (bingGet(c, "/openApi/swap/v3/user/balance", body).length()) return "";
            break;
        case Ex::Gate:
            if (gateGet(c, "/api/v4/futures/usdt/accounts", "", body).length()) return "";
            break;
        case Ex::WhiteBIT:
            if (whitePost(c, "/api/v4/collateral-account/summary", body).length()) return "";
            break;
        default: return "";
    }
    double amount;
    if (!readEquity(ex, body.c_str(), amount)) return "";
    return asUsdt(amount, quote);
}

// Fetch balances during the pause, with positions always taking priority.
static bool refreshEquity() {
    static unsigned next = 0;
    static uint32_t retryAt[EX_COUNT] = {};
    for (unsigned n = 0; n < EX_COUNT; ++n) {
        const unsigned i = next;
        next = (next + 1) % EX_COUNT;
        if (!exEnabled(i) || (retryAt[i] && int32_t(millis() - retryAt[i]) < 0)) continue;
        auto &state = exState[i]; // exchangeWorker is the only writer
        if (!state.used || state.err.length()) continue;
        String value;
        if (i == unsigned(Ex::Hyperliquid)) {
            if (state.frame->hasPerpValue) value = asUsdt(state.frame->perpValue, "USDC");
        } else value = fetchEquity(Ex(i), cfg.ex[i]);
        retryAt[i] = millis() + (value.length() ? 30000 : 180000);
        xSemaphoreTake(lockState, portMAX_DELAY);
        state.equity = value;
        state.equityAt = millis();
        ++revision;
        xSemaphoreGive(lockState);
        return true;
    }
    return false;
}

// Requests the positions of one exchange and publishes the result. False after an error.
static bool refreshPositions(unsigned i) {
    xSemaphoreTake(lockState, portMAX_DELAY);
    fetching = i;
    xSemaphoreGive(lockState);
    auto fresh = std::make_shared<Frame>();
    const String err = fetchExchange(i, *fresh, cfg.ex[i]);
    xSemaphoreTake(lockState, portMAX_DELAY);
    fetching = EX_COUNT;
    if (err.length()) {
        if (exState[i].err != err) { exState[i].err = err; ++revision; }
    } else {
        exState[i].frame = std::move(fresh);
        exState[i].used = true;
        exState[i].stamp = millis();
        exState[i].err = "";
        ++revision;
    }
    xSemaphoreGive(lockState);
    return !err.length();
}

// Background task: keeps Wi-Fi up, refreshes the exchange on the screen every few seconds and the
// others in between, and checks for a firmware update after the first round and then every few hours.
static void exchangeWorker(void *) {
    static uint32_t dueAt[EX_COUNT] = {};   // 0 = not requested yet
    uint32_t lastCheck = 0, equityAt = 0;
    bool checked = false;
    for (;;) {
        if (WiFi.status() != WL_CONNECTED) {
            closeConnections();
            if (directJoin && millis() - joinStarted < 4000) { delay(40); continue; }
            if (directJoin) WiFi.disconnect(false, false);
            directJoin = false;
            if (networks.run(5000) != WL_CONNECTED) {
                setWifiState("No Wi-Fi"); delay(1000); continue;
            }
        }
        directJoin = false;
        rememberRoute();
        if (time(nullptr) < 1700000000) { setWifiState("Syncing clock"); delay(100); continue; }
        setWifiState("Wi-Fi");

        auto due = [](unsigned i) { return exEnabled(i) && (!dueAt[i] || int32_t(millis() - dueAt[i]) >= 0); };
        const unsigned front = shown;
        unsigned pick = due(front) ? front : EX_COUNT;
        bool allTried = true;
        for (unsigned i = 0; i < EX_COUNT; ++i) {
            if (!exEnabled(i)) continue;
            allTried = allTried && dueAt[i];
            if (pick == front || !due(i)) continue;
            if (pick == EX_COUNT || !dueAt[i] || (dueAt[pick] && int32_t(dueAt[i] - dueAt[pick]) < 0)) pick = i;
        }
        if (pick < EX_COUNT) {
            const bool ok = refreshPositions(pick);
            const uint32_t pause = ok ? (pick == shown && !screenOff ? LIVE_MS : REFRESH_MS)
                                      : exState[pick].err == "HTTPS 429" ? LIMIT_MS : RETRY_MS;
            dueAt[pick] = (millis() + pause) | 1;
        } else if (allTried && (!checked || millis() - lastCheck >= OTA_CHECK_MS)) {
            checked = true; lastCheck = millis();
            otaCheck();
        } else if (allTried && millis() - equityAt >= 2000) {
            refreshEquity();
            equityAt = millis();
        }
        // The screen wakes the task when another exchange is opened: that one is refreshed right away.
        if (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(60))) {
            const unsigned now = shown;
            if (dueAt[now] && exState[now].used && !exState[now].err.length() && millis() - exState[now].stamp >= LIVE_MS) dueAt[now] = millis() | 1;
        }
    }
}
