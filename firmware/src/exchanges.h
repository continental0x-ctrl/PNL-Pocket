#pragma once
#include <cstdint>
// Indices are stored in NVS. Append new platforms after the existing entries.
enum class Ex : unsigned {
    Bybit, Binance, Okx, Bitget, Hyperliquid, Polymarket, Kraken, BingX, Gate, WhiteBIT, Count
};
constexpr unsigned EX_COUNT = unsigned(Ex::Count);
static const char *const EX_NAMES[EX_COUNT] = {
    "Bybit", "Binance", "OKX", "Bitget", "Hyperliquid", "Polymarket", "Kraken", "BingX", "Gate", "WhiteBIT"
};
static const char *const EX_UNITS[EX_COUNT] = {
    "USDT", "USDT", "USDT", "USDT", "USDC", "USDC", "USD", "USDT", "USDT", "USDT"
};
// 1 = public address, 2 = key and secret, 3 = also a passphrase.
static const uint8_t EX_FIELDS[EX_COUNT] = {2, 2, 3, 3, 1, 1, 2, 2, 2, 2};
