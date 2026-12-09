#pragma once
#include "platform.hpp"
#include <windowsx.h>
#include <gdiplus.h>
#include <dwmapi.h>

namespace capture {
using namespace island;
struct Selection {
    HWND window = nullptr;
    HDC screenCopy = nullptr, frame = nullptr;
    POINT start{}, end{};
    bool dragging = false, ready = false, accepted = false;
    int x = 0, y = 0, width = 0, height = 0;
};
inline LRESULT CALLBACK proc(HWND window, UINT msg, WPARAM wp, LPARAM lp) {
    auto state = reinterpret_cast<Selection *>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        state = static_cast<Selection *>(reinterpret_cast<CREATESTRUCT *>(lp)->lpCreateParams);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
    }
    if (!state)
        return DefWindowProcW(window, msg, wp, lp);
    switch (msg) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC target = BeginPaint(window, &ps);
        HDC dc = state->frame;
        auto r = ps.rcPaint;
        BitBlt(dc, r.left, r.top, r.right - r.left, r.bottom - r.top, state->screenCopy, r.left, r.top,
               SRCCOPY);
        {
            Gdiplus::Graphics g(dc);
            Gdiplus::Region shade(Gdiplus::Rect(0, 0, state->width, state->height));
            int left = std::min(state->start.x, state->end.x), top = std::min(state->start.y, state->end.y);
            int width = std::abs(state->start.x - state->end.x),
                height = std::abs(state->start.y - state->end.y);
            if (state->dragging)
                shade.Exclude(Gdiplus::Rect(left, top, width, height));
            Gdiplus::SolidBrush tint(Gdiplus::Color(90, 0, 0, 0));
            g.FillRegion(&tint, &shade);
            if (state->dragging) {
                Gdiplus::Pen border(Gdiplus::Color(255, 255, 255, 255), 1.f);
                g.DrawRectangle(&border, left, top, width, height);
            }
        }
        if (!state->dragging) {
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, RGB(255, 255, 255));
            RECT hint{0, 30, state->width, 70};
            DrawTextW(dc, L"Выделите область мышью · Esc для отмены", -1, &hint, DT_CENTER | DT_SINGLELINE);
        }
        BitBlt(target, r.left, r.top, r.right - r.left, r.bottom - r.top, dc, r.left, r.top, SRCCOPY);
        EndPaint(window, &ps);
        return 0;
    }
    case WM_LBUTTONDOWN:
        state->start = state->end = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        state->dragging = true;
        SetCapture(window);
        return 0;
    case WM_MOUSEMOVE:
        if (state->dragging) {
            state->end = {std::clamp(GET_X_LPARAM(lp), 0, state->width),
                          std::clamp(GET_Y_LPARAM(lp), 0, state->height)};
            InvalidateRect(window, nullptr, FALSE);
        }
        return 0;
    case WM_LBUTTONUP:
        if (state->dragging) {
            state->end = {std::clamp(GET_X_LPARAM(lp), 0, state->width),
                          std::clamp(GET_Y_LPARAM(lp), 0, state->height)};
            state->accepted =
                std::abs(state->start.x - state->end.x) > 1 && std::abs(state->start.y - state->end.y) > 1;
            state->ready = true;
            ReleaseCapture();
        }
        return 0;
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE)
            state->ready = true;
        return 0;
    case WM_RBUTTONDOWN:
    case WM_CLOSE:
    case WM_KILLFOCUS:
        state->ready = true;
        return 0;
    }
    return DefWindowProcW(window, msg, wp, lp);
}
inline fs::path region(HWND owner, const fs::path &directory) {
    Selection s;
    s.x = GetSystemMetrics(SM_XVIRTUALSCREEN);
    s.y = GetSystemMetrics(SM_YVIRTUALSCREEN);
    s.width = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    s.height = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    HDC screen = GetDC(nullptr);
    s.screenCopy = CreateCompatibleDC(screen);
    HBITMAP image = CreateCompatibleBitmap(screen, s.width, s.height);
    auto old = SelectObject(s.screenCopy, image);
    s.frame = CreateCompatibleDC(screen);
    HBITMAP frame = CreateCompatibleBitmap(screen, s.width, s.height);
    auto oldFrame = SelectObject(s.frame, frame);
    DwmFlush();
    bool copied = image && frame && oldFrame && old &&
                  BitBlt(s.screenCopy, 0, 0, s.width, s.height, screen, s.x, s.y, SRCCOPY | CAPTUREBLT);
    fs::path result;
    WNDCLASSW cls{};
    cls.hInstance = GetModuleHandleW(nullptr);
    cls.lpfnWndProc = proc;
    cls.hCursor = LoadCursorW(nullptr, IDC_CROSS);
    cls.lpszClassName = L"IslandRegionSelect";
    RegisterClassW(&cls);
    s.window =
        copied ? CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, cls.lpszClassName, L"Выделить область",
                                 WS_POPUP, s.x, s.y, s.width, s.height, nullptr, nullptr, cls.hInstance, &s)
               : nullptr;
    if (s.window) {
        ShowWindow(s.window, SW_SHOW);
        SetForegroundWindow(s.window);
        SetFocus(s.window);
        UpdateWindow(s.window);
        MSG msg{};
        while (!s.ready) {
            int ok = GetMessageW(&msg, nullptr, 0, 0);
            if (ok <= 0) {
                if (!ok)
                    PostQuitMessage(int(msg.wParam));
                break;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        DestroyWindow(s.window);
    }
    if (s.accepted) {
        int w = std::abs(s.start.x - s.end.x), h = std::abs(s.start.y - s.end.y);
        HDC dc = CreateCompatibleDC(screen);
        HBITMAP region = CreateCompatibleBitmap(screen, w, h);
        auto prev = SelectObject(dc, region);
        BitBlt(dc, 0, 0, w, h, s.screenCopy, std::min(s.start.x, s.end.x), std::min(s.start.y, s.end.y),
               SRCCOPY);
        SelectObject(dc, prev);
        if (region) {
            SYSTEMTIME t;
            GetLocalTime(&t);
            wchar_t file[64];
            swprintf(file, 64, L"%04d%02d%02d-%02d%02d%02d-%03d.png", t.wYear, t.wMonth, t.wDay, t.wHour,
                     t.wMinute, t.wSecond, t.wMilliseconds);
            std::error_code err;
            fs::create_directories(directory, err);
            Gdiplus::Bitmap bitmap(region, nullptr);
            const CLSID png = {0x557cf406, 0x1a04, 0x11d3, {0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e}};
            if (!err && bitmap.Save((directory / file).c_str(), &png, nullptr) == Gdiplus::Ok)
                result = directory / file;
            if (OpenClipboard(owner)) {
                EmptyClipboard();
                if (SetClipboardData(CF_BITMAP, region))
                    region = nullptr;
                CloseClipboard();
            }
            if (region)
                DeleteObject(region);
        }
        DeleteDC(dc);
    }
    SelectObject(s.frame, oldFrame);
    DeleteObject(frame);
    DeleteDC(s.frame);
    SelectObject(s.screenCopy, old);
    DeleteObject(image);
    DeleteDC(s.screenCopy);
    ReleaseDC(nullptr, screen);
    return result;
}
inline LRESULT CALLBACK previewProc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    auto image = reinterpret_cast<Gdiplus::Bitmap *>(GetWindowLongPtrW(w, GWLP_USERDATA));
    switch (msg) {
    case WM_NCCREATE: {
        auto path = static_cast<const wchar_t *>(reinterpret_cast<CREATESTRUCTW *>(lp)->lpCreateParams);
        auto bitmap = std::make_unique<Gdiplus::Bitmap>(path);
        if (bitmap->GetLastStatus() != Gdiplus::Ok || !bitmap->GetWidth() || !bitmap->GetHeight())
            return FALSE;
        SetWindowLongPtrW(w, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(bitmap.release()));
        return DefWindowProcW(w, msg, wp, lp);
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint;
        HDC dc = BeginPaint(w, &paint);
        RECT client{};
        GetClientRect(w, &client);
        {
            Gdiplus::Graphics g(dc);
            g.Clear(Gdiplus::Color(255, 18, 20, 20));
            if (image) {
                float scale = std::min(float(client.right) / image->GetWidth(),
                                       float(client.bottom) / image->GetHeight());
                float width = scale * image->GetWidth(), height = scale * image->GetHeight();
                g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
                g.DrawImage(image, Gdiplus::RectF((client.right - width) / 2, (client.bottom - height) / 2,
                                                  width, height));
            }
        }
        EndPaint(w, &paint);
        return 0;
    }
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE) {
            DestroyWindow(w);
            return 0;
        }
        break;
    case WM_NCDESTROY:
        delete image;
        SetWindowLongPtrW(w, GWLP_USERDATA, 0);
        break;
    }
    return DefWindowProcW(w, msg, wp, lp);
}
inline bool preview(HWND owner, const fs::path &path) {
    WNDCLASSW cls{};
    cls.hInstance = GetModuleHandleW(nullptr);
    cls.lpfnWndProc = previewProc;
    cls.lpszClassName = L"IslandScreenshotPreview";
    cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    cls.style = CS_HREDRAW | CS_VREDRAW;
    RegisterClassW(&cls);
    auto title = L"Снимок — " + path.filename().wstring();
    HWND window = CreateWindowExW(0, cls.lpszClassName, title.c_str(), WS_OVERLAPPEDWINDOW, CW_USEDEFAULT,
                                  CW_USEDEFAULT, 750, 520, owner, nullptr, cls.hInstance,
                                  const_cast<wchar_t *>(path.c_str()));
    if (!window)
        return false;
    ShowWindow(window, SW_SHOWNORMAL);
    return true;
}
} // namespace capture
