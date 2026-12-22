#pragma once
// Decisions behind "switch the device off". No Arduino code in here, so checks/power_core_test.cpp
// can run it on a PC.
#include <stdint.h>

enum class Action { None, Previous, Next, Exchange, Power, Hold };
// A tap acts the moment the button is released. A quick second tap of "down" then means "next exchange"
// and a quick third tap of "up" means "switch off"; nothing waits for a possible extra tap.
struct Gesture {
    static constexpr uint32_t GAP = 420, HOLD = 700;
    uint32_t started = 0, released = 0;
    unsigned taps = 0;
    bool pressed = false, held = false;
    Action update(bool up, bool down, uint32_t now) {
        if (!pressed && taps && now - released >= GAP) taps = 0;
        if (down && !pressed) {
            pressed = true;
            started = now;
            held = false;
        }
        if (pressed && !held && now - started >= HOLD) {
            held = true;
            taps = 0;
            pressed = down;
            return Action::Hold;
        }
        if (pressed && !down) {
            pressed = false;
            if (held) return Action::None;
            released = now;
            if (++taps == (up ? 3u : 2u)) {
                taps = 0;
                return up ? Action::Power : Action::Exchange;
            }
            return up ? Action::Previous : Action::Next;
        }
        return Action::None;
    }
};

// Decides when an empty battery means "switch off". update() is called once per battery reading
// (every 5 seconds) and returns true after POLLS readings in a row that all show an empty battery.
// One low reading is not enough: Wi-Fi bursts make the voltage dip for a moment.
struct LowBatteryGuard {
    static const uint8_t POLLS = 3;  // about 10 seconds after the display first shows 0%
    uint8_t lowInARow = 0;
    bool update(bool empty) {
        if (!empty) { lowInARow = 0; return false; }
        if (lowInARow < 255) ++lowInARow;
        return lowInARow >= POLLS;
    }
};
