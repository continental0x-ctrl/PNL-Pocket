#pragma once
#include <string>
#include <vector>
// One open position row shown on the device: symbol, side (L/S), PnL text.
struct Row { std::string symbol, side, pnl; };
// Snapshot of one exchange: number of open positions, total PnL, all open rows.
struct Frame { unsigned count=0; std::string total; std::vector<Row> rows; double perpValue = 0; bool hasPerpValue = false; };

static constexpr unsigned PAGE_ROWS = 5;
struct PositionPage {
    unsigned selected, first, end;
};

// Clamp a shrinking list before applying a click, then wrap at either end.
static PositionPage positionPage(unsigned count, unsigned selected, bool next, bool previous) {
    if (!count) return {0, 0, 0};
    if (selected >= count) selected = count - 1;
    if (next) selected = (selected + 1) % count;
    if (previous) selected = (selected + count - 1) % count;
    const unsigned first = selected / PAGE_ROWS * PAGE_ROWS;
    const unsigned end = first + PAGE_ROWS;
    return {selected, first, end < count ? end : count};
}
