#pragma once
#include <Arduino.h>
#include "power_core.h"

// Battery level estimated from the cell voltage. The TTGO T-Display feeds the battery through a
// 1:2 divider (2 x 100k) to GPIO34, so the cell voltage is twice what the pin sees.
static const uint8_t PIN_BATTERY = 34;
// Feeds the divider. On USB it is powered anyway, on battery this pin has to be high (LilyGO FactoryTest).
static const uint8_t PIN_BATTERY_POWER = 14;
static void batteryBegin() { pinMode(PIN_BATTERY_POWER, OUTPUT); digitalWrite(PIN_BATTERY_POWER, HIGH); }
static void batteryEnd() { digitalWrite(PIN_BATTERY_POWER, LOW); }  // saves current in deep sleep

struct BatteryState {
    int percent = -1;       // -1 = no battery found
    bool charging = false;  // voltage is at the top of the range: USB power and/or a full cell
    bool empty = false;     // 0% for several readings in a row: the device should switch itself off
};
static BatteryState battery;

// Rough Li-Po discharge curve (millivolts -> percent), linear between the points.
static int batteryPercent(int mv) {
    static const int T[][2] = {{3300, 0}, {3650, 15}, {3750, 35}, {3850, 55}, {4000, 80}, {4150, 100}};
    if (mv <= T[0][0]) return 0;
    for (int i = 1; i < 6; ++i)
        if (mv <= T[i][0])
            return T[i - 1][1] + (T[i][1] - T[i - 1][1]) * (mv - T[i - 1][0]) / (T[i][0] - T[i - 1][0]);
    return 100;
}

// The percentage as shown on the screen (steps of 5%).
static int batteryShown(int mv) { return (batteryPercent(mv) + 2) / 5 * 5; }

// One quick reading right after the device was switched off by an empty battery and woken by a button:
// true if the cell is still empty (then the device goes straight back to sleep instead of restarting
// in a loop on a dying battery).
static bool batteryEmptyNow() {
    uint32_t sum = 0;
    for (int i = 0; i < 16; ++i) sum += analogReadMilliVolts(PIN_BATTERY);
    const int mv = (int)(sum / 16.0f * 2.0f);
    return mv >= 3000 && batteryShown(mv) == 0;
}

// Call from loop(). Measures every 5 seconds (16 readings averaged, then smoothed).
// Returns true when what the screen shows has changed.
static bool batteryPoll(uint32_t now) {
    static uint32_t next = 0;
    static float avg = 0;
    static bool started = false, charging = false;
    static LowBatteryGuard guard;
    if (started && (int32_t)(now - next) < 0) return false;
    next = now + 5000;
    uint32_t sum = 0;
    for (int i = 0; i < 16; ++i) sum += analogReadMilliVolts(PIN_BATTERY);
    const float mv = sum / 16.0f * 2.0f;
    avg = started ? avg * 0.8f + mv * 0.2f : mv;
    started = true;
    charging = charging ? avg >= 4120 : avg >= 4180;  // hysteresis, so the icon does not flicker
    BatteryState s;
    if (avg >= 3000) {  // below 3.0 V nothing sensible is connected to the pin
        s.percent = batteryShown((int)avg);
        s.charging = charging;
        s.empty = guard.update(s.percent == 0 && !charging);
    } else {
        guard.update(false);
    }
    const bool changed = s.percent != battery.percent || s.charging != battery.charging;
    battery = s;
    return changed;
}
