// Host-side check of the switch-off logic.
//   g++ -std=c++17 power_core_test.cpp -o power_core_test && ./power_core_test
#include "../firmware/src/power_core.h"
#include <cassert>
#include <iostream>
int main() {
    Gesture up, down;
    auto tap = [](Gesture &g, bool isUp, uint32_t t) {
        assert(g.update(isUp, true, t) == Action::None);
        return g.update(isUp, false, t+60);
    };
    assert(tap(up, true, 0) == Action::Previous);      // every tap acts at once
    assert(tap(up, true, 200) == Action::Previous);
    assert(tap(up, true, 400) == Action::Power);
    assert(up.update(true, false, 1000) == Action::None);
    assert(tap(down, false, 2000) == Action::Next);
    assert(tap(down, false, 2200) == Action::Exchange);
    assert(tap(down, false, 2400) == Action::Next);    // the pair is used up
    assert(down.update(false, false, 3000) == Action::None);
    assert(tap(down, false, 3100) == Action::Next);    // too late for a pair
    for (bool isUp : {true,false}) {
        Gesture g;
        assert(tap(g, isUp, 0) == (isUp ? Action::Previous : Action::Next));
        assert(g.update(isUp,false,600) == Action::None && g.taps == 0);
        assert(g.update(isUp,true,1000) == Action::None);
        assert(g.update(isUp,true,1000+Gesture::HOLD-1) == Action::None);
        assert(g.update(isUp,true,1000+Gesture::HOLD) == Action::Hold);
        assert(g.update(isUp,true,5100) == Action::None);
        assert(g.update(isUp,false,5200) == Action::None);
        assert(g.update(isUp,false,6000) == Action::None);
    }
    assert(tap(up,true,0xffffff00u) == Action::Previous);   // clock wrap-around
    assert(tap(up,true,0xffffff90u) == Action::Previous);
    assert(tap(up,true,100) == Action::Power);

    // Empty battery: needs POLLS empty readings in a row.
    LowBatteryGuard g;
    for (int i = 1; i < LowBatteryGuard::POLLS; ++i) assert(!g.update(true));
    assert(g.update(true));
    assert(g.update(true));                               // stays true while it stays empty
    assert(!g.update(false));                             // recovered (charger, rest) -> reset
    for (int i = 1; i < LowBatteryGuard::POLLS; ++i) assert(!g.update(true));
    assert(!g.update(false));                             // one good reading restarts the count
    for (int i = 1; i < LowBatteryGuard::POLLS; ++i) assert(!g.update(true));
    assert(g.update(true));
    for (int i = 0; i < 1000; ++i) g.update(true);        // the counter does not overflow into "not empty"
    assert(g.update(true));
    std::cout << "power_core checks passed\n";
    return 0;
}
