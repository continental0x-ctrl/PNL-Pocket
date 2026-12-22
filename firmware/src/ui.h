#pragma once
// Every screen of the device and all of its motion. No hardware access: main.cpp fills in the
// models, calls update() once per frame and draws into a Canvas (see display.h).
#include <cstdio>
#include <cstdlib>
#include <memory>
#include "exchanges.h"
#include "fonts.h"
#include "frame.h"
#include "gfx.h"
#include "brand.h"
#include "logos.h"

namespace hue {
constexpr uint32_t GAIN = 0x5FEFA6, LOSS = 0xFF5A6A;
constexpr uint16_t text = rgb(0xF2F8F4), soft = rgb(0x93A69B), faint = rgb(0x4C5C53), line = rgb(0x1C2821),
    raised = rgb(0x17231C), mint = rgb(GAIN), loss = rgb(LOSS), warn = rgb(0xFFB84D), black = 0;
}

// Moves a value towards its target; can be retargeted at any moment without a jump.
struct Glide {
    float value = 0, target = 0, tau, rest;
    explicit Glide(float tauMs, float restAt = .3f) : tau(tauMs), rest(restAt) {}
    void set(float v) { value = target = v; }
    bool step(float dt) {
        if (value == target) return false;
        value += (target - value) * (1 - std::exp(-dt / tau));
        if (std::fabs(target - value) < rest) value = target;
        return true;
    }
};

// "-1234.5" -> "–1 234" + ".50"; gains get a plus sign.
struct Money { std::string whole, cents; };
static Money money(double n, bool sign = true) {
    char raw[48];
    if (std::fabs(n) < .005) n = 0;
    snprintf(raw, sizeof raw, "%.2f", std::fabs(n));
    const std::string s(raw);
    const size_t dotAt = s.find('.');
    Money m;
    if (n < 0) m.whole = "\xE2\x80\x93";
    else if (sign && n > 0) m.whole = "+";
    for (size_t i = 0; i < dotAt; ++i) {
        if (i && (dotAt - i) % 3 == 0) m.whole += ' ';
        m.whole += s[i];
    }
    m.cents = s.substr(dotAt);
    return m;
}
static std::string moneyText(const std::string &n, bool sign = true) {
    if (n.empty()) return n;
    const bool about = n[0] == '~';
    const Money m = money(strtod(n.c_str() + about, nullptr), sign);
    return (about ? "~" : "") + m.whole + m.cents;
}
static std::string ageText(unsigned seconds) {
    if (seconds < 60) return std::to_string(seconds) + " с тому";
    if (seconds < 3600) return std::to_string(seconds / 60) + " хв тому";
    return std::to_string(seconds / 3600) + " год тому";
}

static constexpr int HISTORY = 48;
struct History {  // total PnL since the device was switched on
    float v[HISTORY]; int n = 0;
    void add(float x) {
        if (n == HISTORY) { memmove(v, v + 1, sizeof(float) * (HISTORY - 1)); --n; }
        v[n++] = x;
    }
};

struct Board {
    unsigned ex = 0, pos = 0, total = 1;
    bool used = false, stale = false, refreshing = false;
    unsigned age = 0;
    std::string equity, errTitle, errHint, errCode;
    std::shared_ptr<const Frame> frame;
    const History *history = nullptr;
};
struct Power { int percent = -1; bool charging = false; };
// A one-colour square bitmap: the QR code, at most 41 modules wide.
struct Code { int size = 0; uint64_t rows[41]; bool at(int x, int y) const { return rows[y] >> x & 1; } };
enum class Scene { Blank, Splash, Network, Board, Setup, Update, Message };

class Ui {
public:
    Scene scene = Scene::Blank;
    Board board;
    Power power;
    unsigned selected = 0;
    bool detail = false;
    std::string title, line1, line2, notice;
    bool trouble = false;                 // Network: not connected (instead of connecting)
    int percent = 0;                      // Update
    std::string apName, apPass; bool joined = false; Code code;  // Setup

