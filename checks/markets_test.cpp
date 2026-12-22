#include "../firmware/src/markets_parse.h"
#include <cassert>
#include <iostream>

int main() {
    Frame frame;
    unsigned count;
    double total = 0, equity;
    std::string cursor;
    auto parse = [&](Ex exchange, const char *body) {
        return readMarkets(exchange, body, frame, total, count, cursor);
    };
    assert(parse(Ex::Polymarket, R"({"data":[{"current_size":4,"title":"Outcome","outcome":"No","unrealized_pnl":-0.25,"total_pnl":20}],"pagination":{"has_more":true,"next_cursor":"abc=="}})").empty());
    assert(count == 1 && cursor == "abc==" && frame.rows.back().side == "No" && total == -.25);
    assert(parse(Ex::Polymarket, R"({"data":[],"pagination":{"has_more":false,"next_cursor":null}})").empty());
    assert(cursor.empty());
    assert(!parse(Ex::Polymarket, R"({"data":[],"pagination":{"has_more":true}})").empty());
    assert(parse(Ex::Kraken, R"({"result":"success","openPositions":[{"symbol":"PF_XBTUSD","side":"short","size":1,"unrealizedPnl":1.25},{"symbol":"PI_XBTUSD","side":"short","size":2,"unrealizedPnl":44}]})").empty());
    assert(total == 1 && frame.rows.back().side == "S");
    assert(parse(Ex::BingX, R"({"code":0,"data":[{"positionSide":"SHORT","symbol":"BNB-USDT","positionAmt":"1","unrealizedProfit":"2"}]})").empty());
    assert(frame.rows.back().side == "S" && total == 3);
    assert(!parse(Ex::BingX, R"({"code":100001,"data":[]})").empty());
    assert(parse(Ex::Gate, R"([{"contract":"ETH_USDT","size":-1,"unrealised_pnl":"-4"},{"contract":"BTC_USDT","size":0}])").empty());
    assert(count == 2 && total == -1 && frame.rows.back().side == "S");
    assert(parse(Ex::WhiteBIT, R"([{"market":"BTC_PERP","amount":"2","positionSide":"LONG","unrealizedPnl":"4.75","pnl":"90"}])").empty());
    assert(frame.count == 5 && total == 3.75 && frame.rows.back().side == "L");
    assert(!parse(Ex::WhiteBIT, R"([{"market":"BTC_PERP","amount":"2","pnl":"90"}])").empty());
    assert(readEquity(Ex::Polymarket,R"({"data":{"value":23.5}})",equity) && equity==23.5);
    assert(readEquity(Ex::Kraken,R"({"result":"success","accounts":{"flex":{"portfolioValue":"55"}}})",equity) && equity==55);
    assert(readEquity(Ex::BingX,R"({"code":0,"data":[{"asset":"USDT","equity":"15.5"}]})",equity) && equity==15.5);
    assert(readEquity(Ex::Gate,R"({"currency":"USDT","total":"33","unrealised_pnl":"-6"})",equity) && equity==27);
    assert(readEquity(Ex::WhiteBIT,R"({"equity":"67.5","pnl":"2.5"})",equity) && equity==70);
    for (Ex ex : {Ex::Polymarket,Ex::Kraken,Ex::BingX,Ex::Gate,Ex::WhiteBIT}) {
        assert(!parse(ex,"{}").empty());
        assert(!readEquity(ex,"{}",equity));
    }
    std::cout << "Five additional exchange parsers passed\n";
}
