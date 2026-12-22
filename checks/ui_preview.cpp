// Draws the device screens on a PC with the same code as the firmware (PPM files, one per frame).
//   g++ -std=c++17 -O2 ui_preview.cpp -o ui_preview && ./ui_preview <output dir>
#include "../firmware/src/ui.h"
#include "../firmware/src/problems.h"
#include <cassert>
#include <chrono>
static std::string dir;
static Ui ui;
static uint32_t now = 0;
static void shot(const std::string &name) {
    static uint16_t px[SCREEN_W * SCREEN_H];
    Canvas c;
    for (int y = 0; y < SCREEN_H; y += STRIP_H) { c.begin(px + y * SCREEN_W, y, STRIP_H); ui.draw(c); }
    FILE *f = fopen((dir + "/" + name + ".ppm").c_str(), "wb"); assert(f);
    fprintf(f, "P6 %d %d 255\n", SCREEN_W, SCREEN_H);
    for (uint16_t p : px) { const uint8_t b[] = {uint8_t((p >> 11) * 255 / 31), uint8_t((p >> 5 & 63) * 255 / 63), uint8_t((p & 31) * 255 / 31)}; fwrite(b, 1, 3, f); }
    fclose(f);
}
static bool film = false; static int filmed = 0;
static void run(int ms) {
    for (int t = 0; t < ms; t += film ? 40 : 16) {
        now += film ? 40 : 16; ui.update(now);
        if (film) { char n[16]; snprintf(n, sizeof n, "f%04d", filmed++); shot(n); }
    }
}
static std::shared_ptr<Frame> frame(std::vector<Row> rows) {
    auto f = std::make_shared<Frame>(); double t = 0;
    for (auto &r : rows) t += atof(r.pnl.c_str());
    char b[40]; snprintf(b, sizeof b, "%.2f", t); f->total = b; f->count = rows.size(); f->rows = rows; return f;
}
int main(int argc, char **argv) {
    dir = argc > 1 ? argv[1] : ".";
    assert(money(-1234567.5).whole == "–1 234 567" && money(-1234567.5).cents == ".50" && money(12).whole == "+12" && money(-.001).whole == "0");
    assert(moneyText("~100.5", false) == "~100.50" && fitText(F14, "ABCDEFGHIJKLMNOP", 60).size() < 16);
    History h1, h2;
    for (int i = 0; i < 48; ++i) { h1.add(300 + 60 * sin(i / 5.) + i * 3 + 18 * sin(i * 1.7)); h2.add(-20 - i * 1.5 + 20 * sin(i / 4.)); }
    Board a; a.ex = 0; a.total = 3; a.used = true; a.equity = "~12480.35"; a.history = &h1;
    a.frame = frame({{"BTCUSDT", "L", "312.40"}, {"ETHUSDT", "S", "-48.15"}, {"SOLUSDT", "L", "96.02"}, {"1000PEPEUSDT", "L", "-7.80"}, {"TONUSDT", "L", "41.18"}, {"AVAXUSDT", "S", "18.06"}, {"LINKUSDT", "S", "0.00"}});
    Board b = a; b.ex = 2; b.pos = 1; b.equity = "~3150.00"; b.history = &h2;
    b.frame = frame({{"BTC-USDT-SWAP", "S", "-71.20"}, {"XRP-USDT-SWAP", "L", "-12.33"}});
    Board p = a; p.ex = 5; p.pos = 2; p.history = nullptr; p.equity = "~84.10";
    p.frame = frame({{"Will the Fed cut interest rates at the January 2027 meeting?", "Yes", "12.05"}, {"Bitcoin above 150k on December 31?", "No", "-3.10"}});
    ui.power.percent = 80;
    film = argc > 2;
    ui.show(Scene::Splash); run(film ? 1600 : 1500); shot("splash");
    ui.title = "Wi-Fi"; ui.line1 = "Підключаюся до мережі"; ui.show(Scene::Network); run(film ? 900 : 500); shot("network");
    if (film) { Board l; l.total = 3; ui.board = l; ui.show(Scene::Board); run(900); }
    ui.board = a; ui.show(Scene::Board); run(800); shot("board");
    auto more = std::make_shared<Frame>(*a.frame); more->total = "498.36"; more->rows[0].pnl = "399.05"; ui.board.frame = more; ui.board.refreshing = true; run(900); ui.board.refreshing = false; run(200);
    for (int i = 0; i < 5; ++i) { ++ui.selected; run(280); } shot("scrolled");
    ui.detail = true; run(film ? 1300 : 600); shot("detail"); ui.detail = false; run(500);
    ui.change(b); run(film ? 120 : 60); shot("slide"); run(film ? 1300 : 900); shot("loss");
    ui.change(p); run(film ? 1300 : 900); shot("market"); ui.detail = true; run(film ? 1300 : 600); shot("market_detail");
    if (film) { printf("%d frames\n", filmed); return 0; }
    a.pos = 0; a.stale = true; a.age = 95; ui.change(a); run(900); shot("stale");
    a.stale = false; a.frame = frame({{"BTCUSDT", "L", "-1234567.89"}, {"1000000MOGUSDT", "S", "104220.10"}}); a.equity = "~10234567.80"; ui.change(a); run(900); shot("huge");
    a.frame = frame({}); ui.change(a); run(900); shot("empty");
    Board e; e.ex = 9; e.total = 10; e.pos = 9; e.errCode = "HTTPS 403"; ui.change(e); run(300); shot("loading");
    e.errTitle = problemFor(e.errCode).title; e.errHint = problemFor(e.errCode).hint; ui.change(e); run(900); shot("error");
    ui.trouble = true; ui.title = "Немає Wi-Fi"; ui.line1 = problemFor("No Wi-Fi").hint; ui.show(Scene::Network); run(500); shot("nowifi");
    ui.percent = 64; ui.show(Scene::Update); run(1400); shot("update");
    ui.title = "Вимикаюся"; ui.line1 = "Щоб увімкнути, натисни"; ui.line2 = "кнопку «Вгору» тричі"; ui.show(Scene::Message); run(900); shot("message");
    ui.apName = "PNL-9F"; ui.apPass = "48207715"; ui.code.size = 25;
    for (int j = 0; j < 25; ++j) { ui.code.rows[j] = 0; for (int i = 0; i < 25; ++i) if ((i * 7 + j * 13 + i * j) % 5 < 2) ui.code.rows[j] |= 1ull << i; }
    ui.show(Scene::Setup); run(500); shot("setup"); ui.joined = true; ui.notice = "Перевірка"; run(500); shot("setup_joined");
    static uint16_t px[SCREEN_W * STRIP_H]; ui.notice = ""; ui.change(b); ui.show(Scene::Board); run(900);
    const auto t0 = std::chrono::steady_clock::now(); Canvas c;
    for (int k = 0; k < 500; ++k) for (int y = 0; y < SCREEN_H; y += STRIP_H) { c.begin(px, y, STRIP_H); ui.draw(c); }
    printf("ui checks passed, %.3f ms per frame on this PC\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 500);
}