    void show(Scene s) { if (scene != s) { scene = s; enter.set(0); enter.target = 1; clock = 0; } }
    // Switch to another exchange with a sideways slide.
    void change(const Board &next) {
        old = board; oldSelected = selected; oldScroll = scroll.value; oldPnl = pnl.value;
        slide.set(1); slide.target = 0;
        board = next; selected = 0; detail = false; card.set(0); scroll.set(0); cursor.set(0); settled = false;
    }
    // Advances all motion. True while something still moves and another frame is needed.
    bool update(uint32_t now) {
        const float dt = started ? std::min<uint32_t>(now - last, 60) : 16;
        started = true; last = now; clock += dt;
        const unsigned count = rows();
        if (selected >= count) selected = count ? count - 1 : 0;
        const int top = std::max(0, int(count) - VISIBLE);
        // Keep the selection inside the window, moving the list only when it has to move.
        int first = int(scroll.target / ROW + .5f);
        if (int(selected) < first) first = selected;
        if (int(selected) >= first + VISIBLE) first = selected - VISIBLE + 1;
        scroll.target = std::min(first, top) * ROW;
        cursor.target = selected * ROW;
        card.target = detail && count ? 1 : 0;
        pulse.target = board.refreshing ? 1 : 0;
        toast.target = notice.empty() ? 0 : 1;
        if (!notice.empty()) toastText = notice;
        if (board.used && board.frame) {
            pnl.target = strtof(board.frame->total.c_str(), nullptr);
            if (!settled) { pnl.set(pnl.target); settled = true; }
        }
        bar.target = percent;
        bool moving = false;
        for (Glide *g : {&enter, &slide, &scroll, &cursor, &card, &pnl, &pulse, &toast, &bar}) moving |= g->step(dt);
        const bool waiting = scene == Scene::Board && !board.used && board.errTitle.empty();
        return moving || waiting || scene == Scene::Splash || scene == Scene::Update || (scene == Scene::Network && !trouble)
            || (scene == Scene::Board && board.refreshing);
    }
    void draw(Canvas &c) const {
        switch (scene) {
            case Scene::Splash: splash(c); break;
            case Scene::Network: network(c); break;
            case Scene::Board: boards(c); break;
            case Scene::Setup: setup(c); break;
            case Scene::Update: updating(c); break;
            case Scene::Message: message(c); break;
            default: break;
        }
        if (toast.value > 0) {
            const int w = textWidth(F11, toastText.c_str()) + 20, y = SCREEN_H - int(24 * toast.value);
            c.box((SCREEN_W - w) / 2, y, w, 20, 10, hue::mint);
            c.text(SCREEN_W / 2, y + 3, F11, toastText.c_str(), hue::black, 255, Align::Center);
        }
    }

private:
    static constexpr int VISIBLE = 4, ROW = 18, QUIET = 3, LIST_Y = 63, HEAD = 23;
    Glide enter{110, .004f}, slide{70, .003f}, scroll{55}, cursor{45}, card{60, .004f}, pnl{150, .004f}, pulse{90, .01f}, toast{80, .01f}, bar{200, .2f};
    Board old; unsigned oldSelected = 0; float oldScroll = 0, oldPnl = 0;
    bool started = false, settled = false;
    uint32_t last = 0; float clock = 0;
    std::string toastText;

    unsigned rows() const { return board.used && board.frame ? board.frame->rows.size() : 0; }
    static uint16_t sign(double n) { return n <= -.005 ? hue::loss : n >= .005 ? hue::mint : hue::text; }
    static unsigned fade(float t) { return unsigned(255 * std::min(1.f, std::max(0.f, t))); }

