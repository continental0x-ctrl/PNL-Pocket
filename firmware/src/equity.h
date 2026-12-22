#pragma once
#include "exchange_parse.h"
#include "exchanges.h"

static cJSON *field(cJSON *obj, const char *key) {
    return cJSON_GetObjectItemCaseSensitive(obj, key);
}
static bool matches(cJSON *obj, const char *key, const char *expected) {
    const char *value = stringField(obj, key);
    return value && !strcmp(value, expected);
}

static bool readEquity(Ex ex, const char *body, double &amount) {
    JsonDoc doc(cJSON_Parse(body), cJSON_Delete);
    auto root = doc.get();
    auto data = field(root, "data");
    switch (ex) {
        case Ex::Bybit: {
            double code;
            auto wallet = cJSON_GetArrayItem(field(field(root, "result"), "list"), 0);
            return numberField(root, "retCode", code) && code == 0 &&
                matches(wallet, "accountType", "UNIFIED") && numberField(wallet, "totalEquity", amount);
        }
        case Ex::Binance:
            return !field(root, "code") && numberField(root, "totalMarginBalance", amount);
        case Ex::Okx:
            return matches(root, "code", "0") && numberField(cJSON_GetArrayItem(data, 0), "totalEq", amount);
        case Ex::Bitget: {
            if (!matches(root, "code", "00000") || !cJSON_IsArray(data)) return false;
            cJSON *row;
            cJSON_ArrayForEach(row, data) {
                if (matches(row, "marginCoin", "USDT")) return numberField(row, "usdtEquity", amount);
            }
            return false;
        }
        case Ex::Polymarket:
            return numberField(data, "value", amount);
        case Ex::Kraken:
            return matches(root, "result", "success") &&
                numberField(field(field(root, "accounts"), "flex"), "portfolioValue", amount);
        case Ex::BingX: {
            double code;
            if (!numberField(root, "code", code) || code != 0 || !cJSON_IsArray(data)) return false;
            cJSON *item;
            cJSON_ArrayForEach(item, data) {
                if (matches(item, "asset", "USDT")) return numberField(item, "equity", amount);
            }
            return false;
        }
        case Ex::Gate:
        case Ex::WhiteBIT: {
            double balance, pnl;
            if (ex == Ex::Gate) {
                double mode;
                if (!matches(root, "currency", "USDT") || !optionalNumber(root, "margin_mode", mode) ||
                    mode != 0 || !numberField(root, "total", balance) ||
                    !numberField(root, "unrealised_pnl", pnl)) return false;
            } else if (!numberField(root, "equity", balance) || !numberField(root, "pnl", pnl)) return false;
            amount = balance + pnl;
            return std::isfinite(amount);
        }
        default: return false;
    }
}

static bool readSpot(const char *body, const char *quote, double &price) {
    JsonDoc doc(cJSON_Parse(body), cJSON_Delete);
    auto data = field(doc.get(), "data");
    return matches(data, "base", "USDT") && matches(data, "currency", quote) &&
        numberField(data, "amount", price) && price > 0;
}
