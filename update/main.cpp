#include <Arduino.h>
#include <TFT_eSPI.h>
#include "frame.h"
#include "brand.h"
#include "ui.h"
#include "portal.h"
#include "exchange_net.h"
#include "battery.h"

TFT_eSPI lcd;
// Compact Bybit wordmark, RGB565 on the black header.
static const uint16_t bybitLogo[9][27] = {
    {0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0820, 0xf480, 0xb360, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000},
    {0x632c, 0x6b6d, 0x6b6d, 0x738e, 0x39e7, 0x0000, 0x6b6d, 0x39c7, 0x0000, 0x0000, 0x4228, 0x630c, 0x3186, 0x738e, 0x6b6d, 0x738e, 0x630c, 0x0000, 0x0820, 0xf4a0, 0xa2e0, 0x4249, 0x7bef, 0x73ae, 0x73ae, 0x7bcf, 0x738e},
    {0xffff, 0xffff, 0xffff, 0xffff, 0xef5d, 0x39e7, 0xffff, 0xb5b6, 0x0861, 0x0841, 0xce59, 0xf79e, 0x7bcf, 0xffff, 0xffff, 0xffff, 0xffff, 0x8c71, 0x0820, 0xfca1, 0x9a80, 0x94f4, 0xffff, 0xffff, 0xffff, 0xffff, 0xf7be},
    {0xf77e, 0xd6ba, 0x0000, 0x8430, 0xffff, 0x52aa, 0x5acb, 0xffff, 0x8430, 0x8410, 0xffff, 0x632c, 0x630c, 0xffdf, 0x4a69, 0x0020, 0xf79e, 0xef5d, 0x0820, 0xf480, 0xab40, 0x0841, 0x10a2, 0xbdd7, 0xef5d, 0x18c3, 0x1082},
    {0xef7d, 0xf79e, 0xb596, 0xdefb, 0xce79, 0x1082, 0x0020, 0xb596, 0xffff, 0xffff, 0xad55, 0x0841, 0x632c, 0xffff, 0xce59, 0xbdf7, 0xf77d, 0x4a8a, 0x0820, 0xf480, 0xab20, 0x0000, 0x0000, 0xb5b6, 0xef5d, 0x0000, 0x0000},
    {0xef7d, 0xf7be, 0xb596, 0xdefb, 0xd69a, 0x2124, 0x0000, 0x10a2, 0xef5d, 0xd6db, 0x1082, 0x0000, 0x738e, 0xffff, 0xc638, 0xb5b6, 0xf79e, 0x5acb, 0x0820, 0xf480, 0xab20, 0x0000, 0x0000, 0xbdb6, 0xef7d, 0x0840, 0x0000},
    {0xf7be, 0xd6ba, 0x0000, 0x73ae, 0xffff, 0x73ae, 0x0000, 0x0000, 0xdedb, 0xbdd7, 0x0000, 0x0000, 0x6b4d, 0xffff, 0x3186, 0x0000, 0xf7be, 0xe73c, 0x1040, 0xf480, 0xb340, 0x0000, 0x0000, 0xbdd7, 0xef5d, 0x0020, 0x0000},
    {0xef7d, 0xf79e, 0xad34, 0xd6ba, 0xffdf, 0x6b4d, 0x0000, 0x0000, 0xdefb, 0xc618, 0x0000, 0x0000, 0x6b6d, 0xffff, 0xc5f7, 0xad55, 0xffdf, 0xc659, 0x0840, 0xe420, 0xab20, 0x0000, 0x0000, 0xbdd7, 0xef7d, 0x0020, 0x0000},
    {0xef7d, 0xffff, 0xffff, 0xffff, 0xa534, 0x0861, 0x0020, 0x0000, 0xdefb, 0xbdf7, 0x0000, 0x0000, 0x6b6d, 0xffff, 0xffff, 0xffff, 0xe73c, 0x18e3, 0x0000, 0x1880, 0x1060, 0x0000, 0x0000, 0xb5b6, 0xef5c, 0x0020, 0x0000}
};

static void drawBybitLogo() {
    for (int y = 0; y < 9; ++y) {
        for (int x = 0; x < 27; ++x) {
            lcd.drawPixel(x, 4 + y, bybitLogo[y][x]);
        }
    }
}