    void boards(Canvas &c) const {
        const float s = slide.value;
        if (s > 0) {
            const int shift = int(s * SCREEN_W);
            one(c, old, shift - SCREEN_W, oldSelected, oldScroll, oldSelected * ROW, oldPnl, 0);
            one(c, board, shift, selected, scroll.value, cursor.value, pnl.value, 0);
        } else one(c, board, 0, selected, scroll.value, cursor.value, pnl.value, card.value);
        battery(c);
        if (pulse.value > 0) {  // a glint runs along the header line while fresh data is on its way
            const float x = std::fmod(clock, 900.f) / 900 * (SCREEN_W + 80) - 40;
            for (int i = -36; i <= 36; ++i) c.dot(int(x) + i, HEAD - 1, hue::mint, unsigned((36 - abs(i)) * 7 * pulse.value));
        }
    }
    void one(Canvas &c, const Board &b, int ox, unsigned sel, float offset, float mark, float shownPnl, float open) const {
        header(c, b, ox);
        if (!b.used) { b.errTitle.empty() ? loading(c, ox) : trouble1(c, b, ox); return; }
        if (open < 1) {
            hero(c, b, ox, shownPnl);
            list(c, b, ox, offset, mark);
        }
        if (open > 0) details(c, b, sel, open);
    }
    void header(Canvas &c, const Board &b, int ox) const {
        if (c.hidden(0, HEAD)) return;
        c.image(ox + 4, 2, LOGO, LOGO, logoPixels[b.ex], 5);
        int x = ox + 28 + c.text(ox + 28, 2, F14, EX_NAMES[b.ex], hue::text);
        if (b.total > 1) {  // one mark per connected exchange, the current one is long
            x += 9;
            for (unsigned i = 0; i < b.total; ++i) {
                const int w = i == b.pos ? 9 : 3;
                c.box(x, 10, w, 3, 1, i == b.pos ? hue::mint : hue::faint);
                x += w + 3;
            }
        }
        c.fill(ox, HEAD - 1, SCREEN_W, 1, hue::line);
    }
    void battery(Canvas &c) const {
        if (power.percent < 0 || c.hidden(0, HEAD)) return;
        const uint16_t ink = power.charging ? hue::mint : power.percent >= 30 ? hue::text : power.percent >= 15 ? hue::warn : hue::loss;
        c.box(212, 6, 21, 11, 3, hue::faint);
        c.box(213, 7, 19, 9, 2, hue::black);
        c.fill(234, 9, 2, 5, hue::faint);
        c.box(214, 8, std::max(2, 17 * (power.charging ? 100 : power.percent) / 100), 7, 1, ink);
        if (power.charging) { c.triangle(220, 8, 5, 5, hue::black, 255, true); c.triangle(222, 10, 5, 5, hue::black, 255, false); }
        else c.text(208, 4, F11, (std::to_string(power.percent) + "%").c_str(), hue::soft, 255, Align::Right);
    }
    void hero(Canvas &c, const Board &b, int ox, float value) const {
        if (c.hidden(HEAD, LIST_Y - HEAD)) return;
        const uint16_t ink = sign(value);
        c.wash(ox, HEAD, SCREEN_W, LIST_Y - HEAD, value < 0 ? hue::LOSS : hue::GAIN, 4, 34);
        if (b.history) c.graph(ox, HEAD + 6, SCREEN_W, LIST_Y - HEAD - 6, b.history->v, b.history->n, ink, 62, 34);
        // Right column: balance, or what is wrong with the data.
        std::string label, number = moneyText(b.equity, false);
        uint16_t labelInk = hue::soft;
        if (!b.errTitle.empty()) { label = b.errTitle; labelInk = hue::warn; number = ageText(b.age); }
        else if (b.stale) { label = "Старі дані"; labelInk = hue::warn; number = ageText(b.age); }
        else if (!number.empty()) label = b.ex == unsigned(Ex::Polymarket) ? "Вартість, USDT" : "Баланс, USDT";
        const Font &small = textWidth(F14, number.c_str()) > 92 ? F11 : F14;
        const int right = std::max(textWidth(F11, label.c_str()), textWidth(small, number.c_str()));
        c.text(ox + 234, 27, F11, label.c_str(), labelInk, 255, Align::Right);
        c.text(ox + 234, small.digit == F11.digit ? 43 : 41, small, number.c_str(), hue::text, 255, Align::Right);
        const Money m = money(value);
        const int room = 234 - 6 - 8 - right;
        const char *whole = m.whole.c_str(), *cents = m.cents.c_str();
        if (textWidth(F34, whole) + textWidth(F14, cents) <= room) {
            const int w = c.text(ox + 5, baseline(F34, 57), F34, whole, ink);
            c.text(ox + 6 + w, baseline(F14, 57), F14, cents, ink, 200);
        } else {
            const Font &f = textWidth(F21, whole) + textWidth(F11, cents) <= room ? F21 : F14;
            const int w = c.text(ox + 5, baseline(f, 54), f, whole, ink);
            c.text(ox + 6 + w, baseline(F11, 54), F11, cents, ink, 200);
        }
    }
    static int baseline(const Font &f, int y) { return y - f.capTop - f.capHeight; }

