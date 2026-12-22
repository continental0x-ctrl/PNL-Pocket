#pragma once
// Pure JSON parsers for exchange replies (no hardware, testable on a PC).
// Every reader returns "" on success or a short error text for the device screen.
#include "frame.h"
#include <cJSON.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>

using JsonDoc = std::unique_ptr<cJSON, decltype(&cJSON_Delete)>;

static std::string formatMoney(double n) {
    char buf[64];
    snprintf(buf, sizeof buf, "%.2f", n);
    return buf;
}
static const char *stringField(cJSON *obj, const char *key) {
    auto v = cJSON_GetObjectItemCaseSensitive(obj, key);
    return cJSON_IsString(v) ? v->valuestring : nullptr;
}
// Number that an exchange sends either as a JSON string ("1.5") or as a JSON number.
static bool numberField(cJSON *obj, const char *key, double &out) {
    auto v = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (cJSON_IsNumber(v)) { out = v->valuedouble; return std::isfinite(out); }
    if (!cJSON_IsString(v) || !v->valuestring || !*v->valuestring) return false;
    char *end = nullptr;
    out = strtod(v->valuestring, &end);
    return *end == 0 && std::isfinite(out);
}
// Missing or empty field counts as 0; a present but malformed value is an error.
static bool optionalNumber(cJSON *obj, const char *key, double &out) {
    out = 0;
    auto v = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (!v || cJSON_IsNull(v)) return true;
    if (cJSON_IsString(v) && (!v->valuestring || !*v->valuestring)) return true;
    return numberField(obj, key, out);
}
static void addPosition(Frame &f, double &total, const char *symbol, bool isLong, double pnl) {
    total += pnl;
    ++f.count;
    f.rows.push_back({symbol, isLong ? "L" : "S", formatMoney(pnl)});
}

// ---- Bybit: GET /v5/position/list (paged) ----
static std::string readPage(const char *body, Frame &f, double &total, std::string &nextCursor) {
    JsonDoc doc(cJSON_Parse(body), cJSON_Delete);
    if (!doc) return "Invalid JSON";
    auto ret = cJSON_GetObjectItemCaseSensitive(doc.get(), "retCode");
    if (!cJSON_IsNumber(ret)) return "Missing result";
    if (ret->valueint) return "Bybit " + std::to_string(ret->valueint);
    auto result = cJSON_GetObjectItemCaseSensitive(doc.get(), "result");
    auto list = cJSON_GetObjectItemCaseSensitive(result, "list");
    if (!cJSON_IsArray(list)) return "Missing positions";
    cJSON *row;
    cJSON_ArrayForEach(row, list) {
        double size, pnl;
        if (!numberField(row, "size", size) || size < 0) return "Invalid size";
        if (size == 0) continue;
        auto symbol = stringField(row, "symbol");
        auto side = stringField(row, "side");
        if (!symbol || !*symbol || !side || (strcmp(side, "Buy") && strcmp(side, "Sell")) ||
            !numberField(row, "unrealisedPnl", pnl)) return "Invalid position";
        addPosition(f, total, symbol, !strcmp(side, "Buy"), pnl);
    }
    auto next = stringField(result, "nextPageCursor");
    if (!next) return "Missing cursor";
    nextCursor = next;
    return "";
}

// ---- Binance USDS-M futures: GET /fapi/v3/positionRisk ----
static std::string readBinance(const char *body, Frame &f, double &total) {
    JsonDoc doc(cJSON_Parse(body), cJSON_Delete);
    if (!doc) return "Invalid JSON";
    if (!cJSON_IsArray(doc.get())) {
        auto code = cJSON_GetObjectItemCaseSensitive(doc.get(), "code");
        if (cJSON_IsNumber(code)) return "Binance " + std::to_string(code->valueint);
        return "Missing positions";
    }
    cJSON *row;
    cJSON_ArrayForEach(row, doc.get()) {
        double amount, pnl;
        auto symbol = stringField(row, "symbol");
        if (!symbol || !*symbol || !numberField(row, "positionAmt", amount) ||
            !numberField(row, "unRealizedProfit", pnl)) return "Invalid position";
        if (amount == 0) continue;
        auto side = stringField(row, "positionSide");
        bool isLong = amount > 0;
        if (side && !strcmp(side, "LONG")) isLong = true;
        else if (side && !strcmp(side, "SHORT")) isLong = false;
        addPosition(f, total, symbol, isLong, pnl);
    }
    return "";
}

