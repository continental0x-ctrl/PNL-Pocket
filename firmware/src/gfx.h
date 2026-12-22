#pragma once
// Small antialiased renderer for the 240x135 panel. Pure C++, so the same code draws on the device
// and in checks/ui_preview.cpp. The picture is produced in horizontal strips: a scene is drawn once
// per strip and everything outside the strip is clipped, which keeps the RAM for TLS connections.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#ifdef ARDUINO
#include <Arduino.h>
#else
#define PROGMEM
#endif

static constexpr int SCREEN_W = 240, SCREEN_H = 135, STRIP_H = 15;

struct Glyph { uint32_t offset; uint8_t w, h; int8_t x, y; uint8_t advance; };
struct Font {
    const uint8_t *bits; const Glyph *glyphs; const uint16_t *codes; uint16_t count;
    uint8_t digit;             // common width of 0-9, so that changing numbers do not jitter
    uint8_t capTop, capHeight; // position of capital letters inside the line box
};
enum class Align { Left, Center, Right };

constexpr uint16_t rgb(uint32_t c) { return ((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c >> 3) & 0x1F); }

static inline uint16_t mix(uint16_t under, uint16_t over, unsigned alpha) {
    const uint32_t a = (alpha + 4) >> 3;
    if (!a) return under;
    if (a >= 32) return over;
    const uint32_t u = (under | uint32_t(under) << 16) & 0x07E0F81F, o = (over | uint32_t(over) << 16) & 0x07E0F81F;
    const uint32_t r = (u + (((o - u) * a) >> 5)) & 0x07E0F81F;
    return uint16_t(r | r >> 16);
}

static unsigned nextCode(const char *&p) {
    const unsigned char c = *p++;
    if (c < 0x80) return c;
    unsigned n = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
    unsigned v = n == 3 ? c & 7 : n == 2 ? c & 15 : c & 31;
    if (!n) return '?';
    while (n-- && (*p & 0xC0) == 0x80) v = v << 6 | (*p++ & 63);
    return v;
}
static const Glyph *glyphFor(const Font &f, unsigned code) {
    const uint16_t *end = f.codes + f.count, *it = std::lower_bound(f.codes, end, code);
    return it != end && *it == code ? f.glyphs + (it - f.codes) : nullptr;
}
static int advanceOf(const Font &f, unsigned code) {
    if (code >= '0' && code <= '9') return f.digit;
    const Glyph *g = glyphFor(f, code);
    return g ? g->advance : 0;
}
static int textWidth(const Font &f, const char *s, int spacing = 0) {
    int w = 0;
    while (*s) w += advanceOf(f, nextCode(s)) + spacing;
    return w ? w - spacing : 0;
}
// Shorten to `room` pixels, ending with an ellipsis.
static std::string fitText(const Font &f, const std::string &s, int room) {
    if (textWidth(f, s.c_str()) <= room) return s;
    room -= advanceOf(f, 0x2026);
    const char *p = s.c_str(), *cut = p;
    for (int w = 0; *p;) { w += advanceOf(f, nextCode(p)); if (w > room) break; cut = p; }
    std::string out(s.c_str(), cut);
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out + "\xE2\x80\xA6";
}

class Canvas {
public:
    void begin(uint16_t *pixels, int top, int height) {
        px = pixels; y0 = top; h = height; clip(); memset(px, 0, size_t(SCREEN_W) * h * 2);
    }
    void clip(int x = 0, int y = 0, int w = SCREEN_W, int ht = SCREEN_H) {
        cx0 = std::max(0, x); cx1 = std::min(SCREEN_W, x + w);
        cy0 = std::max(y0, y); cy1 = std::min(y0 + h, y + ht);
    }
    bool hidden(int y, int ht) const { return y >= cy1 || y + ht <= cy0; }

