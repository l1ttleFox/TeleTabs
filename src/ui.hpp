#pragma once
#include "catalog.hpp"
#include <windowsx.h>
#include <functional>

namespace ui {
constexpr auto bg = RGB(16, 20, 29), rail = RGB(23, 29, 41), line = RGB(44, 54, 72);
constexpr auto hover = RGB(37, 46, 63), selected = RGB(30, 59, 67), mint = RGB(94, 224, 192);
constexpr auto white = RGB(237, 241, 250), muted = RGB(159, 173, 194), ink = RGB(9, 41, 40);
inline UINT dpi = 96;
inline int px(int n) { return MulDiv(n, dpi, 96); }
inline RECT box(int x, int y, int w, int h) { return {x, y, x + w, y + h}; }

struct Fonts {
    HFONT normal{}, small{}, bold{}, big{};
    void clear() {
        for (HFONT f : {normal, small, bold, big})
            if (f) DeleteObject(f);
    }
    void reset() {
        clear();
        auto font = [](int h, int weight) {
            return CreateFontW(-px(h), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                               OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH,
                               L"Segoe UI");
        };
        normal = font(15, 400);
        small = font(13, 400);
        bold = font(15, 600);
        big = font(23, 700);
    }
    ~Fonts() { clear(); }
};

struct Canvas {
    HDC dc;
    Fonts &fonts;

    void fill(RECT r, COLORREF color, int radius = 0) {
        HBRUSH b = CreateSolidBrush(color);
        if (!radius)
            FillRect(dc, &r, b);
        else {
            auto old = SelectObject(dc, b);
            auto pen = SelectObject(dc, GetStockObject(NULL_PEN));
            RoundRect(dc, r.left, r.top, r.right, r.bottom, px(radius * 2), px(radius * 2));
            SelectObject(dc, pen);
            SelectObject(dc, old);
        }
        DeleteObject(b);
    }

    void label(const wstring &s, RECT r, HFONT font, COLORREF color, UINT flags = DT_LEFT) {
        auto old = SelectObject(dc, font);
        SetTextColor(dc, color);
        SetBkMode(dc, TRANSPARENT);
        DrawTextW(dc, s.c_str(), -1, &r,
                  DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX |
                      ((flags & DT_PATH_ELLIPSIS) ? 0 : DT_END_ELLIPSIS) | flags);
        SelectObject(dc, old);
    }

    void logo(int x, int y, int unit) {
        fill(box(x, y, 4 * unit, 4 * unit), mint, 8);
        fill(box(x + unit, y + unit, 2 * unit, unit * 3 / 2), ink, 2);
        fill(box(x + unit * 3 / 2, y + unit * 3 / 2, 2 * unit, unit * 3 / 2), ink, 2);
        fill(box(x + unit * 3 / 2, y + unit * 3 / 2, unit * 3 / 2, unit), mint, 1);
    }
};

struct Action {
    RECT rect;
    std::function<void()> run;
};
} // namespace ui