enum class Mode { Run, Setup, Failed };
static Mode mode = Mode::Run;
static unsigned enabledList[EX_COUNT], enabledCount = 0;
static unsigned cur = 0, selected = 0;  // cur: position in enabledList
static bool asleep = false, detail = false;
static const uint32_t DOUBLE_PRESS_MS = 400;
static const unsigned PAGE_ROWS = 5;  // positions shown at once; UP/DOWN scroll through the rest

struct Button {
    explicit Button(uint8_t p) : pin(p) {}
    uint8_t pin; bool raw = false, down = false; unsigned long changed = 0, started = 0;
    // Returns 1 for a short press and 2 for a long press, at the moment of release.
    int poll() {
        bool pressed = digitalRead(pin) == LOW; unsigned long now = millis();
        if (raw != pressed) { raw = pressed; changed = now; }
        if (raw == down || now - changed < 30) return 0;
        down = raw; if (down) { started = now; return 0; }
        return now - started >= 700 ? 2 : 1;
    }
};
// Physical buttons. RESET is the hardware reset button. UP must stay on GPIO35: holding it while the
// device starts opens the setup, and holding GPIO0 at start would put the chip into flashing mode.
static const uint8_t PIN_DOWN = 0, PIN_UP = 35;
static Button btnDown{PIN_DOWN}, btnUp{PIN_UP};

// Turns raw short/long presses into single, double and long clicks.
struct Clicker {
    bool pending = false; uint32_t at = 0;
    // Returns 0 nothing, 1 single click, 2 double click, 3 long press.
    int feed(int raw, uint32_t now) {
        if (raw == 2) { pending = false; return 3; }
        if (raw == 1) { if (pending) { pending = false; return 2; } pending = true; at = now; return 0; }
        if (pending && now - at > DOUBLE_PRESS_MS) { pending = false; return 1; }
        return 0;
    }
};
static Clicker clickDown, clickUp;

static uint16_t color(const std::string &n) { return n[0] == '-' ? TFT_RED : TFT_GREEN; }

static void paintSplash(const char *line) {
    lcd.fillScreen(TFT_BLACK);
    lcd.fillRect(12, 10, 4, 4, MINT);
    lcd.setTextColor(MUTED); lcd.drawString("CONTINENTAL0X", 22, 8, 1);
    lcd.drawFastHLine(12, 25, 216, 0x2945);
    lcd.drawBitmap(12, 37, brand, 64, 52, MINT);
    lcd.setTextColor(MINT); lcd.drawString("WELCOME TO", 85, 38, 2);
    lcd.setTextColor(TFT_WHITE); lcd.drawString("PNL Pocket", 85, 60, 4);
    lcd.drawFastHLine(12, 100, 216, 0x2945);
    lcd.setTextColor(MUTED); lcd.drawCentreString(line, 120, 108, 2);
}

// A problem as the person sees it: a short title (max 8 characters, fits the header next to an icon)
// and one line of advice. The raw error text stays available as a small grey code.
struct Problem { const char *title, *hint; };
static Problem problemFor(const String &s) {
    if (s == "No Wi-Fi") return {"No Wi-Fi", "Check Wi-Fi name/password"};
    if (s == "Syncing clock") return {"Clock", "Needs internet access"};
    if (s == "Connecting Wi-Fi") return {"Wi-Fi", "Please wait..."};
    if (s.startsWith("HTTPS 401") || s.startsWith("HTTPS 403")) return {"Bad key", "Check API key and rights"};
    if (s.startsWith("HTTPS 429")) return {"Too fast", "Too many requests, wait"};
    if (s.startsWith("HTTPS 451")) return {"Blocked", "Blocked in your country"};
    if (s.startsWith("HTTPS 5")) return {"Down", "Exchange problem, retrying"};
    if (s.startsWith("HTTPS -") || s == "HTTPS setup error") return {"No link", "Connection or TLS problem"};
    if (s.startsWith("HTTPS")) return {"Error", "Unexpected reply, retrying"};
    for (unsigned i = 0; i < EX_COUNT; ++i)  // "Bybit 10003": the exchange answered with an error code
        if (s.startsWith(String(EX_NAMES[i]) + " ")) return {"Rejected", "Check key rights, expiry, IP"};
    if (s == "Response too large") return {"Too big", "Reply too large, retrying"};
    if (s == "Signing error" || s == "Unknown exchange") return {"Error", "Internal error, press RESET"};
    return {"Bad data", "Bad reply, retrying"};
}