    void fill(int x, int y, int w, int ht, uint16_t c, unsigned a = 255) {
        const int xa = std::max(x, cx0), xb = std::min(x + w, cx1), ya = std::max(y, cy0), yb = std::min(y + ht, cy1);
        for (int j = ya; j < yb; ++j) {
            uint16_t *r = row(j);
            if (a >= 252) for (int i = xa; i < xb; ++i) r[i] = c;
            else for (int i = xa; i < xb; ++i) r[i] = mix(r[i], c, a);
        }
    }
    void box(int x, int y, int w, int ht, int radius, uint16_t c, unsigned a = 255) {
        if (hidden(y, ht) || w <= 0) return;
        radius = std::min(radius, std::min(w, ht) / 2);
        fill(x, y + radius, w, ht - 2 * radius, c, a);
        for (int k = 0; k < radius; ++k) {
            const int top = y + k, bottom = y + ht - 1 - k;
            if (hidden(top, 1) && hidden(bottom, 1)) continue;
            for (int i = 0; i < radius; ++i) {
                const unsigned m = unsigned(corner(radius, i, k) * a);
                if (!m) continue;
                dot(x + i, top, c, m); dot(x + w - 1 - i, top, c, m);
                dot(x + i, bottom, c, m); dot(x + w - 1 - i, bottom, c, m);
            }
            fill(x + radius, top, w - 2 * radius, 1, c, a);
            fill(x + radius, bottom, w - 2 * radius, 1, c, a);
        }
    }
    // Vertical wash from alpha `from` to `to`; ordered dithering hides the 16-bit colour steps.
    void wash(int x, int y, int w, int ht, uint32_t color, int from, int to) {
        static const uint8_t bayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
        const int xa = std::max(x, cx0), xb = std::min(x + w, cx1), ya = std::max(y, cy0), yb = std::min(y + ht, cy1);
        const int cr = color >> 16, cg = color >> 8 & 255, cb = color & 255;
        for (int j = ya; j < yb; ++j) {
            const int a = from + (to - from) * (j - y) / std::max(1, ht - 1);
            const int r = cr * a, g = cg * a, b = cb * a;  // 8.8 fixed point over black
            uint16_t *line = row(j), tile[4];
            for (int i = 0; i < 4; ++i) {
                const int d = bayer[j & 3][i];
                tile[i] = std::min(31, (r + d * 128) >> 11) << 11 | std::min(63, (g + d * 64) >> 10) << 5 | std::min(31, (b + d * 128) >> 11);
            }
            for (int i = xa; i < xb; ++i) line[i] = tile[i & 3];
        }
    }
    void disc(float x, float y, float r, uint16_t c, unsigned a = 255) { ring(x, y, r / 2, r, c, a, false); }
    // Ring of radius r and thickness t; `fan` keeps only the upper 90 degrees (Wi-Fi waves).
    void ring(float x, float y, float r, float t, uint16_t c, unsigned a, bool fan) {
        const int reach = int(r + t) + 2;
        for (int j = std::max(cy0, int(y) - reach); j < std::min(cy1, int(y) + reach + 1); ++j)
            for (int i = std::max(cx0, int(x) - reach); i < std::min(cx1, int(x) + reach + 1); ++i) {
                const float dx = i - x, dy = j - y;
                float m = t / 2 + .5f - std::fabs(std::sqrt(dx * dx + dy * dy) - r);
                if (fan) m = std::min(m, (-dy - std::fabs(dx)) * .707f + .5f);
                if (m > 0) dot(i, j, c, unsigned(std::min(1.f, m) * a));
            }
    }
    int text(int x, int y, const Font &f, const char *s, uint16_t c, unsigned a = 255, Align align = Align::Left, int spacing = 0) {
        const int width = textWidth(f, s, spacing);
        if (align == Align::Right) x -= width;
        else if (align == Align::Center) x -= width / 2;
        if (hidden(y - 2, f.capTop + f.capHeight * 2 + 4)) return width;
        while (*s) {
            const unsigned code = nextCode(s);
            const Glyph *g = glyphFor(f, code);
            const int adv = advanceOf(f, code);
            if (g && g->w) mask(x + g->x + (code >= '0' && code <= '9' ? (adv - g->advance) / 2 : 0), y + g->y, g->w, g->h, f.bits + g->offset, c, a);
            x += adv + spacing;
        }
        return width;
    }
    // 4-bit coverage bitmap tinted with one colour.
    void mask(int x, int y, int w, int ht, const uint8_t *bits, uint16_t c, unsigned a = 255) {
        const int xa = std::max(x, cx0), xb = std::min(x + w, cx1), ya = std::max(y, cy0), yb = std::min(y + ht, cy1);
        for (int j = ya; j < yb; ++j) {
            uint16_t *r = row(j);
            int k = (j - y) * w + xa - x;
            for (int i = xa; i < xb; ++i, ++k) {
                const unsigned v = k & 1 ? bits[k >> 1] & 15 : bits[k >> 1] >> 4;
                if (v) r[i] = mix(r[i], c, v * 17 * a / 255);
            }
        }
    }
    void image(int x, int y, int w, int ht, const uint16_t *p, int radius, unsigned a = 255) {
        const int xa = std::max(x, cx0), xb = std::min(x + w, cx1), ya = std::max(y, cy0), yb = std::min(y + ht, cy1);
        for (int j = ya; j < yb; ++j) for (int i = xa; i < xb; ++i) {
            const int ex = std::min(i - x, x + w - 1 - i), ey = std::min(j - y, y + ht - 1 - j);
            dot(i, j, p[(j - y) * w + i - x], ex < radius && ey < radius ? unsigned(corner(radius, ex, ey) * a) : a);
        }
    }
    // Curve through `n` samples with a soft fill below it.
    void graph(int x, int y, int w, int ht, const float *v, int n, uint16_t c, unsigned line, unsigned area) {
        if (n < 2 || hidden(y - 2, ht + 4)) return;
        const auto mm = std::minmax_element(v, v + n);
        const float low = *mm.first, span = std::max(*mm.second - low, .01f);
        auto at = [&](int i) {
            const float t = std::min(float(n - 1), std::max(0.f, float(i) * (n - 1) / (w - 1)));
            const int k = std::min(n - 2, int(t));
            float u = t - k; u = u * u * (3 - 2 * u);
            return y + (ht - 1) * (1 - (v[k] + (v[k + 1] - v[k]) * u - low) / span);
        };
        for (int i = std::max(0, cx0 - x); i < std::min(w, cx1 - x); ++i) {
            const float a = at(i), b = at(i + 1), top = std::min(a, b) - .6f, bottom = std::max(a, b) + .6f;
            for (int j = std::max(cy0, int(top) - 1); j < std::min(cy1, y + ht); ++j) {
                const float m = std::min(j + .5f - top + .5f, bottom - j - .5f + .5f);
                if (m > 0) dot(x + i, j, c, unsigned(std::min(1.f, m) * line));
                else if (j > bottom) dot(x + i, j, c, area * unsigned(y + ht - j) / ht);
            }
        }
    }
    void triangle(int x, int y, int w, int ht, uint16_t c, unsigned a, bool up) {  // isosceles, pointing up or down
        for (int j = std::max(y, cy0); j < std::min(y + ht, cy1); ++j) {
            const float half = (up ? j - y + .5f : y + ht - j - .5f) * w / (2.f * ht), mid = x + w / 2.f;
            for (int i = std::max(x, cx0); i < std::min(x + w, cx1); ++i) {
                const float m = half - std::fabs(i + .5f - mid) + .5f;
                if (m > 0) dot(i, j, c, unsigned(std::min(1.f, m) * a));
            }
        }
    }
    void dot(int x, int y, uint16_t c, unsigned a) {
        if (x < cx0 || x >= cx1 || y < cy0 || y >= cy1) return;
        uint16_t &p = row(y)[x];
        p = mix(p, c, a);
    }
private:
    uint16_t *px = nullptr;
    int y0 = 0, h = 0, cx0 = 0, cy0 = 0, cx1 = 0, cy1 = 0;
    uint16_t *row(int y) { return px + (y - y0) * SCREEN_W; }
    static float corner(int r, int i, int k) {
        const float dx = r - i - .5f, dy = r - k - .5f;
        return std::min(1.f, std::max(0.f, r + .5f - std::sqrt(dx * dx + dy * dy)));
    }
};
