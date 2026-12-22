#include <Arduino.h>
#include <esp_sleep.h>
#include "display.h"
#include "problems.h"
#include "portal.h"
#include "exchange_net.h"
#include "battery.h"
#include "power_core.h"

enum class Mode { Run, Setup, Failed };
static Mode mode = Mode::Run;
static unsigned enabledList[EX_COUNT], enabledCount = 0;
static unsigned cur = 0;  // position in enabledList
static bool asleep = false;
static History history[EX_COUNT];
static const uint8_t PIN_DOWN = 0, PIN_UP = 35;

struct Button {
    explicit Button(uint8_t pin) : pin(pin) {}
    uint8_t pin;
    bool raw = false, down = false;
    uint32_t changed = 0;
    Gesture gesture;
    Action poll(uint32_t now) {
        const bool level = digitalRead(pin) == LOW;
        if (raw != level) { raw = level; changed = now; }
        if (now - changed >= 18) down = level;
        return gesture.update(pin == PIN_UP, down, now);
    }
};
static Button btnDown(PIN_DOWN), btnUp(PIN_UP);

// Runs the animation for `ms`; used where the main loop is not running yet or any more.
static void play(uint32_t ms) {
    uint32_t last = millis();
    for (const uint32_t start = last; last - start < ms;) {
        const uint32_t now = millis();
        display.fade(now - last);
        last = now;
        ui.update(now);
        display.render();
        delay(1);
    }
}
static void message(const char *title, const char *line1, const char *line2) {
    ui.title = title; ui.line1 = line1; ui.line2 = line2; ui.notice = "";
    ui.show(Scene::Message);
    display.light(true);
}
static void failed(const char *title, const char *line) {
    mode = Mode::Failed;
    message(title, line, "Натисни Reset");
    play(700);
}

[[noreturn]] static void sleepDevice() {
    display.sleep();
    batteryEnd();
    while (digitalRead(PIN_UP) == LOW) delay(10);
    esp_sleep_enable_ext1_wakeup(1ULL << PIN_UP, ESP_EXT1_WAKEUP_ALL_LOW);
    esp_deep_sleep_start();
}
[[noreturn]] static void powerOff(const char *title, const char *line1, const char *line2) {
    if (!asleep) {
        message(title, line1, line2);
        play(1100);
        display.light(false);
        play(260);
    }
    sleepDevice();
}

// EXT1 is the first press. Wait for two more before starting the LCD or Wi-Fi.
static bool confirmWake() {
    Gesture taps;
    const uint32_t start = millis();
    while (digitalRead(PIN_UP) == LOW) {
        if (millis() - start >= Gesture::HOLD) return false;
        delay(5);
    }
    taps.taps = 1;
    taps.released = millis();
    uint32_t changed = millis();
    bool raw = false, down = false;
    while (millis() - start < 4000) {
        const uint32_t now = millis();
        const bool level = digitalRead(PIN_UP) == LOW;
        if (level != raw) { raw = level; changed = now; }
        if (now - changed >= 18) down = raw;
        const Action a = taps.update(true, down, now);
        if (a == Action::Power) return true;
        if (a == Action::Hold || (!taps.pressed && !taps.taps && !raw)) return false;
        delay(4);
    }
    return false;
}

static bool otaBusy() {
    xSemaphoreTake(lockState, portMAX_DELAY);
    const bool busy = otaProgress >= 0;
    xSemaphoreGive(lockState);
    return busy;
}
// Tells the worker which exchange is visible, so it is refreshed first.
static void announce() {
    shown = enabledList[cur];
    screenOff = asleep;
    if (worker) xTaskNotifyGive(worker);
}

// Copies what the screen needs from the worker. `slide` = the exchange has just been switched.
static void readState(uint32_t now, bool slide) {
    static uint32_t sampled[EX_COUNT] = {}, busySince = 0;
    const unsigned e = enabledList[cur];
    Board b;
    b.ex = e; b.pos = cur; b.total = enabledCount; b.history = &history[e];
    String state, err;
    bool anyUsed = false;
    int progress;
    xSemaphoreTake(lockState, portMAX_DELAY);
    for (unsigned i = 0; i < EX_COUNT; ++i) {
        const ExState &s = exState[i];
        if (!s.used) continue;
        anyUsed = true;
        if (s.stamp != sampled[i] && (!history[i].n || s.stamp - sampled[i] >= 10000)) {
            sampled[i] = s.stamp;
            history[i].add(strtof(s.frame->total.c_str(), nullptr));
        }
    }
    const ExState &s = exState[e];
    b.used = s.used; b.frame = s.frame;
    if (s.used) {
        b.age = (millis() - s.stamp) / 1000;
        b.stale = b.age >= STALE_MS / 1000 || WiFi.status() != WL_CONNECTED;
    }
    if (s.equity.length() && millis() - s.equityAt < 120000) b.equity = s.equity.c_str();
    state = wifiState;
    err = state != "Wi-Fi" ? state : s.err;
    if (fetching != e) busySince = 0;
    else if (!busySince) busySince = now | 1;
    progress = otaProgress;
    ui.notice = otaNotice.length() && millis() - otaNoticeAt < 4000 ? otaNotice.c_str() : "";
    xSemaphoreGive(lockState);

    b.refreshing = busySince && now - busySince > 400;  // quick updates need no signal
    if (err.length()) {
        const Problem p = problemFor(err.c_str());
        b.errTitle = p.title; b.errHint = p.hint; b.errCode = err.c_str();
    }
    ui.power.percent = battery.percent; ui.power.charging = battery.charging;
    if (slide) ui.change(b); else ui.board = b;

    if (progress >= 0) { ui.percent = progress; ui.show(Scene::Update); }
    else if (!anyUsed && state != "Wi-Fi") {
        ui.trouble = state == "No Wi-Fi";
        ui.title = b.errTitle; ui.line1 = b.errHint;
        ui.show(Scene::Network);
    } else ui.show(Scene::Board);
}

