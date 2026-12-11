#pragma once
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>
#include <cmath>
#include <map>
#include <string>
#include <vector>
#include <functional>
#include <memory>
namespace ui {
using namespace Gdiplus;
struct Theme {
    DWORD bg, card, nav, text, muted, active;
};
constexpr Theme themes[] = {{0x11151d, 0x1c2430, 0x2a3644, 0xf2f5fa, 0xb1bfce, 0x92e3d0},
                            {0x112522, 0x1b3530, 0x29473f, 0xf0fbf6, 0xb0ccbe, 0x97e2bd},
                            {0x191825, 0x282639, 0x38354b, 0xf7f4ff, 0xc3bbd5, 0xcebbfc},
                            {0x200e11, 0x32171c, 0x472027, 0xffeff0, 0xd6acaf, 0xff888d},
                            {0x0d1b13, 0x182b1e, 0x273b2c, 0xf1fff6, 0xa3bdac, 0x80e7a5},
                            {0x211c0b, 0x322c15, 0x463c1a, 0xfffae5, 0xcabf94, 0xffda73},
                            {0x1c1524, 0x2c2138, 0x3c2b4a, 0xfcf2ff, 0xc5afd0, 0xd9a5ff},
                            {0x21141d, 0x35212f, 0x492c40, 0xfff1fb, 0xd4acc6, 0xf9abd9},
                            {0xf3f3ee, 0xffffff, 0xe0e7e2, 0x182720, 0x53655b, 0x245e50},
                            {0x0d1730, 0x172646, 0x203254, 0xf0f6ff, 0xa0b0ce, 0x98caff},
                            {0x192525, 0x263635, 0x324643, 0xf5fffb, 0xbacdc7, 0xbff9e7}};
struct Hit {
    RectF bounds;
    std::function<void()> action;
};
inline Color color(DWORD rgb, int alpha = 255) {
    return Color(BYTE(alpha), BYTE(rgb >> 16), BYTE(rgb >> 8), BYTE(rgb));
}
inline void rounded(GraphicsPath &path, RectF r, float radius) {
    float d = std::max(0.1f, std::min({2 * radius, r.Width, r.Height}));
    path.AddArc(r.X, r.Y, d, d, 180, 90);
    path.AddArc(r.GetRight() - d, r.Y, d, d, 270, 90);
    path.AddArc(r.GetRight() - d, r.GetBottom() - d, d, d, 0, 90);
    path.AddArc(r.X, r.GetBottom() - d, d, d, 90, 90);
    path.CloseFigure();
}
struct Fonts {
    std::wstring name;
    std::map<std::pair<float, bool>, std::unique_ptr<Font>> cache;
    Font *get(float size, bool bold) {
        if (name.empty()) {
            for (auto candidate : {L"Segoe UI", L"Arial", L"Liberation Sans"}) {
                FontFamily f(candidate);
                if (f.GetLastStatus() == Ok) {
                    name = candidate;
                    break;
                }
            }
        }
        auto &font = cache[{size, bold}];
        if (!font)
            font = std::make_unique<Font>(name.c_str(), size, bold ? FontStyleBold : FontStyleRegular,
                                          UnitPixel);
        return font.get();
    }
};
inline Fonts fonts;
struct Canvas {
    Graphics &g;
    Theme t;
    std::vector<Hit> &hits;
    float alpha = 1;
    void box(float x, float y, float w, float h, float radius, DWORD c, int a = 255) {
        if (w <= 0 || h <= 0)
            return;
        GraphicsPath p;
        rounded(p, {x, y, w, h}, radius);
        SolidBrush brush(color(c, int(a * alpha)));
        g.FillPath(&brush, &p);
    }
    void line(float x, float y, float x2, float y2, DWORD c, float width = 1.6f) {
        Pen pen(color(c, int(255 * alpha)), width);
        pen.SetStartCap(LineCapRound);
        pen.SetEndCap(LineCapRound);
        g.DrawLine(&pen, x, y, x2, y2);
    }
    void label(std::wstring s, float x, float y, float w, float h, float sz, DWORD c, bool bold = false,
               int align = 0) {
        StringFormat fmt(StringFormat::GenericTypographic());
        fmt.SetFormatFlags(StringFormatFlagsNoWrap);
        fmt.SetTrimming(StringTrimmingEllipsisCharacter);
        fmt.SetAlignment(static_cast<StringAlignment>(align));
        fmt.SetLineAlignment(StringAlignmentCenter);
        SolidBrush brush(color(c, int(255 * alpha)));
        g.DrawString(s.c_str(), -1, fonts.get(sz, bold), RectF(x, y, w, h), &fmt, &brush);
    }
    void hit(float x, float y, float w, float h, std::function<void()> f) {
        hits.push_back({{x, y, w, h}, std::move(f)});
    }
    void button(std::wstring name, float x, float y, float w, float h, std::function<void()> f,
                bool active = false, float sz = 13) {
        box(x, y, w, h, h / 2, active ? t.active : t.nav);
        label(name, x + 3, y, w - 6, h, sz, active ? t.bg : t.text, true, 1);
        hit(x, y, w, h, std::move(f));
    }
    void icon(int id, float x, float y, DWORD c) {
        auto l = [&](float a, float b, float e, float f) { line(x + a, y + b, x + e, y + f, c, 1.65f); };
        auto ring = [&](float a, float b, float w, float h) {
            Pen pen(color(c, int(alpha * 255)), 1.6f);
            g.DrawEllipse(&pen, x + a, y + b, w, h);
        };
        switch (id) {
        case 0:
            l(1, 8, 8, 2);
            l(8, 2, 15, 8);
            l(3, 7, 3, 14);
            l(3, 14, 7, 14);
            l(7, 14, 7, 10);
            l(7, 10, 10, 10);
            l(10, 10, 10, 14);
            l(10, 14, 13, 14);
            l(13, 14, 13, 7);
            break;
        case 1:
            ring(2, 4, 12, 12);
            l(6, 1, 10, 1);
            l(8, 7, 8, 10);
            l(8, 10, 10, 11);
            break;
        case 2: {
            GraphicsPath p;
            p.AddBezier(x + 11, y + 1, x + 1, y + 1, x - 1, y + 14, x + 9, y + 15);
            p.AddBezier(x + 9, y + 15, x + 13, y + 15, x + 15, y + 12, x + 15, y + 11);
            p.AddBezier(x + 15, y + 11, x + 7, y + 12, x + 5, y + 5, x + 11, y + 1);
            SolidBrush b(color(c, int(alpha * 255)));
            g.FillPath(&b, &p);
            break;
        }
        case 3:
            l(2, 14, 2, 8);
            l(8, 14, 8, 2);
            l(14, 14, 14, 5);
            break;
        case 4:
            for (int i = 0; i < 4; i++)
                box(x + (i % 2) * 8, y + 1 + (i / 2) * 8, 6, 6, 1.5, c);
            break;
        case 5:
            l(2, 2, 14, 2);
            l(14, 2, 14, 14);
            l(14, 14, 2, 14);
            l(2, 14, 2, 2);
            l(5, 6, 11, 6);
            l(5, 10, 9, 10);
            break;
        case 6:
            ring(1, 1, 14, 14);
            for (auto pt : {Point(6, 5), Point(11, 7), Point(5, 10)})
                box(x + pt.X, y + pt.Y, 2.5, 2.5, 2, c);
            break;
        case 7:
            l(4, 0, 4, 12);
            l(4, 12, 16, 12);
            l(0, 4, 12, 4);
            l(12, 4, 12, 16);
            break;
        }
    }
};
} // namespace ui
