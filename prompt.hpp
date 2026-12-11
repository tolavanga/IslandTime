#pragma once
#include "paint.hpp"
#include <chrono>

namespace ui {
struct Prompt {
    std::wstring title, value;
    Theme theme;
    HBRUSH field = nullptr;
    POINT anchor{};
    int travel = 0;
    std::chrono::steady_clock::time_point start;
    ~Prompt() { if (field) DeleteObject(field); }
};
inline COLORREF winColor(DWORD rgb) { return RGB(rgb >> 16, rgb >> 8, rgb); }

inline void paintPromptItem(const Prompt &p, const DRAWITEMSTRUCT &item) {
    Graphics g(item.hDC);
    float scale = GetDpiForWindow(item.hwndItem) / 96.f;
    g.SetPageUnit(UnitPixel);
    g.ScaleTransform(scale, scale);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    g.Clear(color(p.theme.card));
    std::vector<Hit> unused;
    Canvas c{g, p.theme, unused};
    float w = (item.rcItem.right - item.rcItem.left) / scale;
    float h = (item.rcItem.bottom - item.rcItem.top) / scale;
    if (item.CtlID == 1002) {
        c.box(0, 4, 3, h - 8, 1.5f, p.theme.active);
        c.label(p.title, 12, 0, w - 12, h, 16, p.theme.text, true);
        return;
    }
    bool primary = item.CtlID == IDOK;
    DWORD fill = primary ? p.theme.active : p.theme.nav;
    c.box(1, 1, w - 2, h - 2, h / 2, fill, (item.itemState & ODS_SELECTED) ? 180 : 255);
    wchar_t caption[32]{};
    GetWindowTextW(item.hwndItem, caption, ARRAYSIZE(caption));
    c.label(caption, 2, 0, w - 4, h, 13, primary ? p.theme.bg : p.theme.text, true, 1);
    if (item.itemState & ODS_FOCUS) {
        GraphicsPath outline;
        rounded(outline, {3, 3, w - 6, h - 6}, h / 2);
        Pen pen(color(primary ? p.theme.bg : p.theme.text), 1);
        g.DrawPath(&pen, &outline);
    }
}

inline INT_PTR CALLBACK dialogProc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    auto p = reinterpret_cast<Prompt *>(GetWindowLongPtrW(w, DWLP_USER));
    if (msg == WM_INITDIALOG) {
        p = reinterpret_cast<Prompt *>(lp);
        SetWindowLongPtrW(w, DWLP_USER, lp);
        SetWindowTextW(w, p->title.c_str());
        SetDlgItemTextW(w, 1002, p->title.c_str());
        SetDlgItemTextW(w, 1001, p->value.c_str());
        SendDlgItemMessageW(w, 1001, EM_SETLIMITTEXT, 240, 0);
        p->field = CreateSolidBrush(winColor(p->theme.nav));
        HWND owner = GetParent(w);
        RECT panel{}, r{};
        GetWindowRect(owner, &panel);
        GetWindowRect(w, &r);
        int width = r.right - r.left, height = r.bottom - r.top;
        int radius = MulDiv(34, GetDpiForWindow(w), 96);
        auto region = CreateRoundRectRgn(0, 0, width + 1, height + 1, radius, radius);
        if (!SetWindowRgn(w, region, FALSE)) DeleteObject(region);
        MONITORINFO m{sizeof(m)};
        GetMonitorInfoW(MonitorFromWindow(owner, MONITOR_DEFAULTTONEAREST), &m);
        p->anchor = {std::clamp((panel.left + panel.right - width) / 2, m.rcWork.left,
                                std::max(m.rcWork.left, m.rcWork.right - width)),
                     std::clamp((panel.top + panel.bottom - height) / 2, m.rcWork.top,
                                std::max(m.rcWork.top, m.rcWork.bottom - height))};
        BOOL animate = TRUE;
        SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animate, 0);
        p->travel = animate ? MulDiv(12, GetDpiForWindow(w), 96) : 0;
        p->start = std::chrono::steady_clock::now();
        SetWindowPos(w, HWND_TOP, p->anchor.x, p->anchor.y + p->travel, 0, 0, SWP_NOSIZE);
        if (p->travel) SetTimer(w, 1, 15, nullptr);
        SetFocus(GetDlgItem(w, 1001));
        SendDlgItemMessageW(w, 1001, EM_SETSEL, 0, -1);
        return FALSE;
    }
    if (!p) return FALSE;
    switch (msg) {
    case WM_TIMER: {
        auto elapsed = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - p->start);
        float left = std::max(0.f, 1 - elapsed.count() / 120.f);
        SetWindowPos(w, nullptr, p->anchor.x, p->anchor.y + std::lround(p->travel * left * left), 0, 0,
                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        if (left == 0) KillTimer(w, 1);
        return TRUE;
    }
    case WM_CTLCOLOREDIT: {
        auto dc = reinterpret_cast<HDC>(wp);
        SetTextColor(dc, winColor(p->theme.text));
        SetBkColor(dc, winColor(p->theme.nav));
        return reinterpret_cast<INT_PTR>(p->field);
    }
    case WM_ERASEBKGND:
        return TRUE;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        auto dc = BeginPaint(w, &ps);
        {
            Graphics g(dc);
            g.SetSmoothingMode(SmoothingModeAntiAlias);
            g.SetPageUnit(UnitPixel);
            g.Clear(color(p->theme.card));
            RECT r{};
            GetWindowRect(GetDlgItem(w, 1001), &r);
            MapWindowPoints(nullptr, w, reinterpret_cast<POINT *>(&r), 2);
            float scale = GetDpiForWindow(w) / 96.f;
            GraphicsPath field;
            rounded(field, {r.left - 10 * scale, r.top - 7 * scale, r.right - r.left + 20 * scale,
                            r.bottom - r.top + 14 * scale}, 10 * scale);
            SolidBrush brush(color(p->theme.nav));
            Pen pen(color(p->theme.active, 170), scale);
            g.FillPath(&brush, &field);
            g.DrawPath(&pen, &field);
            GetClientRect(w, &r);
            GraphicsPath rim;
            rounded(rim, {0.5f, 0.5f, float(r.right - 1), float(r.bottom - 1)}, 17 * scale);
            Pen border(color(p->theme.muted, 100), scale);
            g.DrawPath(&border, &rim);
        }
        EndPaint(w, &ps);
        return TRUE;
    }
    case WM_DRAWITEM:
        paintPromptItem(*p, *reinterpret_cast<DRAWITEMSTRUCT *>(lp));
        return TRUE;
    case WM_COMMAND:
        if (LOWORD(wp) == IDOK) {
            wchar_t value[241]{};
            GetDlgItemTextW(w, 1001, value, ARRAYSIZE(value));
            p->value = value;
            EndDialog(w, IDOK);
            return TRUE;
        }
        if (LOWORD(wp) != IDCANCEL) break;
        [[fallthrough]];
    case WM_CLOSE:
        EndDialog(w, IDCANCEL);
        return TRUE;
    }
    return FALSE;
}
} // namespace ui