static const uint16_t WARN = 0xFD20;  // orange
// Small warning triangle with an exclamation mark, 13x11 pixels.
static void drawWarn(int x, int y) {
    lcd.fillTriangle(x + 6, y, x, y + 10, x + 12, y + 10, WARN);
    lcd.drawFastVLine(x + 6, y + 4, 3, TFT_BLACK);
    lcd.drawPixel(x + 6, y + 8, TFT_BLACK);
}

// Battery icon, 24x11 pixels, with the percentage to its left (a bolt instead while on USB power / full).
static void drawBattery(int x, int y) {
    if (battery.percent < 0) return;
    const uint16_t c = battery.charging ? MINT : battery.percent >= 30 ? TFT_GREEN : battery.percent >= 15 ? WARN : TFT_RED;
    lcd.drawRect(x, y, 22, 11, TFT_LIGHTGREY); lcd.fillRect(x + 22, y + 3, 2, 5, TFT_LIGHTGREY);
    const int w = battery.charging ? 18 : (18 * battery.percent + 50) / 100;
    if (w > 0) lcd.fillRect(x + 2, y + 2, w, 7, c);
    if (battery.charging) {
        lcd.drawLine(x + 12, y + 2, x + 8, y + 6, TFT_BLACK); lcd.drawLine(x + 8, y + 6, x + 13, y + 6, TFT_BLACK);
        lcd.drawLine(x + 13, y + 6, x + 9, y + 9, TFT_BLACK);
    } else {
        lcd.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
        lcd.drawRightString((String(battery.percent) + "%").c_str(), x - 3, y + 2, 1);
    }
}

// Shown while there is no data yet and Wi-Fi is not ready.
static void paintStatus(const String &state) {
    drawFrame(lcd, "WI-FI");
    lcd.fillCircle(19, 50, 5, state == "No Wi-Fi" ? TFT_RED : MINT);  // red = not connected
    lcd.setTextColor(TFT_WHITE); lcd.drawString(state.c_str(), 32, 36, 4);
    lcd.setTextColor(MUTED); lcd.drawString(problemFor(state).hint, 12, 72, 2);
    lcd.drawFastHLine(12, 100, 216, RULE);
    lcd.drawCentreString("Setup: hold UP + RESET", 120, 108, 2);
}