static void deviceLoop() {
    static uint32_t seen = UINT32_MAX, lastRead = 0, last = 0;
    const uint32_t now = millis(), dt = last ? now - last : 0;
    last = now;
    const Action down = btnDown.poll(now), up = btnUp.poll(now);
    bool dirty = false, slide = false;
    if (up == Action::Power && !otaBusy()) powerOff("Вимикаюся", "Щоб увімкнути, натисни", "кнопку «Вгору» тричі");
    if (asleep) {
        if (up == Action::Hold || down == Action::Hold) { asleep = false; dirty = true; announce(); }
    } else if (down == Action::Hold) {
        asleep = true; display.light(false); announce();
    } else if (up == Action::Hold) {
        ui.detail = !ui.detail; dirty = true;
    } else if (down == Action::Exchange && enabledCount > 1) {
        cur = (cur + 1) % enabledCount; slide = true; announce();
    } else {
        const unsigned count = ui.board.used && ui.board.frame ? ui.board.frame->rows.size() : 0;
        const bool next = down == Action::Next || down == Action::Exchange, previous = up == Action::Previous;
        if (count && (next || previous)) {
            ui.selected = positionPage(count, ui.selected, next, previous).selected;
            dirty = true;
        }
    }
    if (batteryPoll(now)) dirty = true;
    if (battery.empty && !otaBusy()) powerOff("Батарея розряджена", "Заряди девайс і натисни", "кнопку «Вгору» тричі");

    xSemaphoreTake(lockState, portMAX_DELAY);
    const bool news = seen != revision;
    seen = revision;
    xSemaphoreGive(lockState);
    if (news || dirty || slide || now - lastRead >= 250) { lastRead = now; dirty = true; readState(now, slide); }

    const bool moving = ui.update(now);
    if (asleep && !display.lit()) { delay(10); return; }
    if (moving || dirty) display.render();
    if (!asleep) display.light(true);
    const bool fading = display.fade(dt);
    delay(moving || fading ? 1 : 6);
}

static bool startNetworkWorker() {
    if (!startStation()) { failed("Wi-Fi", "Wi-Fi не запустився"); return false; }
    lockState = xSemaphoreCreateMutex();
    shown = enabledList[0];
    // Core 0 belongs to the network, core 1 to the picture: encryption never holds up a frame.
    if (!lockState || xTaskCreatePinnedToCore(exchangeWorker, "Exchanges", 20480, nullptr, 1, &worker, 0) != pdPASS) {
        failed("Пам’ять", "Забракло пам’яті");
        return false;
    }
    return true;
}

void setup() {
    pinMode(PIN_DOWN, INPUT_PULLUP); pinMode(PIN_UP, INPUT);
    const bool wokeFromOff = esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_EXT1;
    if (wokeFromOff && !confirmWake()) sleepDevice();
    otaBootGuard();
    batteryBegin();
    if (!display.begin()) { mode = Mode::Failed; return; }
    if (wokeFromOff && batteryEmptyNow()) powerOff("Батарея порожня", "Заряди девайс і натисни", "кнопку «Вгору» тричі");
    const bool setupHeld = !wokeFromOff && digitalRead(PIN_UP) == LOW;
    const bool configured = loadConfig();
    for (unsigned i = 0; configured && i < EX_COUNT; ++i) if (exEnabled(i)) enabledList[enabledCount++] = i;
    // On a normal boot the worker joins Wi-Fi and fetches data during the splash.
    if (enabledCount && !setupHeld && !startNetworkWorker()) return;
    ui.show(Scene::Splash);
    display.light(true);
    play(1500);
    if (!enabledCount || (setupHeld && digitalRead(PIN_UP) == LOW)) {
        mode = Mode::Setup;
        message("Налаштування", "Шукаю мережі Wi-Fi", "поруч із девайсом");
        play(500);
        if (!startPortal()) { failed("Налаштування", "Точка доступу не запустилась"); return; }
        ui.show(Scene::Setup);
        play(100);
        return;
    }
    if (setupHeld) startNetworkWorker();
}

static void setupLoop() {
    static uint32_t checked = 0;
    portalDns.processNextRequest();
    portal.handleClient();
    const uint32_t now = millis();
    if (now - checked >= 400) {
        checked = now;
        const bool joined = WiFi.softAPgetStationNum() > 0;
        if (joined != ui.joined) { ui.joined = joined; portalCode(); display.render(); }
    }
    if (now - portalStarted > 600000) {
        portal.stop(); portalDns.stop();
        WiFi.softAPdisconnect(true);
        message("Час вийшов", "Щоб повторити, тримай", "«Вгору» й натисни Reset");
        play(700);
        mode = Mode::Failed;
    }
    delay(2);
}

void loop() {
    if (mode != Mode::Failed) otaMarkGoodWhenStable();
    if (mode == Mode::Setup) setupLoop();
    else if (mode == Mode::Failed) delay(1000);
    else deviceLoop();
}
