#include "../firmware/src/equity.h"
#include <cassert>
int main() {
    double n;
    assert(readEquity(Ex::Bybit, R"({"retCode":0,"result":{"list":[{"accountType":"UNIFIED","totalEquity":"211.5"}]}})", n) && n == 211.5);
    assert(readEquity(Ex::Okx, R"({"code":"0","data":[{"totalEq":"0"}]})", n) && n == 0);
    assert(readEquity(Ex::Binance, R"({"totalMarginBalance":"-10.5"})", n) && n == -10.5);
    assert(readEquity(Ex::Bitget, R"({"code":"00000","data":[{"marginCoin":"USDT","usdtEquity":"300"}]})", n) && n == 300);
    for (Ex ex : {Ex::Bybit,Ex::Okx,Ex::Binance,Ex::Bitget}) {
        assert(!readEquity(ex, R"({"retCode":10005,"code":"50120","data":[]})", n));
        assert(!readEquity(ex, "{}", n));
    }
    Frame f;
    double total=0;
    assert(readHyperliquid(R"({"marginSummary":{"accountValue":"501"},"assetPositions":[]})",f,total).empty());
    assert(f.hasPerpValue && f.perpValue == 501);
    assert(readSpot(R"({"data":{"base":"USDT","currency":"USD","amount":"1.01"}})", "USD", n) && n == 1.01);
    assert(!readSpot(R"({"data":{"base":"USDT","currency":"USD","amount":"0"}})", "USD", n));
    assert(!readSpot(R"({"data":{"base":"USDT","currency":"USD","amount":"1"}})", "USDC", n));
}