static void paintExchange(unsigned e, const ExState &v, bool stale, unsigned pos, unsigned total) {
    lcd.fillScreen(TFT_BLACK);
    lcd.setTextColor(TFT_LIGHTGREY);
    if (e == (unsigned)Ex::Bybit) drawBybitLogo(); else lcd.drawString(EX_NAMES[e], 0, 1, 2);
    const bool showErr = v.used && v.err.length();  // problem while old data is still on screen
    if (showErr) { drawWarn(100, 3); lcd.drawString(problemFor(v.err).title, 116, 1, 2); }
    else if (stale) lcd.drawString("STALE", 118, 1, 2);
    else if (total > 1) lcd.drawString((String(pos + 1) + "/" + String(total)).c_str(), 118, 1, 2);
    if (!v.used) {
        if (v.err.length()) {
            const Problem p = problemFor(v.err);
            drawWarn(0, 34);
            lcd.setTextColor(TFT_WHITE); lcd.drawString(p.title, 20, 30, 4);
            lcd.setTextColor(MUTED); lcd.drawString(p.hint, 0, 74, 2);
            lcd.drawString(v.err.c_str(), 0, 98, 1);  // raw code for support
        } else {
            lcd.setTextColor(TFT_WHITE); lcd.drawString("Loading...", 0, 30, 4);
            lcd.setTextColor(MUTED); lcd.drawString("Getting your positions", 0, 74, 2);
        }
        if (total > 1) { lcd.setTextColor(MUTED); lcd.drawString("DOWN x2: next exchange", 0, 119, 2); }
        return;
    }
    const Frame &data = v.frame;
    lcd.drawRightString((String(data.count) + " OPEN").c_str(), 239, 1, 2);
    if (detail && !data.rows.empty()) {
        const Row &r = data.rows[selected];
        lcd.drawString(r.symbol.c_str(), 0, 26, 2);
        lcd.drawString(r.side == "L" ? "LONG" : "SHORT", 0, 49, 2);
        lcd.setTextColor(color(r.pnl)); lcd.drawString(r.pnl.c_str(), 0, 73, 4);
        lcd.setTextColor(TFT_LIGHTGREY); lcd.drawString(EX_UNITS[e], 0, 106, 2);
        return;
    }
    lcd.setTextColor(color(data.total)); lcd.drawString(data.total.c_str(), 0, 19, 4);
    lcd.setTextColor(TFT_LIGHTGREY); lcd.drawRightString(EX_UNITS[e], 239, 25, 2);
    drawBattery(172, 24);
    if (v.utc) {
        char utcText[12] = ""; struct tm utc{}; gmtime_r(&v.utc, &utc); strftime(utcText, sizeof utcText, "%H:%M:%SZ", &utc);
        lcd.setTextColor(TFT_LIGHTGREY, TFT_BLACK); lcd.drawRightString(utcText, 239, 40, 1);
    }
    lcd.setTextColor(TFT_LIGHTGREY);
    if (data.rows.empty()) lcd.drawString("No open positions", 0, 61, 2);
    const unsigned first = (selected / PAGE_ROWS) * PAGE_ROWS;
    const unsigned last = first + PAGE_ROWS < data.rows.size() ? first + PAGE_ROWS : data.rows.size();
    if (data.rows.size() > PAGE_ROWS) {
        lcd.setTextColor(MUTED, TFT_BLACK);
        lcd.drawString(("PAGE " + String(first / PAGE_ROWS + 1) + "/" + String((data.rows.size() + PAGE_ROWS - 1) / PAGE_ROWS)).c_str(), 122, 40, 1);
        lcd.setTextColor(TFT_LIGHTGREY);
    }
    for (unsigned i = first; i < last; ++i) {
        const Row &r = data.rows[i]; int y = 48 + (i - first) * 17;
        lcd.setTextColor(TFT_WHITE); lcd.drawString(i == selected ? ">" : " ", 0, y, 2);
        std::string label = r.symbol;
        if (label.size() > 4 && label.substr(label.size() - 4) == "USDT") label.resize(label.size() - 4);
        lcd.drawString(label.substr(0, 11).c_str(), 12, y, 2);
        lcd.drawString(r.side == "L" ? "LONG" : "SHORT", 99, y, 2);
        lcd.setTextColor(color(r.pnl)); lcd.drawRightString(r.pnl.c_str(), 239, y, 2);
    }
    // The problem itself is shown in the header (icon + short title). With no rows there is room for advice.
    if (showErr && data.rows.empty()) { lcd.setTextColor(MUTED); lcd.drawString(problemFor(v.err).hint, 0, 80, 2); }
}

static void paintUpdate(int percent) {
    drawFrame(lcd, "UPDATE");
    lcd.setTextColor(MUTED); lcd.drawString("Updating firmware", 12, 34, 2);
    lcd.setTextColor(TFT_WHITE); lcd.drawString((String(percent) + "%").c_str(), 12, 54, 4);
    lcd.drawRect(12, 86, 216, 8, MUTED);
    lcd.fillRect(14, 88, (212 * percent) / 100, 4, MINT);
    lcd.drawFastHLine(12, 100, 216, RULE);
    lcd.drawCentreString("Do not unplug the device", 120, 108, 2);
}
// Short message (update check result) over the bottom line.
static void paintNotice(const String &text) {
    lcd.fillRect(0, 117, 240, 18, TFT_BLACK);
    lcd.setTextColor(TFT_GREEN, TFT_BLACK); lcd.drawString(text.c_str(), 0, 119, 2);
}

