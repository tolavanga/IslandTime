#pragma once
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdint>

// A top-down premultiplied BGRA surface for UpdateLayeredWindow.
struct Layer {
    HDC dc = nullptr;
    HBITMAP bitmap = nullptr;
    HGDIOBJ original = nullptr;
    uint32_t *pixels = nullptr;
    int width = 0, height = 0;
    Layer() = default;
    Layer(const Layer &) = delete;
    Layer &operator=(const Layer &) = delete;
    ~Layer() { reset(); }
    void reset() {
        if (original) SelectObject(dc, original);
        if (bitmap) DeleteObject(bitmap);
        if (dc) DeleteDC(dc);
        dc = nullptr;
        bitmap = nullptr;
        original = nullptr;
        pixels = nullptr;
        width = height = 0;
    }
    bool resize(int w, int h) {
        if (w == width && h == height && pixels) return true;
        reset();
        BITMAPINFO info{};
        info.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB};
        dc = CreateCompatibleDC(nullptr);
        void *data = nullptr;
        if (dc) bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &data, nullptr, 0);
        if (bitmap) original = SelectObject(dc, bitmap);
        if (!original || !data) {
            reset();
            return false;
        }
        pixels = static_cast<uint32_t *>(data);
        width = w;
        height = h;
        return true;
    }
};

// Interpolate two premultiplied pixels with eight bits of fractional precision.
inline uint32_t mixPixels(uint32_t a, uint32_t b, unsigned weight) {
    constexpr uint32_t rb = 0x00ff00ff;
    unsigned inv = 256 - weight;
    return ((((a & rb) * inv + (b & rb) * weight) >> 8) & rb) |
           (((((a >> 8) & rb) * inv + ((b >> 8) & rb) * weight)) & 0xff00ff00);
}

// Reveal the two cached views inside a growing capsule. Only the visible rows
// are touched. With a fully visible panel the interior is a plain row copy.
inline void revealLayers(Layer &out, const Layer &compact, const Layer &panel,
                         int w, int h, float progress, float radius, uint32_t bg) {
    const bool showPanel = progress >= .32f;
    const auto &image = showPanel ? panel : compact;
    int left = (w - image.width) / 2;
    int top = showPanel ? 0 : (h - compact.height) / 2;
    float fade = showPanel ? (progress - .32f) / .55f : 1 - progress / .32f;
    unsigned weight = unsigned(256 * std::clamp(fade, 0.f, 1.f));
    radius = std::min(radius, h * .5f);
    for (int y = 0; y < h; ++y) {
        auto row = out.pixels + y * out.width;
        float dy = std::max(0.f, radius - std::min(y + .5f, h - y - .5f));
        float inset = radius - std::sqrt(std::max(0.f, radius * radius - dy * dy));
        int edge = std::clamp(int(inset), 0, (w - 1) / 2);
        std::fill_n(row, edge, 0);
        std::fill(row + w - edge, row + w, 0);
        int start = std::max(edge, left), end = std::min(w - edge, left + image.width);
        if (weight && y >= top && y < top + image.height && start < end) {
            std::fill(row + edge, row + start, bg);
            auto src = image.pixels + (y - top) * image.width + (start - left);
            if (weight == 256) std::copy_n(src, end - start, row + start);
            else for (int x = start; x < end; ++x) row[x] = mixPixels(bg, *src++, weight);
            std::fill(row + end, row + w - edge, bg);
        } else {
            std::fill(row + edge, row + w - edge, bg);
        }
        unsigned coverage = unsigned(256 * (1 - (inset - edge)));
        row[edge] = mixPixels(0, row[edge], coverage);
        row[w - edge - 1] = mixPixels(0, row[w - edge - 1], coverage);
    }
}
