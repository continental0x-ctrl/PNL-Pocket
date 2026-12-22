#pragma once
#include "equity.h"
#include <strings.h>

static bool endsWithMarket(const std::string &name, const char *suffix) {
    const size_t n = strlen(suffix);
    return name.size() > n && !name.compare(name.size() - n, n, suffix);
}

// The small GLCD font supports printable ASCII. Keep the market outcome separate from side.
static std::string marketLabel(const char *text, size_t limit) {
    std::string label;
    for (; text && *text && label.size() < limit; ++text) {
        if (*text >= 32 && *text <= 126) label += *text;
    }
    return label;
}

static std::string readMarkets(Ex ex, const char *body, Frame &frame, double &total,
                               unsigned &records, std::string &cursor) {
    JsonDoc doc(cJSON_Parse(body), cJSON_Delete);
    if (!doc) return "Invalid JSON";
    auto root = doc.get();
    auto list = root;
    cursor.clear();
    if (ex == Ex::Polymarket) {
        list = field(root, "data");
        auto paging = field(root, "pagination");
        auto more = field(paging, "has_more");
        if (!cJSON_IsBool(more)) return "Invalid pagination";
        if (cJSON_IsTrue(more)) {
            const char *next = stringField(paging, "next_cursor");
            if (!next || !*next || strlen(next) > 1536) return "Cursor error";
            cursor = next;
        }
    } else if (ex == Ex::Kraken) {
        if (!matches(root, "result", "success")) return "Kraken API error";
        list = field(root, "openPositions");
    } else if (ex == Ex::BingX) {
        double code;
        if (!numberField(root, "code", code)) return "Missing result";
        if (code != 0) return "BingX " + std::to_string(int(code));
        list = field(root, "data");
    }
    if (!cJSON_IsArray(list)) return "Missing positions";
    records = cJSON_GetArraySize(list);
    cJSON *row;
    cJSON_ArrayForEach(row, list) {
        double size, pnl;
        if (ex == Ex::Polymarket) {
            if (!numberField(row, "current_size", size)) return "Invalid size";
            if (!size || cJSON_IsTrue(field(row, "redeemable"))) continue;
            if (!numberField(row, "unrealized_pnl", pnl)) return "Missing PnL";
            auto title = marketLabel(stringField(row, "title"), 68);
            if (title.empty()) title = marketLabel(stringField(row, "slug"), 68);
            auto outcome = marketLabel(stringField(row, "outcome"), 32);
            if (title.empty() || outcome.empty()) return "Invalid market";
            frame.rows.push_back({title, outcome, formatMoney(pnl)});
            ++frame.count;
            total += pnl;
            continue;
        }
        const char *key = ex == Ex::Gate ? "contract" : ex == Ex::WhiteBIT ? "market" : "symbol";
        const char *symbol = stringField(row, key);
        if (!symbol || !*symbol) return "Invalid symbol";
        const std::string name(symbol);
        const char *amount = ex == Ex::BingX ? "positionAmt" : ex == Ex::WhiteBIT ? "amount" : "size";
        if (!numberField(row, amount, size)) return "Invalid size";
        if (size == 0) continue;
        bool isLong = size > 0;
        const char *profit = "unrealizedPnl";
        if (ex == Ex::Kraken) {
            if (strncasecmp(symbol, "PF_", 3) && strncasecmp(symbol, "FF_", 3)) continue;
            auto currency = stringField(row, "pnlCurrency");
            if (currency && *currency && strcasecmp(currency, "USD")) continue;
        } else if (ex == Ex::Gate) {
            if (!endsWithMarket(name, "_USDT")) continue;
            profit = "unrealised_pnl";
            if (matches(row, "mode", "dual_short")) isLong = false;
            if (matches(row, "mode", "dual_long")) isLong = true;
        } else if (ex == Ex::BingX) {
            if (!endsWithMarket(name, "-USDT")) continue;
            profit = "unrealizedProfit";
        } else if (ex == Ex::WhiteBIT) {
            if (!endsWithMarket(name, "_PERP") && !endsWithMarket(name, "_USDT")) continue;
        } else return "Unknown exchange";
        if (ex != Ex::Gate) {
            const char *side = stringField(row, ex == Ex::Kraken ? "side" : "positionSide");
            if (side && !strcasecmp(side, "long")) isLong = true;
            else if (side && !strcasecmp(side, "short")) isLong = false;
            else if (ex == Ex::Kraken || (side && strcasecmp(side, "BOTH"))) return "Invalid side";
        }
        if (!numberField(row, profit, pnl)) return "Missing PnL";
        addPosition(frame, total, symbol, isLong, pnl);
    }
    return "";
}