    void list(Canvas &c, const Board &b, int ox, float offset, float mark) const {
        const auto &all = b.frame->rows;
        if (all.empty()) {
            c.text(ox + SCREEN_W / 2, 90, F14, "Відкритих позицій немає", hue::soft, 255, Align::Center);
            return;
        }
        const bool bar = all.size() > VISIBLE, market = b.ex == unsigned(Ex::Polymarket);
        const int end = ox + (bar ? 230 : 234), off = int(offset + .5f);
        c.clip(0, LIST_Y, SCREEN_W, SCREEN_H - LIST_Y);
        const int y = LIST_Y - off + int(mark + .5f);
        c.box(ox + 1, y, end - ox + 4, ROW, 5, hue::raised);
        c.box(ox + 1, y + 4, 3, ROW - 8, 1, hue::mint);
        for (unsigned i = off / ROW; i < all.size() && int(i * ROW) < off + VISIBLE * ROW; ++i) {
            const Row &r = all[i];
            const int ry = LIST_Y + int(i) * ROW - off;
            if (c.hidden(ry, ROW)) continue;
            const std::string value = moneyText(r.pnl);
            const int w = c.text(end, ry, F14, value.c_str(), sign(strtod(r.pnl.c_str(), nullptr)), 255, Align::Right);
            const std::string side = market ? fitText(F11, r.side, 46) : r.side == "L" ? "LONG" : "SHORT";
            const int sideX = std::min(ox + 104, end - w - 8 - textWidth(F11, side.c_str()));
            c.text(sideX, ry + 2, F11, side.c_str(), market ? hue::soft : r.side == "L" ? hue::mint : hue::loss, 190);
            c.text(ox + 9, ry, F14, fitText(F14, shortName(r.symbol, market), sideX - ox - 15).c_str(), hue::text);
        }
        if (bar) {
            const int track = VISIBLE * ROW - 6, h = std::max(10, track * VISIBLE / int(all.size()));
            c.box(ox + 237, LIST_Y + 3 + int((track - h) * offset / ((all.size() - VISIBLE) * ROW)), 2, h, 1, hue::soft);
        }
        c.clip();
    }
    static std::string shortName(std::string s, bool market) {
        if (market) return s;
        for (const char *tail : {"-SWAP", "USDT", "_PERP"}) {
            const size_t n = strlen(tail);
            if (s.size() > n && !s.compare(s.size() - n, n, tail)) {
                s.resize(s.size() - n);
                if (s.size() > 1 && (s.back() == '_' || s.back() == '-')) s.pop_back();
            }
        }
        return s;
    }
    void details(Canvas &c, const Board &b, unsigned sel, float open) const {
        if (sel >= b.frame->rows.size()) return;
        const Row &r = b.frame->rows[sel];
        const int y = HEAD + int((1 - open) * (SCREEN_H - HEAD));
        const bool market = b.ex == unsigned(Ex::Polymarket);
        const double value = strtod(r.pnl.c_str(), nullptr);
        c.box(0, y, SCREEN_W, SCREEN_H - HEAD + 12, 10, hue::raised);
        c.text(230, y + 7, F11, (std::to_string(sel + 1) + " з " + std::to_string(b.frame->rows.size())).c_str(), hue::soft, 255, Align::Right);
        if (market) {
            std::string rest = r.symbol;
            for (int line = 0; line < 2 && !rest.empty(); ++line) {
                size_t cut = rest.size();
                if (line == 0) while (cut && textWidth(F11, rest.substr(0, cut).c_str()) > 176) {
                    const size_t space = rest.rfind(' ', cut - 1);
                    cut = space == std::string::npos || !space ? cut - 1 : space;
                }
                c.text(10, y + 7 + line * 15, F11, fitText(F11, rest.substr(0, cut), line ? 220 : 180).c_str(), hue::text);
                rest.erase(0, std::min(rest.size(), cut + (cut < rest.size() && rest[cut] == ' ')));
            }
            c.text(10, y + 41, F14, fitText(F14, r.side, 220).c_str(), hue::mint);
        } else {
            c.text(10, y + 5, F21, fitText(F21, shortName(r.symbol, false), 160).c_str(), hue::text);
            const bool isLong = r.side == "L";
            c.box(10, y + 36, isLong ? 46 : 52, 17, 8, isLong ? hue::mint : hue::loss);
            c.text(isLong ? 33 : 36, y + 37, F11, isLong ? "LONG" : "SHORT", hue::black, 255, Align::Center);
        }
        const Money m = money(value);
        const bool large = textWidth(F34, m.whole.c_str()) + textWidth(F14, m.cents.c_str()) < 218;
        const Font &f = large ? F34 : F21;
        const int w = c.text(9, y + 100 - f.capTop - f.capHeight, f, m.whole.c_str(), sign(value));
        c.text(10 + w, y + 100 - F14.capTop - F14.capHeight, F14, m.cents.c_str(), sign(value), 200);
    }
    void loading(Canvas &c, int ox) const {
        static const uint8_t widths[] = {120, 70, 54, 86};
        for (int i = 0; i < 5; ++i) {
            const float wave = .5f + .5f * std::sin(clock / 260 - i * .7f);
            const unsigned a = 50 + unsigned(90 * wave);
            if (!i) c.box(ox + 6, 32, widths[0], 22, 6, hue::faint, a);
            else {
                c.box(ox + 9, LIST_Y + 4 + (i - 1) * ROW, widths[i - 1] / 2 + 14, 9, 4, hue::faint, a);
                c.box(ox + 170, LIST_Y + 4 + (i - 1) * ROW, 62, 9, 4, hue::faint, a);
            }
        }
        c.text(ox + 234, 36, F11, "Отримую дані", hue::soft, 255, Align::Right);
    }
    void trouble1(Canvas &c, const Board &b, int ox) const {
        c.triangle(ox + 10, 36, 24, 21, hue::warn, 255, true);
        c.fill(ox + 21, 43, 2, 7, hue::black); c.fill(ox + 21, 52, 2, 2, hue::black);
        c.text(ox + 44, 31, F21, b.errTitle.c_str(), hue::text);
        paragraph(c, ox + 10, 68, b.errHint, hue::soft);
        c.text(ox + 10, 114, F11, b.errCode.c_str(), hue::faint);
    }
    static void paragraph(Canvas &c, int x, int y, const std::string &s, uint16_t ink) {
        size_t from = 0;
        while (from < s.size()) {
            size_t cut = s.size();
            while (textWidth(F14, s.substr(from, cut - from).c_str()) > 222) {
                const size_t space = s.rfind(' ', cut - 1);
                if (space == std::string::npos || space <= from) break;
                cut = space;
            }
            c.text(x, y, F14, s.substr(from, cut - from).c_str(), ink);
            y += 19; from = cut + 1;
        }
    }
    void network(Canvas &c) const {
        const int x = 34, y = 60;
        const uint16_t ink = trouble ? hue::loss : hue::mint;
        for (int i = 0; i < 3; ++i) {
            float a = 1;
            if (!trouble) { const float t = std::fmod(clock / 1300 - i * .16f + 1, 1.f); a = .22f + .78f * std::max(0.f, 1 - std::fabs(t - .3f) * 3.2f); }
            else if (i) a = .3f;
            if (!i) c.disc(x, y - 1, 3.6f, ink, fade(a));
            else c.ring(x, y, i * 10.f, 4, ink, fade(a), true);
        }
        c.text(68, 27, F21, title.c_str(), hue::text);
        c.text(68, 53, F11, line1.c_str(), hue::soft);
        c.fill(10, 88, 220, 1, hue::line);
        c.text(10, 97, F11, "Відкрити налаштування:", hue::soft);
        c.triangle(11, 118, 9, 8, hue::mint, 255, true);
        c.text(25, 112, F11, "тримай і натисни Reset", hue::text);
    }
    void splash(Canvas &c) const {
        const int x = (SCREEN_W - BRAND_W) / 2, y = 20;
        // The mark is built up from its base like a column, then the name appears letter by letter.
        const float t = std::min(1.f, clock / 520), rise = 1 - (1 - t) * (1 - t) * (1 - t);
        const int shown = int(BRAND_H * rise);
        c.clip(0, y + BRAND_H - shown, SCREEN_W, shown);
        c.mask(x, y, BRAND_W, BRAND_H, brandBits, hue::mint);
        c.clip();
        const char *name = "CONTINENTAL0X";
        int pen = (SCREEN_W - textWidth(F14, name, 2)) / 2, i = 0;
        for (const char *p = name; *p; ++p, ++i) {
            const char letter[] = {*p, 0};
            const float a = (clock - 330 - i * 32) / 200;
            pen += c.text(pen, 80 + int(6 * (1 - std::min(1.f, std::max(0.f, a)))), F14, letter, hue::text, fade(a)) + 2;
        }
        c.text(SCREEN_W / 2, 101, F11, "PNL Pocket", hue::soft, fade((clock - 800) / 250), Align::Center);
    }
    void setup(Canvas &c) const {
        const int unit = code.size ? 125 / (code.size + 2 * QUIET) : 0, side = unit * (code.size + 2 * QUIET), top = (SCREEN_H - side) / 2;
        c.box(5, top, side, side, 6, hue::text);
        for (int j = 0; j < code.size; ++j) if (!c.hidden(top + unit * (j + QUIET), unit))
            for (int i = 0; i < code.size; ++i) if (code.at(i, j)) c.fill(5 + unit * (i + QUIET), top + unit * (j + QUIET), unit, unit, hue::black);
        const int x = 5 + side + 9;
        if (joined) {
            c.text(x, 8, F14, "Підключено", hue::mint);
            c.text(x, 34, F11, "Скануй новий код", hue::text);
            c.text(x, 49, F11, "або відкрий", hue::text);
            c.text(x, 64, F11, "у браузері:", hue::text);
            c.text(x, 86, F11, "http://", hue::soft);
            c.text(x, 101, F14, "192.168.4.1", hue::text);
        } else {
            c.text(x, 5, F11, "Скануй камерою", hue::mint);
            c.text(x, 20, F11, "або підключись:", hue::mint);
            c.text(x, 43, F11, "Мережа Wi-Fi", hue::soft);
            c.text(x, 57, F14, apName.c_str(), hue::text);
            c.text(x, 80, F11, "Пароль", hue::soft);
            c.text(x, 94, F14, apPass.c_str(), hue::text);
        }
    }
    void updating(Canvas &c) const {
        c.text(10, 10, F14, "Оновлення прошивки", hue::text);
        const int w = c.text(9, 38, F34, std::to_string(int(bar.value + .5f)).c_str(), hue::mint);
        c.text(12 + w, baseline(F21, 38 + F34.capTop + F34.capHeight), F21, "%", hue::mint);
        c.box(10, 88, 220, 8, 4, hue::raised);
        const int full = int(220 * bar.value / 100);
        c.box(10, 88, std::max(8, full), 8, 4, hue::mint);
        const int x = 10 + int(std::fmod(clock, 1100.f) / 1100 * (full + 40)) - 20;
        for (int i = -14; i <= 14; ++i) if (x + i > 13 && x + i < 6 + full) c.fill(x + i, 88, 1, 8, hue::text, (14 - abs(i)) * 11);
        c.text(10, 109, F11, "Не вимикай девайс", hue::soft);
    }
    void message(Canvas &c) const {
        const unsigned a = fade(enter.value);
        c.text(10, 28, F21, title.c_str(), hue::text, a);
        c.text(10, 62, F14, line1.c_str(), hue::soft, a);
        c.text(10, 82, F14, line2.c_str(), hue::soft, a);
    }
};
