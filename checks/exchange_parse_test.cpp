// Host-side check of the exchange reply parsers:
//   g++ -std=c++17 -I/usr/include/cjson exchange_parse_test.cpp -lcjson -o exchange_parse_test && ./exchange_parse_test
#include "../firmware/src/exchange_parse.h"
#include <cassert>
static bool near(double a, double b) { return std::fabs(a - b) < 1e-9; }
int main() {
    { // Bybit: paging, zero-size rows skipped, API error code
        Frame f; double total = 0; std::string cursor;
        assert(readPage(R"({"retCode":0,"result":{"list":[{"size":"0"},{"size":"1","symbol":"ETHUSDT","side":"Buy","unrealisedPnl":"-2.375"}],"nextPageCursor":"abc%3D"}})", f, total, cursor).empty() && cursor == "abc%3D");
        const char *last = R"({"retCode":0,"result":{"list":[{"size":"2","symbol":"BTCUSDT","side":"Sell","unrealisedPnl":"1.5"}],"nextPageCursor":""}})";
        for (unsigned i = 0; i < 6; ++i) assert(readPage(last, f, total, cursor).empty());
        assert(cursor.empty() && f.count == 7 && f.rows.size() == 7 && f.rows[6].symbol == "BTCUSDT" && f.rows[1].side == "S" && near(total, 6.625));
        assert(readPage(R"({"retCode":10002})", f, total, cursor) == "Bybit 10002");
        assert(!readPage("{}", f, total, cursor).empty());
    }
    { // Binance v3: only open positions, hedge-mode sides, error object
        Frame f; double t = 0;
        assert(readBinance(R"([{"symbol":"BTCUSDT","positionAmt":"0.010","unRealizedProfit":"12.50","positionSide":"BOTH"},
            {"symbol":"ETHUSDT","positionAmt":"-0.5","unRealizedProfit":"-3.25","positionSide":"SHORT"},
            {"symbol":"SOLUSDT","positionAmt":"0.0","unRealizedProfit":"0.0","positionSide":"LONG"},
            {"symbol":"XRPUSDT","positionAmt":"10","unRealizedProfit":"1","positionSide":"LONG"}])", f, t).empty());
        assert(f.count == 3 && f.rows[0].side == "L" && f.rows[1].side == "S" && f.rows[1].pnl == "-3.25" && near(t, 10.25));
        Frame g; double u = 0;
        assert(readBinance(R"({"code":-2015,"msg":"Invalid API-key"})", g, u) == "Binance -2015");
        assert(readBinance("[]", g, u).empty() && g.count == 0);
        assert(readBinance(R"([{"symbol":"X"}])", g, u) == "Invalid position");
    }
    { // OKX: long/short/net modes, coin-margined skipped, API error code
        Frame f; double t = 0;
        assert(readOkx(R"({"code":"0","msg":"","data":[
            {"instId":"BTC-USDT-SWAP","pos":"2","posSide":"long","upl":"5.5","uplCcy":"USDT"},
            {"instId":"ETH-USDT-SWAP","pos":"-3","posSide":"net","upl":"-1.25","uplCcy":"USDT"},
            {"instId":"BTC-USD-SWAP","pos":"1","posSide":"long","upl":"0.001","uplCcy":"BTC"},
            {"instId":"SOL-USDT-SWAP","pos":"0","posSide":"net","upl":"","uplCcy":"USDT"}]})", f, t).empty());
        assert(f.count == 2 && f.rows[0].side == "L" && f.rows[1].side == "S" && near(t, 4.25));
        Frame g; double u = 0;
        assert(readOkx(R"({"code":"50111","msg":"Invalid OK-ACCESS-KEY","data":[]})", g, u) == "OKX 50111");
    }
    { // Bitget: holdSide, missing PnL counts as 0
        Frame f; double t = 0;
        assert(readBitget(R"({"code":"00000","msg":"success","data":[
            {"symbol":"BTCUSDT","holdSide":"long","total":"0.01","unrealizedPL":"7.1"},
            {"symbol":"ETHUSDT","holdSide":"short","total":"1","unrealizedPL":"-2.1"},
            {"symbol":"XRPUSDT","holdSide":"long","total":"0","unrealizedPL":"0"}]})", f, t).empty());
        assert(f.count == 2 && f.rows[1].side == "S" && near(t, 5.0));
        Frame g; double u = 0;
        assert(readBitget(R"({"code":"40009","msg":"sign signature error"})", g, u) == "Bitget 40009");
    }
    { // Hyperliquid: szi sign gives the side
        Frame f; double t = 0;
        assert(readHyperliquid(R"({"assetPositions":[
            {"type":"oneWay","position":{"coin":"ETH","szi":"0.0335","unrealizedPnl":"-0.0134"}},
            {"type":"oneWay","position":{"coin":"BTC","szi":"-0.5","unrealizedPnl":"20.5"}}],"time":1})", f, t).empty());
        assert(f.count == 2 && f.rows[0].side == "L" && f.rows[1].side == "S" && near(t, 20.4866));
        Frame g; double u = 0;
        assert(readHyperliquid(R"({"assetPositions":[]})", g, u).empty() && g.count == 0);
        assert(!readHyperliquid("not json", g, u).empty());
    }
    for (unsigned count : {0u, 1u, 5u, 6u, 7u, 10u, 11u, 27u}) {
        unsigned selected = 0;
        for (unsigned step = 0; step < count; ++step) {
            auto page = positionPage(count, selected, false, false);
            assert(page.selected == step && page.first == step / 5 * 5);
            assert(page.end <= count && page.end - page.first <= 5 && step < page.end);
            auto next = positionPage(count, selected, true, false);
            assert(positionPage(count, next.selected, false, true).selected == step);
            selected = next.selected;
        }
        assert(selected == 0);
        assert(positionPage(count, 99, false, false).selected == (count ? count - 1 : 0));
    }
    puts("all parser checks passed");
}
