#pragma once
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>
#include <atomic>
#include <thread>

namespace recording {
using Microsoft::WRL::ComPtr;
inline HRESULT format(IMFMediaType **result, GUID subtype, UINT w, UINT h) {
    ComPtr<IMFMediaType> type;
    HRESULT hr = MFCreateMediaType(&type);
    if (SUCCEEDED(hr))
        hr = type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    if (SUCCEEDED(hr))
        hr = type->SetGUID(MF_MT_SUBTYPE, subtype);
    if (SUCCEEDED(hr))
        hr = MFSetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, w, h);
    if (SUCCEEDED(hr))
        hr = MFSetAttributeRatio(type.Get(), MF_MT_FRAME_RATE, 15, 1);
    if (SUCCEEDED(hr))
        hr = MFSetAttributeRatio(type.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    if (SUCCEEDED(hr))
        hr = type->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    if (SUCCEEDED(hr) && subtype == MFVideoFormat_H264)
        hr = type->SetUINT32(MF_MT_AVG_BITRATE, 3000000);
    if (SUCCEEDED(hr))
        *result = type.Detach();
    return hr;
}
inline HRESULT encode(const wchar_t *path, const std::atomic<bool> &stop) {
    int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    if (sw < 2 || sh < 2)
        return E_FAIL;
    int w = std::min(sw, 1280) & ~1, h = std::max(2, (sh * w / sw) & ~1);
    DWORD bytes = w * h * 4;
    ComPtr<IMFSinkWriter> writer;
    ComPtr<IMFMediaType> out, in;
    HRESULT hr = MFCreateSinkWriterFromURL(path, nullptr, nullptr, &writer);
    DWORD stream = 0;
    if (SUCCEEDED(hr))
        hr = format(&out, MFVideoFormat_H264, w, h);
    if (SUCCEEDED(hr))
        hr = writer->AddStream(out.Get(), &stream);
    if (SUCCEEDED(hr))
        hr = format(&in, MFVideoFormat_RGB32, w, h);
    if (SUCCEEDED(hr))
        hr = writer->SetInputMediaType(stream, in.Get(), nullptr);
    if (SUCCEEDED(hr))
        hr = writer->BeginWriting();
    if (FAILED(hr))
        return hr;
    HDC screen = GetDC(nullptr), dc = CreateCompatibleDC(screen);
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), w, h, 1, 32, BI_RGB};
    void *bits = nullptr;
    auto bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    auto old = SelectObject(dc, bitmap);
    if (!bits || !old)
        hr = E_FAIL;
    SetStretchBltMode(dc, HALFTONE);
    auto start = GetTickCount64();
    while (SUCCEEDED(hr) && !stop.load()) {
        LONGLONG stamp = (GetTickCount64() - start) * 10000;
        if (!StretchBlt(dc, 0, 0, w, h, screen, 0, 0, sw, sh, SRCCOPY | CAPTUREBLT)) {
            hr = E_FAIL;
            break;
        }
        GdiFlush();
        ComPtr<IMFMediaBuffer> buffer;
        ComPtr<IMFSample> sample;
        hr = MFCreateMemoryBuffer(bytes, &buffer);
        BYTE *data = nullptr;
        if (SUCCEEDED(hr))
            hr = buffer->Lock(&data, nullptr, nullptr);
        if (SUCCEEDED(hr)) {
            memcpy(data, bits, bytes);
            hr = buffer->Unlock();
        }
        if (SUCCEEDED(hr))
            hr = buffer->SetCurrentLength(bytes);
        if (SUCCEEDED(hr))
            hr = MFCreateSample(&sample);
        if (SUCCEEDED(hr))
            hr = sample->AddBuffer(buffer.Get());
        if (SUCCEEDED(hr))
            hr = sample->SetSampleTime(stamp);
        if (SUCCEEDED(hr))
            hr = sample->SetSampleDuration(10000000 / 15);
        if (SUCCEEDED(hr))
            hr = writer->WriteSample(stream, sample.Get());
        auto delay = 66 - (static_cast<LONGLONG>(GetTickCount64() - start) - stamp / 10000);
        if (delay > 0)
            Sleep(DWORD(delay));
    }
    SelectObject(dc, old);
    DeleteObject(bitmap);
    DeleteDC(dc);
    ReleaseDC(nullptr, screen);
    HRESULT end = writer->Finalize();
    return FAILED(hr) ? hr : end;
}
} // namespace recording
