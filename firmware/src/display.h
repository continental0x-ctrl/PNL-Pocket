#pragma once
// Pushes the strips drawn by Ui to the panel. While one strip travels over SPI by DMA the next one is
// being drawn, and strips that did not change are not sent at all.
#include <TFT_eSPI.h>
#include <esp_heap_caps.h>
#include "ui.h"

static const uint8_t PIN_LIGHT = 4, LIGHT_CHANNEL = 7;
static TFT_eSPI lcd;
static Ui ui;

class Display {
public:
    bool begin() {
        pinMode(PIN_LIGHT, OUTPUT); digitalWrite(PIN_LIGHT, LOW);
        lcd.init(); lcd.setRotation(1); lcd.fillScreen(TFT_BLACK);
        for (auto &b : strips) {
            b = static_cast<uint16_t *>(heap_caps_malloc(SCREEN_W * STRIP_H * 2, MALLOC_CAP_DMA));
            if (!b) return false;
        }
        if (!lcd.initDMA()) return false;
        lcd.setSwapBytes(true);
        lcd.startWrite();  // the panel is the only device on this bus
        ledcSetup(LIGHT_CHANNEL, 12000, 8);
        ledcAttachPin(PIN_LIGHT, LIGHT_CHANNEL);
        return ready = true;
    }
    void render() {
        if (!ready) return;
        Canvas c;
        for (int i = 0; i < COUNT; ++i) {
            uint16_t *b = strips[turn];
            c.begin(b, i * STRIP_H, STRIP_H);
            ui.draw(c);
            const uint32_t h = hash(b);
            if (sent[i] && h == hashes[i]) continue;
            hashes[i] = h; sent[i] = true;
            lcd.pushImageDMA(0, i * STRIP_H, SCREEN_W, STRIP_H, b);  // waits for the previous strip
            turn ^= 1;
        }
    }
    void light(bool on, bool now = false) { goal = on ? 255 : 0; if (now) { level = goal; apply(); } }
    bool lit() const { return level > 0; }
    // Soft fade of the backlight; call from the loop.
    bool fade(uint32_t dt) {
        if (level == goal) return false;
        const int step = std::max<int>(1, dt * 255 / 220);
        level = goal > level ? std::min(goal, level + step) : std::max(goal, level - step);
        apply();
        return true;
    }
    void sleep() {
        if (ready) {
            lcd.dmaWait(); lcd.endWrite();
            lcd.writecommand(TFT_DISPOFF); lcd.writecommand(TFT_SLPIN);
            ledcDetachPin(PIN_LIGHT);
        }
        pinMode(PIN_LIGHT, OUTPUT); digitalWrite(PIN_LIGHT, LOW);
    }
private:
    static constexpr int COUNT = SCREEN_H / STRIP_H;
    uint16_t *strips[2] = {};
    uint32_t hashes[COUNT] = {};
    bool sent[COUNT] = {}, ready = false;
    int turn = 0, level = 0, goal = 0;
    void apply() { ledcWrite(LIGHT_CHANNEL, level * level / 255); }
    static uint32_t hash(const uint16_t *p) {
        const uint32_t *w = reinterpret_cast<const uint32_t *>(p);
        uint32_t h = 2166136261u;
        for (int i = 0; i < SCREEN_W * STRIP_H / 2; ++i) h = (h ^ w[i]) * 16777619u, h ^= h >> 15;
        return h;
    }
};
static Display display;