// Buttons (RESET restarts the device):
//   DOWN: click = next position (pages turn by themselves), double click = next exchange, long press = check for a firmware update
//   UP:   click = previous position, double click = position details, long press = display off
// Any button wakes the display.
static void deviceLoop() {
    static uint32_t seen = UINT32_MAX;
    static bool wasStale = false, wasNotice = false;
    const uint32_t now = millis();
    bool dirty = false, selectNext = false, selectPrev = false;
    const int rawDown = btnDown.poll(), rawUp = btnUp.poll();
    if ((rawDown || rawUp) && asleep) {
        asleep = false; digitalWrite(TFT_BL, HIGH); dirty = true;
        clickDown = Clicker{}; clickUp = Clicker{};
    } else {
        const int down = clickDown.feed(rawDown, now), up = clickUp.feed(rawUp, now);
        if (down == 1) selectNext = true;
        else if (down == 2 && enabledCount > 1) { cur = (cur + 1) % enabledCount; selected = 0; detail = false; dirty = true; }
        else if (down == 3) { otaSetNotice("Checking for update..."); otaNow = true; }
        if (up == 1) selectPrev = true;
        else if (up == 2) { detail = !detail; dirty = true; }
        else if (up == 3) { asleep = true; digitalWrite(TFT_BL, LOW); }
    }
    if (batteryPoll(now)) dirty = true;
    const unsigned e = enabledList[cur];
    ExState view; String state, notice; bool anyUsed = false, stale = false, copied = false;
    int progress = -1;
    xSemaphoreTake(lockState, portMAX_DELAY);
    if (seen != revision) { seen = revision; dirty = true; }
    stale = exState[e].used && ((int32_t)(millis() - exState[e].stamp) >= (int32_t)STALE_MS || WiFi.status() != WL_CONNECTED);
    if (stale != wasStale) { wasStale = stale; dirty = true; }
    const bool noticeOn = otaNotice.length() && (int32_t)(millis() - otaNoticeAt) < 4000;
    if (noticeOn != wasNotice) { wasNotice = noticeOn; dirty = true; }
    if (dirty || selectNext || selectPrev) {
        view = exState[e]; state = wifiState; copied = true; progress = otaProgress;
        if (noticeOn) notice = otaNotice;
        for (unsigned i = 0; i < EX_COUNT; ++i) anyUsed = anyUsed || exState[i].used;
    }
    xSemaphoreGive(lockState);
    if (copied) {
        const size_t rowCount = view.frame.rows.size();
        if (selectNext && rowCount) { selected = (selected + 1) % rowCount; dirty = true; }
        if (selectPrev && rowCount) { selected = (selected + rowCount - 1) % rowCount; dirty = true; }
        if (selected >= view.frame.rows.size()) selected = 0;
        if (dirty && !asleep) {
            if (progress >= 0) paintUpdate(progress);
            else {
                if (!anyUsed && state != "Wi-Fi") paintStatus(state);
                else paintExchange(e, view, stale, cur, enabledCount);
                if (notice.length()) paintNotice(notice);
            }
        }
    }
    delay(10);
}

void setup() {
    otaBootGuard();  // falls back to the previous firmware if a new one keeps restarting
    pinMode(PIN_DOWN, INPUT_PULLUP); pinMode(PIN_UP, INPUT);
    lcd.init(); lcd.setRotation(1); pinMode(TFT_BL, OUTPUT); digitalWrite(TFT_BL, HIGH);
    paintSplash("Starting...  v" FW_VERSION);
    const bool forceSetup = digitalRead(PIN_UP) == LOW;
    delay(900);
    const bool configured = loadConfig();
    for (unsigned i = 0; configured && i < EX_COUNT; ++i) if (exEnabled(i)) enabledList[enabledCount++] = i;
    if (!configured || !enabledCount || (forceSetup && digitalRead(PIN_UP) == LOW)) {
        mode = Mode::Setup; startPortal(lcd); return;
    }
    WiFi.persistent(false); WiFi.mode(WIFI_STA);
    networks.addAP(cfg.ssid, cfg.pass); if (*cfg.ssid2) networks.addAP(cfg.ssid2, cfg.pass2);
    configTime(0, 0, "pool.ntp.org", "time.cloudflare.com");
    lockState = xSemaphoreCreateMutex();
    if (!lockState || xTaskCreate(exchangeWorker, "Exchanges", 20480, nullptr, 1, nullptr) != pdPASS) {
        mode = Mode::Failed;
        drawMessage(lcd, "ERROR", "Out of memory.", "Press RESET.");
        return;
    }
    paintStatus(wifiState);
}

void loop() {
    otaMarkGoodWhenStable();
    if (mode == Mode::Setup) {
        portal.handleClient();
        if (millis() - portalStarted > 600000) {
            WiFi.softAPdisconnect(true);
            drawMessage(lcd, "SETUP", "Setup time is over.", "RESET, then hold UP 2 sec");
            for (;;) delay(1000);
        }
        delay(2); return;
    }
    if (mode == Mode::Failed) { delay(1000); return; }
    deviceLoop();
}