// ---- OKX: GET /api/v5/account/positions?instType=SWAP ----
static std::string readOkx(const char *body, Frame &f, double &total) {
    JsonDoc doc(cJSON_Parse(body), cJSON_Delete);
    if (!doc) return "Invalid JSON";
    auto code = stringField(doc.get(), "code");
    if (!code) return "Missing result";
    if (strcmp(code, "0")) return std::string("OKX ") + code;
    auto data = cJSON_GetObjectItemCaseSensitive(doc.get(), "data");
    if (!cJSON_IsArray(data)) return "Missing positions";
    cJSON *row;
    cJSON_ArrayForEach(row, data) {
        double pos, pnl;
        auto symbol = stringField(row, "instId");
        if (!symbol || !*symbol || !numberField(row, "pos", pos)) return "Invalid position";
        if (pos == 0) continue;
        auto ccy = stringField(row, "uplCcy");  // coin-margined contracts report PnL in coins: skipped
        if (ccy && *ccy && strcmp(ccy, "USDT") && strcmp(ccy, "USDC")) continue;
        if (!optionalNumber(row, "upl", pnl)) return "Invalid position";
        auto side = stringField(row, "posSide");
        bool isLong = pos > 0;
        if (side && !strcmp(side, "long")) isLong = true;
        else if (side && !strcmp(side, "short")) isLong = false;
        addPosition(f, total, symbol, isLong, pnl);
    }
    return "";
}

// ---- Bitget USDT-M futures: GET /api/v2/mix/position/all-position ----
static std::string readBitget(const char *body, Frame &f, double &total) {
    JsonDoc doc(cJSON_Parse(body), cJSON_Delete);
    if (!doc) return "Invalid JSON";
    auto code = stringField(doc.get(), "code");
    if (!code) return "Missing result";
    if (strcmp(code, "00000")) return std::string("Bitget ") + code;
    auto data = cJSON_GetObjectItemCaseSensitive(doc.get(), "data");
    if (!cJSON_IsArray(data)) return "Missing positions";
    cJSON *row;
    cJSON_ArrayForEach(row, data) {
        double size, pnl;
        auto symbol = stringField(row, "symbol");
        auto side = stringField(row, "holdSide");
        if (!symbol || !*symbol || !side || !numberField(row, "total", size)) return "Invalid position";
        if (size == 0) continue;
        if (!optionalNumber(row, "unrealizedPL", pnl)) return "Invalid position";
        addPosition(f, total, symbol, strcmp(side, "short") != 0, pnl);
    }
    return "";
}

// ---- Hyperliquid: POST /info {"type":"clearinghouseState","user":"0x..."} ----
static std::string readHyperliquid(const char *body, Frame &f, double &total) {
    JsonDoc doc(cJSON_Parse(body), cJSON_Delete);
    if (!doc) return "Invalid JSON";
    auto summary = cJSON_GetObjectItemCaseSensitive(doc.get(), "marginSummary");
    f.hasPerpValue = numberField(summary, "accountValue", f.perpValue);
    auto list = cJSON_GetObjectItemCaseSensitive(doc.get(), "assetPositions");
    if (!cJSON_IsArray(list)) return "Missing positions";
    cJSON *item;
    cJSON_ArrayForEach(item, list) {
        auto pos = cJSON_GetObjectItemCaseSensitive(item, "position");
        double size, pnl;
        auto coin = stringField(pos, "coin");
        if (!coin || !*coin || !numberField(pos, "szi", size) ||
            !numberField(pos, "unrealizedPnl", pnl)) return "Invalid position";
        if (size == 0) continue;
        addPosition(f, total, coin, size > 0, pnl);
    }
    return "";
}
