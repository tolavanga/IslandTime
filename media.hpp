#pragma once
#include <windows.h>
#include <roapi.h>
#include <winstring.h>
#include <asyncinfo.h>
#include <shcore.h>
#include <gdiplus.h>
#include <wrl/client.h>
#include <string>
#include <memory>

// ABI subset of Windows.Media.Control, available since Windows 10 1809.
// All interfaces returned by WinRT are owned by ComPtr.
namespace media {
using Microsoft::WRL::ComPtr;
template <class T> struct Operation : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE put_Completed(IUnknown *) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Completed(IUnknown **) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetResults(T *) = 0;
};
struct StreamRef : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE Open(Operation<IInspectable *> **) = 0;
};
struct Properties : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE Title(HSTRING *) = 0;
    virtual HRESULT STDMETHODCALLTYPE Subtitle(HSTRING *) = 0;
    virtual HRESULT STDMETHODCALLTYPE AlbumArtist(HSTRING *) = 0;
    virtual HRESULT STDMETHODCALLTYPE Artist(HSTRING *) = 0;
    virtual HRESULT STDMETHODCALLTYPE Album(HSTRING *) = 0;
    virtual HRESULT STDMETHODCALLTYPE TrackNumber(int *) = 0;
    virtual HRESULT STDMETHODCALLTYPE Genres(IInspectable **) = 0;
    virtual HRESULT STDMETHODCALLTYPE TrackCount(int *) = 0;
    virtual HRESULT STDMETHODCALLTYPE Type(IInspectable **) = 0;
    virtual HRESULT STDMETHODCALLTYPE Thumbnail(StreamRef **) = 0;
};
struct Timeline : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE Start(INT64 *) = 0;
    virtual HRESULT STDMETHODCALLTYPE End(INT64 *) = 0;
    virtual HRESULT STDMETHODCALLTYPE Min(INT64 *) = 0;
    virtual HRESULT STDMETHODCALLTYPE Max(INT64 *) = 0;
    virtual HRESULT STDMETHODCALLTYPE Position(INT64 *) = 0;
};
template <class T> struct Value : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE Get(T *) = 0;
};
struct Playback : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE Controls(IInspectable **) = 0;
    virtual HRESULT STDMETHODCALLTYPE Status(int *) = 0;
    virtual HRESULT STDMETHODCALLTYPE Type(IInspectable **) = 0;
    virtual HRESULT STDMETHODCALLTYPE Repeat(Value<int> **) = 0;
    virtual HRESULT STDMETHODCALLTYPE Rate(IInspectable **) = 0;
    virtual HRESULT STDMETHODCALLTYPE Shuffle(Value<boolean> **) = 0;
};
using Action = Operation<boolean>;
struct Session : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE Source(HSTRING *) = 0;
    virtual HRESULT STDMETHODCALLTYPE PropertiesAsync(Operation<Properties *> **) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetTimeline(Timeline **) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPlayback(Playback **) = 0;
    virtual HRESULT STDMETHODCALLTYPE Play(Action **) = 0;
    virtual HRESULT STDMETHODCALLTYPE Pause(Action **) = 0;
    virtual HRESULT STDMETHODCALLTYPE Stop(Action **) = 0;
    virtual HRESULT STDMETHODCALLTYPE Record(Action **) = 0;
    virtual HRESULT STDMETHODCALLTYPE Forward(Action **) = 0;
    virtual HRESULT STDMETHODCALLTYPE Rewind(Action **) = 0;
    virtual HRESULT STDMETHODCALLTYPE Next(Action **) = 0;
    virtual HRESULT STDMETHODCALLTYPE Previous(Action **) = 0;
    virtual HRESULT STDMETHODCALLTYPE ChannelUp(Action **) = 0;
    virtual HRESULT STDMETHODCALLTYPE ChannelDown(Action **) = 0;
    virtual HRESULT STDMETHODCALLTYPE Toggle(Action **) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetRepeat(int, Action **) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetRate(double, Action **) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetShuffle(boolean, Action **) = 0;
};
struct Manager : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE Current(Session **) = 0;
};
struct Factory : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE Request(Operation<Manager *> **) = 0;
};
template <class T> bool finish(Operation<T> *op, T *result) {
    ComPtr<IAsyncInfo> info;
    if (!op || FAILED(op->QueryInterface(IID_PPV_ARGS(&info))))
        return false;
    auto deadline = GetTickCount64() + 2000;
    AsyncStatus status = Started;
    while (SUCCEEDED(info->get_Status(&status)) && status == Started) {
        if (GetTickCount64() >= deadline) {
            info->Cancel();
            return false;
        }
        Sleep(25); // On a worker only, while this request is pending.
    }
    return status == Completed && SUCCEEDED(op->GetResults(result));
}
inline std::wstring take(HSTRING s) {
    UINT32 n = 0;
    auto ptr = WindowsGetStringRawBuffer(s, &n);
    std::wstring result(ptr ? ptr : L"", n);
    WindowsDeleteString(s);
    return result;
}
struct Track {
    std::wstring title, artist;
    bool playing = false;
    long long pos = 0, length = 0;
    int shuffle = -1, repeat = -1;
    std::shared_ptr<Gdiplus::Bitmap> cover;
};
inline std::shared_ptr<Gdiplus::Bitmap> artwork(Properties *props) {
    ComPtr<StreamRef> ref;
    ComPtr<Operation<IInspectable *>> operation;
    ComPtr<IInspectable> random;
    if (FAILED(props->Thumbnail(&ref)) || !ref || FAILED(ref->Open(&operation)) ||
        !finish(operation.Get(), random.GetAddressOf()) || !random)
        return {};
    ComPtr<IStream> stream;
    if (FAILED(CreateStreamOverRandomAccessStream(random.Get(), IID_PPV_ARGS(&stream))))
        return {};
    STATSTG stat{};
    if (FAILED(stream->Stat(&stat, STATFLAG_NONAME)) || stat.cbSize.QuadPart > 8 * 1024 * 1024)
        return {};
    Gdiplus::Bitmap source(stream.Get());
    if (source.GetLastStatus() != Gdiplus::Ok || !source.GetWidth() || source.GetWidth() > 4096 ||
        source.GetHeight() > 4096)
        return {};
    auto small = std::make_shared<Gdiplus::Bitmap>(64, 64, PixelFormat32bppPARGB);
    Gdiplus::Graphics g(small.get());
    g.DrawImage(&source, 0, 0, 64, 64);
    return small;
}
inline Track read(int command, const Track &previous) {
    Track result;
    constexpr wchar_t name[] = L"Windows.Media.Control.GlobalSystemMediaTransportControlsSessionManager";
    const GUID iid = {0x2050c4ee, 0x11a0, 0x57de, {0xae, 0xd7, 0xc9, 0x7c, 0x70, 0x33, 0x82, 0x45}};
    HSTRING className = nullptr;
    WindowsCreateString(name, ARRAYSIZE(name) - 1, &className);
    ComPtr<Factory> factory;
    HRESULT hr = RoGetActivationFactory(className, iid, reinterpret_cast<void **>(factory.GetAddressOf()));
    WindowsDeleteString(className);
    ComPtr<Operation<Manager *>> request;
    ComPtr<Manager> manager;
    ComPtr<Session> session;
    if (FAILED(hr) || FAILED(factory->Request(&request)) || !finish(request.Get(), manager.GetAddressOf()) ||
        FAILED(manager->Current(&session)) || !session)
        return result;
    if (command) {
        ComPtr<Action> action;
        if (command == 1)
            session->Previous(&action);
        if (command == 2)
            session->Toggle(&action);
        if (command == 3)
            session->Next(&action);
        if (command == 4 && previous.shuffle >= 0)
            session->SetShuffle(previous.shuffle == 0, &action);
        if (command == 5 && previous.repeat >= 0)
            session->SetRepeat((previous.repeat + 1) % 3, &action);
        boolean ok = false;
        finish(action.Get(), &ok);
    }
    ComPtr<Operation<Properties *>> pending;
    ComPtr<Properties> props;
    if (SUCCEEDED(session->PropertiesAsync(&pending)) && finish(pending.Get(), props.GetAddressOf()) &&
        props) {
        HSTRING title = nullptr, artist = nullptr;
        props->Title(&title);
        props->Artist(&artist);
        result.title = take(title);
        result.artist = take(artist);
        result.cover = (result.title == previous.title && result.artist == previous.artist)
                           ? previous.cover
                           : artwork(props.Get());
    }
    ComPtr<Playback> play;
    int status = 0;
    if (SUCCEEDED(session->GetPlayback(&play)) && play) {
        play->Status(&status);
        ComPtr<Value<int>> repeat;
        ComPtr<Value<boolean>> shuffle;
        if (SUCCEEDED(play->Repeat(&repeat)) && repeat)
            repeat->Get(&result.repeat);
        boolean value = false;
        if (SUCCEEDED(play->Shuffle(&shuffle)) && shuffle && SUCCEEDED(shuffle->Get(&value)))
            result.shuffle = value;
    }
    result.playing = status == 4;
    ComPtr<Timeline> timeline;
    INT64 start = 0, end = 0, pos = 0;
    if (SUCCEEDED(session->GetTimeline(&timeline)) && timeline) {
        timeline->Start(&start);
        timeline->End(&end);
        timeline->Position(&pos);
        result.length = (end - start) / 10000000;
        result.pos = (pos - start) / 10000000;
    }
    return result;
}
} // namespace media
