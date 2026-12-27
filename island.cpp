#define NOMINMAX
#include "platform.hpp"
#include "paint.hpp"
#include "layer.hpp"
#include "prompt.hpp"
#include <chrono>
#include "media.hpp"
#include "notifications.hpp"
#include "capture.hpp"
#include "recording.hpp"
#include <mmsystem.h>
#include <windowsx.h>
#include <shellapi.h>
#include <atomic>
#include <thread>
#include <deque>
#include <iomanip>
#include <cmath>

using namespace island;
using namespace ui;
namespace {
const wchar_t *months[] = {L"Январь", L"Февраль", L"Март",     L"Апрель",  L"Май",    L"Июнь",
                           L"Июль",   L"Август",  L"Сентябрь", L"Октябрь", L"Ноябрь", L"Декабрь"};
const wchar_t *gen[] = {L"января", L"февраля", L"марта",    L"апреля",  L"мая",    L"июня",
                        L"июля",   L"августа", L"сентября", L"октября", L"ноября", L"декабря"};
const wchar_t *weekdays[] = {L"воскресенье", L"понедельник", L"вторник", L"среда",
                             L"четверг",     L"пятница",     L"суббота"};
const wchar_t *tabs[] = {L"Главная", L"Таймер", L"Фокус", L"Итоги", L"Пуск", L"Заметки", L"Дизайн"};
const wchar_t *themeNames[] = {L"Классика", L"Мята",    L"Сумерки", L"Красный",    L"Зелёный", L"Жёлтый",
                               L"Лиловый",  L"Розовый", L"Светлая", L"Синяя ночь", L"Графит"};
std::wstring two(long long n) { return (n < 10 ? L"0" : L"") + std::to_wstring(n); }
std::wstring duration(long long s) {
    if (s < 60)
        return std::to_wstring(s) + L" с";
    if (s < 3600)
        return std::to_wstring(s / 60) + L" мин";
    return std::to_wstring(s / 3600) + L" ч " + two(s / 60 % 60) + L" м";
}
std::wstring digital(long long s, bool hours = false) {
    s = std::max(0LL, s);
    return hours || s >= 3600 ? two(s / 3600) + L":" + two(s / 60 % 60) + L":" + two(s % 60)
                              : two(s / 60) + L":" + two(s % 60);
}
long long sum(const Apps &apps) {
    long long s = 0;
    for (auto &a : apps)
        s += a.second;
    return s;
}
std::wstring dateLabel(Date d, Period p) {
    if (p == Period::Year)
        return std::to_wstring(d.y);
    if (p == Period::Month)
        return std::wstring(months[d.m - 1]) + L" " + std::to_wstring(d.y);
    return std::to_wstring(d.d) + L" " + gen[d.m - 1] + L" " + std::to_wstring(d.y);
}
constexpr UINT mediaMessage = WM_APP + 10, toastMessage = WM_APP + 11;
constexpr UINT trayMessage = WM_APP + 12;
const UINT taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
enum TimerId { Accounting = 1, Motion, VisibleClock, Wakeup, ToastRead, MusicWave };
struct Clock {
    long long value = 0;
    ULONGLONG since = 0;
    bool running = false;
    long long elapsed() const {
        return value + (running ? static_cast<long long>((GetTickCount64() - since) / 1000) : 0);
    }
    void toggle() {
        if (running)
            value = elapsed();
        else
            since = GetTickCount64();
        running = !running;
    }
};
struct App {
    HWND w = nullptr;
    Storage store, songs;
    History history, focusHistory, songHistory;
    Sample lastTrack{};
    HWND lastExternal = nullptr;
    int detail = 0;
    std::vector<std::pair<int, fs::path>> captures;
    Prefs prefs;
    HWINEVENTHOOK frontHook = nullptr, showHook = nullptr, locationHook = nullptr;
    HWND fullscreenWatch = nullptr;
    bool locked = false, sleeping = false, hidden = false;
    bool inTray = false, trayReady = false, selecting = false;
    Sample prev{};
    std::string app = "Windows";
    bool animating = false, recordingNow = false;
    HANDLE frameTimer = nullptr;
    using MotionClock = std::chrono::steady_clock;
    MotionClock::time_point animStart, nextFrame;
    double motionMs = 220;
    Layer compactLayer, panelLayer, motionLayer;
    float layoutScale = 1.10f;
    void updateScale() {
        layoutScale = dpi * 1.10f;
        MONITORINFO m{sizeof(m)};
        if (GetMonitorInfoW(MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY), &m)) {
            float availableWidth = float(m.rcWork.right - m.rcWork.left);
            float availableHeight = m.rcWork.bottom - m.rcWork.top - 8 * dpi;
            if (availableWidth > 0 && availableHeight > 0)
                layoutScale = std::min({layoutScale, availableWidth / 470, availableHeight / 346});
        }
    }
    std::thread recorder;
    std::atomic<bool> stopRecording{false};
    bool ownForeground = false;
    std::map<std::wstring, std::string> appCache;
    Date today{}, selected{};
    Period period = Period::Day;
    bool follow = true, open = false, stopwatch = false, focus = false, startup = false;
    int tab = 0, offset = 0, remind = 15, timerSeconds = 1500, kfocus = -1;
    Clock timer, watch, focusClock;
    float progress = 0, from = 0, dpi = 1;
    ULONGLONG lastSave = 0, lastMedia = 0;
    bool clockOn = false, waveOn = false, modal = false, saveError = false;
    std::wstring noticeTitle, noticeText;
    ULONGLONG noticeUntil = 0;
    notifications::Toast incoming;
    HWND pendingToast = nullptr;
    media::Track track;
    std::thread mediaWorker, toastWorker;
    bool mediaBusy = false, toastBusy = false;
    struct MediaCommand { int action; double fraction; std::wstring session; };
    std::deque<MediaCommand> mediaCommands;
    std::unique_ptr<Bitmap> photo, blur;
    std::vector<Hit> hits;
    DWORD cpu = 0, ram = 0;
    ULONGLONG cpuIdle = 0, cpuTotal = 0;
    struct Icon {
        HICON handle = nullptr;
        ~Icon() {
            if (handle)
                DestroyIcon(handle);
        }
    };
    std::map<std::string, std::unique_ptr<Icon>> icons;
    bool visible() const { return !hidden && !locked && !sleeping && !inTray && !selecting; }
    void sampleNow() {
        auto now = sample();
        if (!ownForeground && !locked && !sleeping && prev.wall) {
            account(history, prev, now, app);
            if (focus)
                account(focusHistory, prev, now, app);
        }
        prev = now;
        today = date(local(now.wall));
        if (follow)
            selected = today;
    }
    void save() {
        bool primary = store.save(history);
        bool musicOk = songs.save(songHistory);
        saveError = !primary || !musicOk;
        lastSave = GetTickCount64();
    }
    void settings() {
        if (!prefs.save())
            showNotice(L"Не удалось сохранить", L"Проверьте доступ к папке IslandTime.");
    }
    void setForeground(HWND foreground) {
        sampleNow();
        DWORD pid = 0;
        GetWindowThreadProcessId(foreground, &pid);
        ownForeground = pid == GetCurrentProcessId();
        if (foreground && !ownForeground) {
            lastExternal = foreground;
            auto path = processPath(foreground);
            if (path.empty())
                app = "Windows";
            else {
                auto it = appCache.find(path);
                if (it == appCache.end()) {
                    auto name = utf8(product(path));
                    if (name.empty())
                        name = "Windows";
                    it = appCache.emplace(path, name).first;
                    if (icons.size() < 64 && !icons.count(name)) {
                        SHFILEINFOW fi{};
                        if (SHGetFileInfoW(path.c_str(), 0, &fi, sizeof(fi), SHGFI_ICON | SHGFI_LARGEICON) &&
                            fi.hIcon) {
                            auto icon = std::make_unique<Icon>();
                            icon->handle = fi.hIcon;
                            icons[name] = std::move(icon);
                        }
                    }
                }
                app = it->second;
            }
        }
        updateFullscreen();
    }
    void watchLocation(HWND window);
    void updateFullscreen() {
        HWND current = GetForegroundWindow();
        bool next = prefs.hideFull && fullScreen(current);
        // Keep watching mode changes on this window until focus moves away.
        if (next)
            watchLocation(current);
        else if (!prefs.hideFull || current != fullscreenWatch)
            watchLocation(nullptr);
        if (hidden != next) {
            hidden = next;
            display();
        }
    }
    void placeBehind(HWND foreground) {
        DWORD pid = 0;
        GetWindowThreadProcessId(foreground, &pid);
        if (visible() && pid && pid != GetCurrentProcessId() && foreground != GetShellWindow() &&
            !(GetWindowLongPtrW(foreground, GWL_EXSTYLE) & WS_EX_TOPMOST))
            SetWindowPos(w, foreground, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
    void display() {
        if (!visible()) {
            animating = false;
            KillTimer(w, Motion);
            progress = open ? 1.f : 0.f;
            motionLayer.reset();
            panelLayer.reset();
        }
        ShowWindow(w, visible() ? SW_SHOWNOACTIVATE : SW_HIDE);
        placeBehind(GetForegroundWindow());
        schedule();
        if (visible())
            draw();
    }
    void registerTray() {
        NOTIFYICONDATAW icon{sizeof(icon)};
        icon.hWnd = w;
        icon.uID = 1;
        icon.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
        icon.uCallbackMessage = trayMessage;
        icon.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(201));
        lstrcpynW(icon.szTip, L"Остров", ARRAYSIZE(icon.szTip));
        trayReady = Shell_NotifyIconW(NIM_ADD, &icon) != FALSE;
    }
    void minimizeToTray() {
        if (!trayReady) {
            toggle(false);
            return;
        }
        inTray = true;
        animating = false;
        KillTimer(w, Motion);
        open = false;
        progress = 0;
        display();
    }
    void reveal(bool totals = false) {
        if (selecting || locked || sleeping)
            return;
        inTray = false;
        hidden = false;
        display();
        SetForegroundWindow(w);
        if (totals)
            switchTab(3);
        toggle(true);
    }
    void menu(bool tray) {
        if (selecting)
            return;
        HMENU menu = CreatePopupMenu();
        if (!menu)
            return;
        AppendMenuW(menu, MF_STRING, 1, tray ? L"Показать остров" : open ? L"Свернуть" : L"Раскрыть");
        AppendMenuW(menu, MF_STRING, 2, L"Итоги");
        if (trayReady && !inTray)
            AppendMenuW(menu, MF_STRING, 4, L"Скрыть в трей");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, 3, L"Выйти");
        POINT pt{};
        GetCursorPos(&pt);
        SetForegroundWindow(w);
        int id = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, w, nullptr);
        DestroyMenu(menu);
        PostMessageW(w, WM_NULL, 0, 0);
        if (id == 1) {
            if (tray)
                reveal();
            else
                toggle(!open);
        } else if (id == 2) {
            reveal(true);
        } else if (id == 3) {
            PostMessageW(w, WM_CLOSE, 0, 0);
        } else if (id == 4) {
            minimizeToTray();
        }
    }
    void usage() {
        FILETIME a{}, b{}, c{};
        if (GetSystemTimes(&a, &b, &c)) {
            auto val = [](FILETIME t) { return (ULONGLONG(t.dwHighDateTime) << 32) | t.dwLowDateTime; };
            auto idle = val(a), total = val(b) + val(c);
            if (cpuTotal && total > cpuTotal)
                cpu = DWORD(100.0 * (1.0 - double(idle - cpuIdle) / double(total - cpuTotal)));
            cpuTotal = total;
            cpuIdle = idle;
        }
        MEMORYSTATUSEX m{sizeof(m)};
        if (GlobalMemoryStatusEx(&m))
            ram = m.dwMemoryLoad;
    }
    void music(int command = 0, double fraction = 0) {
        if (mediaBusy) {
            if (command && mediaCommands.size() < 16) mediaCommands.push_back({command, fraction, track.sessionId});
            return;
        }
        if (mediaWorker.joinable())
            mediaWorker.join();
        lastMedia = GetTickCount64();
        mediaBusy = true;
        mediaWorker = std::thread([this, command, fraction, previous = track] {
            auto hr = RoInitialize(RO_INIT_MULTITHREADED);
            auto result = new media::Track(SUCCEEDED(hr) ? media::read(command, previous, fraction) : media::Track{});
            if (!PostMessageW(w, mediaMessage, 0, reinterpret_cast<LPARAM>(result)))
                delete result;
            if (SUCCEEDED(hr))
                RoUninitialize();
        });
    }
    void inspectToast(HWND win, bool invoke = false) {
        if (toastBusy || !prefs.alerts || focus || !visible())
            return;
        if (toastWorker.joinable())
            toastWorker.join();
        toastBusy = true;
        toastWorker = std::thread([this, win, invoke, old = incoming] {
            auto hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            auto item = new notifications::Toast(
                SUCCEEDED(hr) ? notifications::read(win, invoke ? &old : nullptr) : notifications::Toast{});
            if (!PostMessageW(w, toastMessage, invoke, reinterpret_cast<LPARAM>(item)))
                delete item;
            if (SUCCEEDED(hr))
                CoUninitialize();
        });
    }
    void loadPhoto() {
        photo.reset();
        if (prefs.background == 2 && !prefs.photo.empty()) {
            auto src = std::make_unique<Bitmap>(prefs.photo.c_str());
            if (src->GetLastStatus() == Ok) {
                photo = std::make_unique<Bitmap>(480, 360, PixelFormat32bppPARGB);
                Graphics g(photo.get());
                g.DrawImage(src.get(), 0, 0, 480, 360);
            }
        }
    }
    void readCaptures() {
        captures.clear();
        std::error_code err;
        for (fs::directory_iterator it(store.directory / L"Снимки", err), end; it != end && !err;
             it.increment(err)) {
            const auto &path = it->path();
            auto stem = path.stem().wstring();
            if (path.extension() != L".png" || stem.size() != 19 || stem[8] != L'-' ||
                stem.substr(0, 8).find_first_not_of(L"0123456789") != std::wstring::npos)
                continue;
            captures.emplace_back(std::stoi(stem.substr(0, 8)), path);
        }
        std::sort(captures.rbegin(), captures.rend());
    }
    void record() {
        if (recordingNow) {
            stopRecording = true;
            return;
        }
        if (recorder.joinable())
            recorder.join();
        auto folder = store.directory / L"Видео";
        std::error_code error;
        fs::create_directories(folder, error);
        if (error) {
            showNotice(L"Запись", L"Не удалось создать папку Видео.");
            return;
        }
        auto path = folder / (std::to_wstring(std::time(nullptr)) + L"-" + std::to_wstring(GetTickCount64()) +
                              L".mp4");
        stopRecording = false;
        recordingNow = true;
        recorder = std::thread([this, path] {
            HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            HRESULT hr = SUCCEEDED(com) ? MFStartup(MF_VERSION) : com;
            if (SUCCEEDED(hr)) {
                hr = recording::encode(path.c_str(), stopRecording);
                MFShutdown();
            }
            if (SUCCEEDED(com))
                CoUninitialize();
            if (FAILED(hr)) {
                std::error_code ignored;
                fs::remove(path, ignored);
            }
            PostMessageW(w, WM_APP + 24, SUCCEEDED(hr), 0);
        });
        toggle(false);
        draw();
    }
    void captureMenu() {
        HMENU m = CreatePopupMenu();
        AppendMenuW(m, MF_STRING, 1, L"Снимок области");
        AppendMenuW(m, MF_STRING, 2, L"Перевести текст на снимке");
        AppendMenuW(m, MF_STRING, 3, recordingNow ? L"Остановить запись" : L"Записать основной экран");
        POINT pt;
        GetCursorPos(&pt);
        modal = true;
        int cmd = TrackPopupMenu(m, TPM_RETURNCMD, pt.x, pt.y, 0, w, nullptr);
        modal = false;
        DestroyMenu(m);
        if (cmd == 1 || cmd == 2)
            snip(cmd == 2);
        if (cmd == 3)
            record();
    }
    void snip(bool translate = false) {
        if (modal)
            return;
        modal = selecting = true;
        animating = false;
        KillTimer(w, Motion);
        open = false;
        progress = 0;
        display();
        auto result = capture::region(w, store.directory / L"Снимки");
        modal = selecting = false;
        if (!IsWindow(w))
            return;
        readCaptures();
        display();
        if (translate && !result.empty()) {
            wchar_t exe[32768]{};
            GetModuleFileNameW(nullptr, exe, ARRAYSIZE(exe));
            auto script = fs::path(exe).parent_path() / L"translate.ps1";
            std::wstring args = L"-NoProfile -STA -ExecutionPolicy Bypass -File \"" + script.wstring() +
                                L"\" -Image \"" + result.wstring() + L"\"";
            wchar_t sys[MAX_PATH]{};
            GetSystemDirectoryW(sys, MAX_PATH);
            auto powershell = fs::path(sys) / L"WindowsPowerShell" / L"v1.0" / L"powershell.exe";
            if (!fs::exists(script) ||
                reinterpret_cast<INT_PTR>(
                    ShellExecuteW(w, L"open", powershell.c_str(), args.c_str(), nullptr, SW_HIDE)) <= 32)
                showNotice(L"Перевод", L"Не удалось запустить модуль перевода.");
        } else if (!result.empty())
            showNotice(L"Снимок сохранён", L"Итоги → Снимки");
    }
    void alertSound() {
        if (!prefs.sound)
            return;
        if (prefs.soundFile.empty() ||
            !PlaySoundW(prefs.soundFile.c_str(), nullptr, SND_FILENAME | SND_ASYNC | SND_NODEFAULT))
            MessageBeep(MB_ICONASTERISK);
    }
    void receiveTrack(media::Track next) {
        auto now = sample();
        auto elapsed = now.wall - lastTrack.wall;
        if (prefs.logMusic && !locked && !sleeping && lastTrack.wall && elapsed > 0 && elapsed < 46 &&
            std::abs(elapsed * 1000 - (now.awakeMs - lastTrack.awakeMs)) < 2500 && track.playing &&
            next.playing && !track.title.empty() && next.title == track.title &&
            next.artist == track.artist) {
            auto name = utf8(track.artist.empty() ? track.title : track.artist + L" — " + track.title);
            for (auto &c : name)
                if (c == '\n' || c == '\r' || c == '\t')
                    c = ' ';
            songHistory.add(lastTrack.wall, now.wall, name);
        }
        lastTrack = now;
        track = std::move(next);
    }
    void captureBlur() {
        blur.reset();
        if (prefs.background != 1)
            return;
        HDC screen = GetDC(nullptr), dc = CreateCompatibleDC(screen);
        HBITMAP small = CreateCompatibleBitmap(screen, 24, 18);
        auto old = SelectObject(dc, small);
        int width = int(470 * layoutScale), height = int(346 * layoutScale);
        SetStretchBltMode(dc, HALFTONE);
        SetBrushOrgEx(dc, 0, 0, nullptr);
        StretchBlt(dc, 0, 0, 24, 18, screen, (GetSystemMetrics(SM_CXSCREEN) - width) / 2, int(8 * dpi), width,
                   height, SRCCOPY);
        SelectObject(dc, old);
        blur.reset(Bitmap::FromHBITMAP(small, nullptr));
        DeleteObject(small);
        DeleteDC(dc);
        ReleaseDC(nullptr, screen);
    }
    void toggle(bool expand, bool restoreFocus = true) {
        if (open == expand)
            return;
        open = expand;
        kfocus = -1;
        from = progress;
        bool reversing = animating;
        BOOL animate = TRUE;
        SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animate, 0);
        if (open) {
            clearNotice();
            if (!reversing) captureBlur();
            sampleNow();
            if (tab == 0) {
                usage();
                music();
            }
        }
        if (restoreFocus && !open && GetActiveWindow() == w && GetForegroundWindow() == w &&
            IsWindow(lastExternal))
            SetForegroundWindow(lastExternal);
        if (animate && visible() && (reversing || prepareMotion())) {
            animating = true;
            hits.clear();
            motionMs = std::max(80., 220. * std::abs((open ? 1.f : 0.f) - from));
            animStart = nextFrame = MotionClock::now();
            if (!frameTimer)
                SetTimer(w, Motion, 15, nullptr);
        } else {
            progress = open ? 1 : 0;
            animating = false;
            KillTimer(w, Motion);
        }
        schedule();
        draw();
    }
    void switchTab(int n) {
        tab = n;
        offset = 0;
        kfocus = -1;
        sampleNow();
        if (tab == 0) {
            usage();
            music();
        }
        if (tab == 6)
            startup = autorun();
        schedule();
        draw();
    }
    void clearNotice() {
        noticeUntil = 0;
        noticeText.clear();
        incoming = {};
    }
    void showNotice(std::wstring title, std::wstring text) {
        if (title != incoming.source || text != incoming.text)
            incoming = {};
        noticeTitle = std::move(title);
        noticeText = std::move(text);
        noticeUntil = GetTickCount64() + 9000;
        if (visible()) {
            schedule();
            draw();
        }
    }
    void schedule() {
        bool wave = visible() && !open && !animating && !noticeUntil && track.playing;
        if (wave != waveOn) {
            if (wave)
                waveOn = SetTimer(w, MusicWave, 33, nullptr) != 0;
            else {
                KillTimer(w, MusicWave);
                waveOn = false;
            }
        }
        bool ticking = stopwatch ? watch.running : timer.running;
        bool need = visible() && (noticeUntil || (open ? ((tab == 0 && track.playing) ||
                                                          (tab == 1 && ticking) || (tab == 2 && focus))
                                                       : (timer.running || (stopwatch && watch.running))));
        if (need != clockOn) {
            clockOn = need;
            if (need)
                SetTimer(w, VisibleClock, 1000, nullptr);
            else
                KillTimer(w, VisibleClock);
        }
        KillTimer(w, Wakeup);
        long long wait = 0;
        auto soon = [&](long long s) {
            if (!wait || s < wait)
                wait = std::max(1LL, s);
        };
        if (timer.running)
            soon(timerSeconds - timer.elapsed());
        for (const auto &n : prefs.notes)
            if (!n.done && n.due)
                soon(n.due - std::time(nullptr));
        if (wait)
            SetTimer(w, Wakeup, UINT(std::min(wait, 86400LL) * 1000), nullptr);
    }
    void deadlines() {
        if (timer.running && timer.elapsed() >= timerSeconds) {
            timer = {};
            alertSound();
            showNotice(L"Таймер", L"Время вышло");
        }
        std::wstring due;
        for (auto &n : prefs.notes)
            if (!n.done && n.due && n.due <= std::time(nullptr)) {
                if (!due.empty())
                    due += L" · ";
                due += n.text;
                n.due = 0;
            }
        if (!due.empty()) {
            settings();
            alertSound();
            showNotice(L"Напоминание", due);
        }
        if (noticeUntil && GetTickCount64() >= noticeUntil)
            clearNotice();
        schedule();
    }
    void badge(Canvas &c, const std::string &name, float x, float y, float side) {
        auto it = icons.find(name);
        if (it != icons.end()) {
            Bitmap icon(it->second->handle);
            if (icon.GetLastStatus() == Ok) {
                c.g.DrawImage(&icon, RectF(x, y, side, side));
                return;
            }
        }
        const DWORD colors[] = {0x346ee6, 0x7752c9, 0xc45c46, 0x317e78, 0x5169a5};
        c.box(x, y, side, side, 7, colors[std::hash<std::string>{}(name) % 5]);
        c.label(wide(name).substr(0, 1), x, y, side, side, side * .54f, 0xffffff, true, 1);
    }
    void rankings(Canvas &c, const Apps &apps, float y, int maxRows) {
        std::vector<std::pair<std::string, long long>> list(apps.begin(), apps.end());
        std::sort(list.begin(), list.end(), [](auto &a, auto &b) {
            return a.second == b.second ? a.first < b.first : a.second > b.second;
        });
        long long total = sum(apps);
        offset = std::clamp(offset, 0, std::max(0, int(list.size()) - maxRows));
        if (list.empty()) {
            c.label(L"За этот период активности пока нет", 24, y, 422, 56, 14, c.t.muted, false, 1);
            return;
        }
        for (int i = offset; i < std::min(int(list.size()), offset + maxRows); i++) {
            auto &item = list[i];
            float top = y + (i - offset) * 37;
            c.box(24, top, 422, 32, 12, c.t.card);
            GraphicsPath clip;
            rounded(clip, {24, top, 422, 32}, 12);
            auto state = c.g.Save();
            c.g.SetClip(&clip, CombineModeIntersect);
            c.box(24, top, 422.f * float(item.second) / total, 32, 0, c.t.text, i == offset ? 52 : 36);
            c.g.Restore(state);
            c.box(34, top + 7, 18, 18, 9, c.t.active);
            c.label(std::to_wstring(i + 1), 34, top + 7, 18, 18, 10, c.t.bg, true, 1);
            badge(c, item.first, 60, top + 5, 22);
            c.label(wide(item.first), 90, top, 184, 32, 13, c.t.text, true);
            c.label(duration(item.second), 275, top, 105, 32, 13, c.t.text, true, 2);
            c.label(std::to_wstring(std::lround(100. * item.second / total)) + L"%", 384, top, 49, 32, 11,
                    c.t.muted, false, 2);
        }
    }
    void navigate(int delta) {
        auto candidate = step(selected, period, delta);
        auto earliest = history.records.empty() ? today : Date::decode(history.records.begin()->first);
        if (tab == 3 && detail == 1 && !songHistory.records.empty())
            earliest = Date::decode(songHistory.records.begin()->first);
        if (tab == 3 && detail == 2 && !captures.empty())
            earliest = Date::decode(captures.back().first);
        if (candidate.key() < start(earliest, period).key() || candidate.key() > start(today, period).key())
            return;
        selected = candidate;
        follow = candidate.key() == start(today, period).key();
        offset = 0;
        draw();
    }
    void home(Canvas &c) {
        auto time = local(std::time(nullptr));
        auto totals = history.totals(today, Period::Day);
        c.box(16, 58, 244, 78, 17, c.t.card);
        c.box(267, 58, 187, 78, 17, c.t.card);
        c.box(16, 204, 438, 129, 18, c.t.card);
        c.label(two(time.tm_hour) + L":" + two(time.tm_min), 31, 57, 214, 55, 42, c.t.text, true);
        c.label(std::wstring(weekdays[time.tm_wday]) + L", " + std::to_wstring(today.d) + L" " +
                    gen[today.m - 1],
                33, 108, 217, 21, 13, c.t.muted);
        Pen ring(color(c.t.nav, int(c.alpha * 255)), 4);
        c.g.DrawEllipse(&ring, 284.f, 79.f, 34.f, 34.f);
        Pen fill(color(c.t.active, int(c.alpha * 255)), 4);
        fill.SetStartCap(LineCapRound);
        fill.SetEndCap(LineCapRound);
        c.g.DrawArc(&fill, 284.f, 79.f, 34.f, 34.f, -90.f, 3.6f * cpu);
        c.label(L"ЦП " + std::to_wstring(cpu) + L"%", 320, 68, 118, 32, 20, c.t.text, true, 2);
        c.label(L"ОЗУ " + std::to_wstring(ram) + L"%", 320, 98, 118, 21, 13, c.t.muted, false, 2);
        c.box(16, 144, 438, 52, 16, c.t.nav);
        c.box(304, 155, 1, 29, 0.5f, c.t.muted, 90);
        badge(c, app, 36, 154, 31);
        c.label(wide(app), 79, 147, 224, 24, 15, c.t.text, true);
        c.label(L"сегодня " + duration(totals[app]), 80, 171, 224, 17, 12, c.t.muted);
        c.label(L"Всего за день", 311, 149, 124, 17, 11, c.t.muted, false, 2);
        c.label(duration(sum(totals)), 311, 166, 124, 25, 17, c.t.active, true, 2);
        c.hit(24, 144, 422, 51, [this] { switchTab(3); });
        c.box(24, 213, 48, 48, 11, c.t.nav);
        if (track.cover) {
            auto state = c.g.Save();
            GraphicsPath clip;
            rounded(clip, {24, 213, 48, 48}, 11);
            c.g.SetClip(&clip, CombineModeIntersect);
            c.g.DrawImage(track.cover.get(), 24, 213, 48, 48);
            c.g.Restore(state);
        } else
            for (int i = 0; i < 5; ++i) {
                constexpr float levels[] = {8, 17, 24, 13, 9};
                c.box(33 + 6.f * i, 237 - levels[i] / 2, 3.5f, levels[i], 2, c.t.active);
            }
        c.label(track.title.empty() ? (track.sourceName.empty() ? L"Музыка" : track.sourceName) : track.title, 84, 211, 362, 26, 17, c.t.text, true);
        c.label(track.title.empty() ? (track.playing ? (track.artist.empty() ? L"Идёт воспроизведение" : track.artist)
                                                     : L"Нет активного трека") : track.artist, 85, 238, 357, 20, 13,
                c.t.muted);
        if (!track.hasSession) {
            if (!track.sourceName.empty())
                c.button(L"Открыть плеер", 157, 285, 156, 34, [] {
                    EnumWindows([](HWND window, LPARAM)->BOOL {
                        if (!IsWindowVisible(window) || GetWindow(window,GW_OWNER)) return TRUE;
                        wchar_t cls[64]{};
                        GetClassNameW(window,cls,64);
                        if (wcscmp(cls,L"Chrome_WidgetWin_1")) return TRUE;
                        auto name=fs::path(processPath(window)).filename().wstring();
                        if (_wcsicmp(name.c_str(),L"Яндекс Музыка.exe") && _wcsicmp(name.c_str(),L"Yandex Music.exe") &&
                            _wcsicmp(name.c_str(),L"YandexMusic.exe")) return TRUE;
                        ShowWindowAsync(window,SW_RESTORE);
                        SetForegroundWindow(window);
                        return FALSE;
                    },0);
                });
            return;
        }
        c.box(24, 274, 422, 3, 2, c.t.nav);
        auto position = track.pos;
        if (track.playing && track.length > 0)
            position = std::min(track.length,
                                position + std::clamp<long long>(std::time(nullptr) - lastTrack.wall, 0, 15));
        if (track.length > 0)
            c.box(24, 274, 422.f * std::clamp(double(position) / track.length, 0., 1.), 3, 2, c.t.active);

        c.label(digital(position), 24, 281, 70, 30, 11, c.t.muted);
        c.label(digital(track.length), 376, 281, 70, 30, 11, c.t.muted, false, 2);
        auto transport = [&](float x, int cmd) {
            DWORD ink = track.title.empty() ? c.t.muted : c.t.text;
            if (cmd == 2)
                c.box(x, 285, 40, 40, 20, track.title.empty() ? c.t.nav : c.t.active);
            if (cmd == 2 && !track.title.empty())
                ink = c.t.bg;
            float mid = x + 20, cy = 305;
            if (cmd == 2 && track.playing) {
                c.box(mid - 5, cy - 7, 3.5, 14, 1, ink);
                c.box(mid + 2, cy - 7, 3.5, 14, 1, ink);
            } else {
                float dir = cmd == 1 ? -1.f : 1.f;
                PointF p[] = {{mid - 4 * dir, cy - 7}, {mid + 6 * dir, cy}, {mid - 4 * dir, cy + 7}};
                SolidBrush b(color(ink, int(c.alpha * 255)));
                c.g.FillPolygon(&b, p, 3);
                if (cmd != 2)
                    c.line(mid + 7 * dir, cy - 6, mid + 7 * dir, cy + 6, ink, 2);
            }
            c.hit(x, 284, 40, 42, [this, cmd] { music(cmd); });
        };
        transport(139, 1);
        transport(215, 2);
        transport(291, 3);
        if (track.shuffle >= 0)
            c.button(L"⤨", 83, 291, 34, 29, [this] { music(4); }, track.shuffle != 0, 16);
        if (track.repeat >= 0)
            c.button(
                track.repeat == 1 ? L"↻¹" : L"↻", 352, 291, 34, 29, [this] { music(5); }, track.repeat != 0,
                16);
    }
    void stats(Canvas &c) {
        for (int i = 0; i < 3; i++)
            c.button(
                i == 0   ? L"День"
                : i == 1 ? L"Месяц"
                         : L"Год",
                24 + i * 75, 62, 70, 25,
                [this, i] {
                    period = Period(i);
                    offset = 0;
                    draw();
                },
                int(period) == i, 12);
        c.label(dateLabel(selected, period), 239, 61, 150, 26, 12, c.t.muted, false, 2);
        c.button(L"‹", 394, 61, 24, 25, [this] { navigate(-1); });
        c.button(L"›", 422, 61, 24, 25, [this] { navigate(1); });
        if (detail == 2) {
            std::vector<fs::path> list;
            int first = start(selected, period).key(), next = step(selected, period, 1).key();
            for (auto &cap : captures)
                if (cap.first >= first && cap.first < next)
                    list.push_back(cap.second);
            c.label(L"Снимки экрана", 24, 101, 300, 32, 22, c.t.text, true);
            if (list.empty())
                c.label(L"За этот период снимков нет", 24, 157, 422, 50, 14, c.t.muted, false, 1);
            offset = std::clamp(offset, 0, std::max(0, int(list.size()) - 4));
            for (int i = offset; i < std::min(int(list.size()), offset + 4); i++) {
                auto path = list[i];
                auto stamp = path.stem().wstring();
                float y = 145 + (i - offset) * 37;
                c.box(24, y, 422, 32, 10, c.t.card);
                c.label(stamp.substr(6, 2) + L"." + stamp.substr(4, 2) + L"." + stamp.substr(0, 4) + L"    " +
                            stamp.substr(9, 2) + L":" + stamp.substr(11, 2) + L":" + stamp.substr(13, 2),
                        39, y, 407, 32, 14, c.t.text);
                c.hit(24, y, 422, 32, [this, path] {
                    if (!capture::preview(w, path))
                        showNotice(L"Снимок не открылся", L"Проверь, существует ли PNG в папке «Снимки».");
                });
            }
        } else {
            auto totals = (detail ? songHistory : history).totals(selected, period);
            c.label(detail                                                   ? L"Прослушано"
                    : period == Period::Day && selected.key() == today.key() ? L"Сегодня за компьютером"
                                                                             : L"За компьютером",
                    24, 100, 415, 19, 14, c.t.muted);
            c.label(duration(sum(totals)), 23, 119, 423, 41, 31, c.t.text, true);
            if (detail && totals.empty() && !prefs.logMusic)
                c.button(L"Включить историю музыки", 96, 190, 278, 34, [this] {
                    prefs.logMusic = true;
                    lastTrack = {};
                    settings();
                    music();
                    draw();
                });
            else
                rankings(c, totals, 169, 4);
        }
        for (int i = 0; i < 3; i++)
            c.button(
                i == 0   ? L"Программы"
                : i == 1 ? L"Музыка"
                         : L"Снимки",
                80 + i * 105, 316, 99, 22,
                [this, i] {
                    detail = i;
                    offset = 0;
                    if (i == 2)
                        readCaptures();
                    draw();
                },
                detail == i, 11);
    }
    void timers(Canvas &c) {
        c.button(
            L"Таймер", 131, 67, 100, 29,
            [this] {
                stopwatch = false;
                schedule();
                draw();
            },
            !stopwatch);
        c.button(
            L"Секундомер", 234, 67, 105, 29,
            [this] {
                stopwatch = true;
                schedule();
                draw();
            },
            stopwatch);
        auto &current = stopwatch ? watch : timer;
        c.label(digital(stopwatch ? watch.elapsed() : timerSeconds - timer.elapsed(), stopwatch), 24, stopwatch ? 111 : 100,
                422, stopwatch ? 76 : 70, 48, c.t.text, true, 1);
        if (!stopwatch) {
            c.button(L"Ввести минуты", 159, 174, 152, 24, [this] {
                if (timer.running) {
                    showNotice(L"Таймер", L"Сначала поставьте таймер на паузу.");
                    return;
                }
                auto value = std::to_wstring(timerSeconds / 60);
                if (!edit(L"Длительность в минутах (1–5999)", value))
                    return;
                wchar_t *end = nullptr;
                long n = wcstol(value.c_str(), &end, 10);
                if (*end || n < 1 || n > 5999) {
                    showNotice(L"Таймер", L"Введите число от 1 до 5999.");
                    return;
                }
                timer = {};
                timerSeconds = int(n) * 60;
                draw();
            });
            auto adjust = [this](int s) {
                if (!timer.running) {
                    timer = {};
                    timerSeconds = std::clamp(timerSeconds + s, 1, 359999);
                    draw();
                }
            };
            c.button(L"− мин", 94, 201, 64, 28, [=] { adjust(-60); });
            c.button(L"+ мин", 164, 201, 64, 28, [=] { adjust(60); });
            c.button(L"− сек", 242, 201, 64, 28, [=] { adjust(-1); });
            c.button(L"+ сек", 312, 201, 64, 28, [=] { adjust(1); });
        }
        c.button(
            current.running ? L"Пауза" : L"Старт", 101, 263, 128, 40,
            [this] {
                (stopwatch ? watch : timer).toggle();
                schedule();
                draw();
            },
            true, 16);
        c.button(
            L"Сброс", 240, 263, 128, 40,
            [this] {
                (stopwatch ? watch : timer) = {};
                schedule();
                draw();
            },
            false, 16);
    }
    void concentration(Canvas &c) {
        c.label(focus ? L"Не беспокоить включено" : L"Фокус", 24, 64, 422, 28, 17, c.t.text, true, 1);
        c.label(digital(focusClock.elapsed(), true), 24, 92, 422, 59, 39, c.t.text, true, 1);
        if (focusHistory.records.empty())
            c.label(L"Во время фокуса остров приглушает уведомления", 24, 163, 422, 42, 13, c.t.muted, false,
                    1);
        else {
            Apps all;
            for (auto &day : focusHistory.records)
                for (auto &a : day.second)
                    all[a.first] += a.second;
            rankings(c, all, 158, 3);
        }
        c.button(
            focus ? L"Завершить фокус" : L"Начать фокус", 152, 284, 166, 37,
            [this] {
                sampleNow();
                if (!focus) {
                    focusHistory = {};
                    focusClock = {};
                    clearNotice();
                }
                focusClock.toggle();
                focus = !focus;
                schedule();
                draw();
            },
            true, 14);
    }
    bool edit(std::wstring title, std::wstring &value) {
        Prompt p{std::move(title), value, themes[prefs.theme]};
        if (prefs.ink >= 0) p.theme.text = DWORD(prefs.ink);
        modal = true;
        auto result = DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(101), w, dialogProc,
                                      reinterpret_cast<LPARAM>(&p));
        modal = false;
        if (result != IDOK || p.value.find_first_not_of(L" \t") == std::wstring::npos)
            return false;
        value = p.value;
        return true;
    }
    void notes(Canvas &c) {
        c.button(
            L"+   Новая заметка", 24, 65, 422, 34,
            [this] {
                std::wstring text;
                if (edit(L"Новая заметка", text)) {
                    prefs.notes.insert(prefs.notes.begin(),
                                       {text, false, remind ? std::time(nullptr) + 60 * remind : 0});
                    offset = 0;
                    settings();
                    schedule();
                    draw();
                }
            },
            true, 14);
        c.label(L"Напомнить", 24, 110, 89, 25, 12, c.t.muted);
        const int times[] = {0, 15, 30, 60};
        for (int i = 0; i < 4; i++) {
            int m = times[i];
            c.button(
                m ? std::to_wstring(m) + L" м" : L"Без", 111 + i * 62, 109, 57, 26,
                [this, m] {
                    remind = m;
                    draw();
                },
                remind == m, 12);
        }
        c.button(
            L"Своё", 361, 109, 85, 26,
            [this] {
                auto s = std::to_wstring(remind);
                if (edit(L"Напомнить через сколько минут?", s)) {
                    wchar_t *end = nullptr;
                    long n = std::wcstol(s.c_str(), &end, 10);
                    if (*end || n < 1 || n > 525600)
                        showNotice(L"Напоминание", L"Введите число от 1 до 525600 минут.");
                    else {
                        remind = int(n);
                        draw();
                    }
                }
            },
            remind != 0 && remind != 15 && remind != 30 && remind != 60, 12);
        if (prefs.notes.empty())
            c.label(L"Здесь будут ваши заметки", 24, 159, 422, 52, 15, c.t.muted, false, 1);
        offset = std::clamp(offset, 0, std::max(0, int(prefs.notes.size()) - 4));
        for (int i = offset; i < std::min(int(prefs.notes.size()), offset + 4); i++) {
            auto &n = prefs.notes[i];
            float y = 151 + (i - offset) * 40;
            c.box(24, y, 422, 35, 12, c.t.card);
            c.button(
                n.done ? L"✓" : L"○", 31, y + 4, 27, 27,
                [this, i] {
                    auto &item = prefs.notes.at(i);
                    item.done = !item.done;
                    if (item.done)
                        item.due = 0;
                    settings();
                    schedule();
                    draw();
                },
                n.done);
            c.label(n.text, 66, y, 270, 35, 14, n.done ? c.t.muted : c.t.text);
            if (n.due) {
                auto t = local(n.due);
                c.label(two(t.tm_hour) + L":" + two(t.tm_min), 335, y, 54, 35, 12, c.t.muted, false, 2);
            }
            c.hit(65, y, 265, 35, [this, i] {
                auto text = prefs.notes.at(i).text;
                if (edit(L"Изменить заметку", text)) {
                    prefs.notes.at(i).text = text;
                    settings();
                    draw();
                }
            });
            c.button(L"×", 410, y + 5, 25, 25, [this, i] {
                prefs.notes.erase(prefs.notes.begin() + i);
                settings();
                schedule();
                draw();
            });
        }
    }
    void launcher(Canvas &c) {
        c.label(L"Быстрый запуск", 24, 61, 250, 32, 21, c.t.text, true);
        c.button(L"+ Добавить", 331, 64, 115, 28, [this] {
            modal = true;
            auto p = chooseFile(w, false);
            modal = false;
            if (!p.empty() &&
                std::find(prefs.shortcuts.begin(), prefs.shortcuts.end(), p) == prefs.shortcuts.end()) {
                prefs.shortcuts.push_back(p);
                settings();
                draw();
            }
        });
        if (prefs.shortcuts.empty())
            c.label(L"Добавьте программу или ярлык", 24, 141, 422, 50, 15, c.t.muted, false, 1);
        offset = std::clamp(offset, 0, std::max(0, int(prefs.shortcuts.size()) - 5));
        for (int i = offset; i < std::min(int(prefs.shortcuts.size()), offset + 5); i++) {
            float y = 104 + (i - offset) * 43;
            auto path = prefs.shortcuts[i];
            c.box(24, y, 422, 37, 12, c.t.card);
            c.label(fs::path(path).stem().wstring(), 39, y, 345, 37, 15, c.t.text, true);
            c.hit(24, y, 369, 37, [this, path] {
                auto r = ShellExecuteW(w, L"open", path.c_str(), nullptr, nullptr, SW_SHOW);
                if (reinterpret_cast<INT_PTR>(r) <= 32)
                    showNotice(L"Быстрый запуск", L"Не удалось открыть выбранный файл.");
                else
                    toggle(false);
            });
            c.button(L"×", 409, y + 6, 25, 25, [this, i] {
                prefs.shortcuts.erase(prefs.shortcuts.begin() + i);
                settings();
                draw();
            });
        }
    }
    bool moreDesign = false;
    void design(Canvas &c) {
        c.button(
            L"Оформление", 24, 61, 130, 27,
            [this] {
                moreDesign = false;
                draw();
            },
            !moreDesign);
        c.button(
            L"Поведение", 160, 61, 120, 27,
            [this] {
                moreDesign = true;
                draw();
            },
            moreDesign);
        if (moreDesign) {
            auto toggleRow = [&](int i, std::wstring name, bool checked, std::function<void()> f) {
                float y = 97 + i * 37;
                c.label(name, 25, y, 350, 34, 14, c.t.text);
                c.box(392, y + 6, 50, 23, 12, checked ? c.t.active : c.t.nav);
                c.box(checked ? 422 : 395, y + 9, 17, 17, 9, checked ? c.t.bg : c.t.muted);
                c.hit(24, y, 422, 36, std::move(f));
            };
            toggleRow(0, L"Запускать вместе с Windows", startup, [this] {
                if (!autorun(true))
                    showNotice(L"Автозапуск", L"Windows отклонила изменение.");
                startup = autorun();
                draw();
            });
            toggleRow(1, L"Прятаться в полноэкранных приложениях", prefs.hideFull, [this] {
                prefs.hideFull = !prefs.hideFull;
                settings();
                setForeground(GetForegroundWindow());
                draw();
            });
            toggleRow(2, L"Уведомления Telegram и Discord", prefs.alerts, [this] {
                prefs.alerts = !prefs.alerts;
                configureToast();
                settings();
                draw();
            });
            toggleRow(3, L"Звук таймера и напоминаний", prefs.sound, [this] {
                prefs.sound = !prefs.sound;
                settings();
                draw();
            });
            toggleRow(4, L"Сохранять историю музыки", prefs.logMusic, [this] {
                prefs.logMusic = !prefs.logMusic;
                lastTrack = {};
                settings();
                if (prefs.logMusic)
                    music();
                draw();
            });
            c.button(L"Проверить звук", 24, 292, 150, 29, [this] { alertSound(); });
            c.button(L"Выбрать WAV", 180, 292, 150, 29, [this] {
                modal = true;
                auto p = chooseFile(w, false, true);
                modal = false;
                if (!p.empty()) {
                    prefs.soundFile = p;
                    settings();
                    alertSound();
                    draw();
                }
            });
            return;
        }
        c.button(L"Шрифт…", 330, 61, 116, 27, [this] {
            LOGFONTW face{};
            lstrcpynW(face.lfFaceName, fonts.name.c_str(), LF_FACESIZE);
            CHOOSEFONTW choice{sizeof(choice)};
            choice.hwndOwner = w;
            choice.lpLogFont = &face;
            choice.Flags = CF_SCREENFONTS | CF_TTONLY | CF_INITTOLOGFONTSTRUCT | CF_NOSIZESEL | CF_NOSTYLESEL;
            modal = true;
            bool chosen = ChooseFontW(&choice);
            modal = false;
            if (chosen) {
                prefs.fontName = face.lfFaceName;
                fonts.cache.clear();
                fonts.name = prefs.fontName;
                settings();
                draw();
            }
        });
        for (int i = 0; i < 11; i++) {
            float x = 24 + (i % 4) * 107, y = 102 + (i / 4) * 34;
            c.button(
                themeNames[i], x, y, 100, 27,
                [this, i] {
                    prefs.theme = i;
                    prefs.ink = -1;
                    settings();
                    draw();
                },
                prefs.theme == i, 12);
        }
        c.label(L"Фон", 24, 213, 70, 29, 14, c.t.muted);
        for (int i = 0; i < 3; i++)
            c.button(
                i == 0   ? L"Цвет"
                : i == 1 ? L"Блюр"
                         : L"Фото",
                100 + i * 115, 213, 108, 27,
                [this, i] {
                    if (i == 2) {
                        modal = true;
                        auto file = chooseFile(w, true);
                        modal = false;
                        if (file.empty())
                            return;
                        prefs.photo = file;
                    }
                    prefs.background = i;
                    loadPhoto();
                    captureBlur();
                    settings();
                    draw();
                },
                prefs.background == i);
        c.label(L"Прозрачность", 24, 261, 175, 29, 14, c.t.muted);
        c.button(L"−", 274, 261, 31, 29, [this] {
            prefs.opacity = std::max(60, prefs.opacity - 5);
            settings();
            draw();
        });
        c.label(std::to_wstring(prefs.opacity) + L"%", 305, 261, 110, 29, 15, c.t.text, true, 1);
        c.button(L"+", 415, 261, 31, 29, [this] {
            prefs.opacity = std::min(100, prefs.opacity + 5);
            settings();
            draw();
        });
        c.label(L"Цвет текста", 24, 302, 145, 25, 14, c.t.muted);
        const DWORD inks[] = {0xf5f7f5, 0xff797e, 0xffc44a, 0xaceb77, 0x80e4db, 0x9ac4ff, 0xd7b0ff, 0xfea7cd};
        for (int i = 0; i < 8; i++) {
            float x = 173 + i * 34;
            c.box(x, 305, 19, 19, 10, inks[i]);
            DWORD chosen = inks[i];
            c.hit(x - 4, 300, 28, 30, [this, chosen] {
                prefs.ink = int(chosen);
                settings();
                draw();
            });
        }
    }
    void notifyPanel(Canvas &c, float width, float height) {
        c.label(noticeTitle, 24, 10, width - 77, 25, 14, c.t.muted, true);
        c.label(noticeText, 24, 35, width - 48, 26, 17, c.t.text, true);
        if (!incoming.action.empty())
            c.button(incoming.action, 24, 65, 172, 26, [this] { inspectToast(incoming.origin, true); });
        c.button(L"×", width - 44, 10, 26, 25, [this] {
            clearNotice();
            schedule();
            draw();
        });
        (void)height;
    }
    std::wstring compactKey;
    bool renderView(Layer &layer, bool expanded, bool onlyIfChanged = false) {
        auto now = local(std::time(nullptr));
        std::wstring shortValue = two(now.tm_hour) + L":" + two(now.tm_min);
        int compactIcon = 0;
        if (timer.running) {
            shortValue = digital(timerSeconds - timer.elapsed());
            compactIcon = 1;
        } else if (stopwatch && watch.running) {
            shortValue = digital(watch.elapsed());
            compactIcon = 1;
        } else if (focus) {
            compactIcon = 2;
        }
        if (recordingNow)
            shortValue = L"● REC";
        bool toast = noticeUntil && !expanded;
        std::wstring key = wide(app) + shortValue + std::to_wstring(compactIcon) +
                           std::to_wstring(prefs.theme) + std::to_wstring(prev.idleSeconds >= idleLimit);
        if (onlyIfChanged && !expanded && !toast && key == compactKey && layer.pixels)
            return false;
        compactKey = key;
        hits.clear();
        float cw = toast ? 378.f : 148.f, ch = toast ? (incoming.action.empty() ? 73.f : 102.f) : 34.f;
        float width = expanded ? 470.f : cw, height = expanded ? 346.f : ch;
        int px = int(std::ceil(width * layoutScale)), py = int(std::ceil(height * layoutScale));
        if (!layer.resize(px, py)) return false;
        {
            Bitmap surface(px, py, px * 4, PixelFormat32bppPARGB, reinterpret_cast<BYTE *>(layer.pixels));
            Graphics g(&surface);
            g.Clear(Color(0, 0, 0, 0));
            g.SetPageUnit(UnitPixel);
            g.ScaleTransform(layoutScale, layoutScale);
            g.SetSmoothingMode(SmoothingModeAntiAlias);
            g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
            g.SetTextContrast(4);
            g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
            Canvas c{g, themes[prefs.theme], hits};
            if (prefs.ink >= 0 && prefs.ink <= 0xffffff)
                c.t.text = DWORD(prefs.ink);
            float radius = expanded ? 30.f : 17.f;
            c.box(.5f, .5f, width - 1, height - 1, radius, c.t.bg);
            if (expanded && (photo || blur)) {
                auto st = g.Save();
                GraphicsPath clip;
                rounded(clip, {.5f, .5f, width - 1, height - 1}, radius);
                g.SetClip(&clip);
                auto img = photo ? photo.get() : blur.get();
                g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
                g.DrawImage(img, RectF(0, 0, width, height));
                c.box(0, 0, width, height, 0, c.t.bg, 170);
                g.Restore(st);
            }
            if (!expanded) {
                if (toast)
                    notifyPanel(c, width, height);
                else {
                    float x = (width - 148) / 2;
                    if (compactIcon == 0)
                        badge(c, app, x + 15, 6, 22);
                    else
                        c.icon(compactIcon, x + 18, 9, c.t.text);
                    c.label(shortValue, x + 38, 0, 71, 34, 16, c.t.text, true, 1);
                    for (int i = 0; i < 3; i++) {
                        float h = (i == 1 ? 13 : i == 2 ? 9 : 6);
                        c.box(x + 115 + i * 4.5f, (34 - h) / 2, 2.4, h, 1.2, c.t.muted);
                    }
                    c.hit(0, 0, width, height, [this] { toggle(true); });
                }
            } else {
                auto st = g.Save();
                if (tab != 0) c.box(13, 56, 444, 282, 20, c.t.card, 150);
                c.box(24, 18, 365, 31, 16, c.t.nav);
                float x = 28;
                for (int i = 0; i < 8; i++) {
                    bool active = (i == tab);
                    float bw = active ? 106.f : 35.f;
                    if (active)
                        c.box(x, 21, bw, 25, 13, c.t.active);
                    c.icon(i, x + (active ? 9 : 9), 26, active ? c.t.bg : c.t.muted);
                    if (active)
                        c.label(tabs[i], x + 30, 20, bw - 32, 26, 13, c.t.bg, true);
                    c.hit(x, 18, bw, 31, [this, i] {
                        if (i == 7) {
                            captureMenu();
                        } else
                            switchTab(i);
                    });
                    x += bw;
                }
                c.line(400, 34, 409, 34, c.t.muted);
                c.hit(393, 19, 24, 29, [this] { toggle(false); });
                c.line(430, 29, 440, 39, c.t.muted);
                c.line(440, 29, 430, 39, c.t.muted);
                c.hit(420, 19, 29, 29, [this] { minimizeToTray(); });
                switch (tab) {
                case 0:
                    home(c);
                    break;
                case 1:
                    timers(c);
                    break;
                case 2:
                    concentration(c);
                    break;
                case 3:
                    stats(c);
                    break;
                case 4:
                    launcher(c);
                    break;
                case 5:
                    notes(c);
                    break;
                case 6:
                    design(c);
                    break;
                }
                if (noticeUntil) {
                    c.box(16, 246, 438, 91, 16, c.t.nav);
                    auto n = g.Save();
                    g.TranslateTransform(16, 246);
                    // Account for this panel's local drawing coordinates in the click targets.
                    hits.clear();
                    notifyPanel(c, 438, 91);
                    for (auto &hit : hits) {
                        hit.bounds.X += 16;
                        hit.bounds.Y += 246;
                    }
                    g.Restore(n);
                }
                if (saveError)
                    c.label(L"История не сохранена · проверьте свободное место", 24, 325, 422, 17, 11,
                            c.t.muted, false, 1);
                if (kfocus >= 0 && kfocus < int(hits.size())) {
                    auto r = hits[kfocus].bounds;
                    GraphicsPath ring;
                    rounded(ring, r, 7);
                    Pen pen(color(c.t.muted), 1);
                    g.DrawPath(&pen, &ring);
                }
                g.Restore(st);
            }
            g.Flush(FlushIntentionSync);
        }
        return true;
    }
    void present(const Layer &layer, int px, int py) {
        MONITORINFO m{sizeof(m)};
        GetMonitorInfoW(MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY), &m);
        POINT pos{(m.rcWork.left + m.rcWork.right - px) / 2, m.rcWork.top + int(8 * dpi)}, src{};
        SIZE dimensions{px, py};
        BLENDFUNCTION blend{AC_SRC_OVER, 0, BYTE(prefs.opacity * 255 / 100), AC_SRC_ALPHA};
        UpdateLayeredWindow(w, nullptr, &pos, &dimensions, layer.dc, &src, 0, &blend, ULW_ALPHA);
    }
    bool prepareMotion() {
        if (!renderView(compactLayer, false) || !renderView(panelLayer, true) ||
            !motionLayer.resize(panelLayer.width, panelLayer.height))
            return false;
        // The moving outline supplies its own alpha mask.
        uint32_t bg = themes[prefs.theme].bg;
        for (auto layer : {&compactLayer, &panelLayer}) {
            for (int i = 0; i < layer->width * layer->height; ++i) {
                auto &pixel = layer->pixels[i];
                unsigned alpha = pixel >> 24;
                if (alpha < 255)
                    pixel = (pixel + mixPixels(0, bg, 256 - alpha * 256 / 255)) | 0xff000000;
            }
        }
        return true;
    }
    void drawWave() {
        if (!waveOn || !visible() || open || animating || noticeUntil || !compactLayer.pixels) return;
        auto &layer = compactLayer;
        {
            Bitmap surface(layer.width, layer.height, layer.width * 4, PixelFormat32bppPARGB,
                           reinterpret_cast<BYTE *>(layer.pixels));
            Graphics g(&surface);
            g.SetPageUnit(UnitPixel);
            g.ScaleTransform(layoutScale, layoutScale);
            SolidBrush bg(color(themes[prefs.theme].bg)), ink(color(themes[prefs.theme].active));
            g.FillRectangle(&bg, 113.f, 4.f, 18.f, 26.f);
            g.SetSmoothingMode(SmoothingModeAntiAlias);
            float phase = float(GetTickCount64() % 1600) * (6.2831853f / 1600.f);
            for (int i=0; i<4; ++i) {
                float height = 11.f + 7.f * std::sin(phase * 2 + i * 1.15f) + 2.f * std::sin(phase + i);
                g.FillRectangle(&ink, 115.f + i*4.f, (34.f-height)/2, 2.5f, height);
            }
        }
        present(layer, layer.width, layer.height);
    }
    void draw(bool onlyIfChanged = false) {
        if (!w || !visible()) return;
        if (animating) {
            int width = compactLayer.width + std::lround((panelLayer.width - compactLayer.width) * progress);
            int height = compactLayer.height + std::lround((panelLayer.height - compactLayer.height) * progress);
            revealLayers(motionLayer, compactLayer, panelLayer, width, height, progress,
                         (17.f + 13.f * progress) * layoutScale, 0xff000000 | themes[prefs.theme].bg);
            present(motionLayer, width, height);
            return;
        }
        motionLayer.reset();
        if (!open) panelLayer.reset();
        auto &view = open ? panelLayer : compactLayer;
        if (renderView(view, open, onlyIfChanged))
            present(view, view.width, view.height);
    }
    void click(float x, float y) {
        if (open && !animating && tab == 0 && !noticeUntil && track.hasSession && track.length > 0 &&
            x >= 24 && x <= 446 && y >= 268 && y <= 282) {
            music(6, (x-24)/422.);
            return;
        }
        if (animating) {
            toggle(!open);
            return;
        }
        for (auto it = hits.rbegin(); it != hits.rend(); ++it)
            if (it->bounds.Contains(x, y)) {
                auto action = it->action;
                action();
                return;
            }
        if (!open && noticeUntil) {
            clearNotice();
            toggle(true);
        }
    }
    void configureToast();
    void shutdown() {
        stopRecording = true;
        if (recorder.joinable())
            recorder.join();
        NOTIFYICONDATAW icon{sizeof(icon)};
        icon.hWnd = w;
        icon.uID = 1;
        Shell_NotifyIconW(NIM_DELETE, &icon);
        if (frontHook)
            UnhookWinEvent(frontHook);
        watchLocation(nullptr);
        if (showHook)
            UnhookWinEvent(showHook);
        WTSUnRegisterSessionNotification(w);
        sampleNow();
        save();
        if (mediaWorker.joinable())
            mediaWorker.join();
        if (toastWorker.joinable())
            toastWorker.join();
        MSG msg{};
        while (PeekMessageW(&msg, w, mediaMessage, toastMessage, PM_REMOVE)) {
            if (msg.message == mediaMessage)
                delete reinterpret_cast<media::Track *>(msg.lParam);
            if (msg.message == toastMessage)
                delete reinterpret_cast<notifications::Toast *>(msg.lParam);
        }
    }
} app;
void CALLBACK winEvent(HWINEVENTHOOK, DWORD event, HWND win, LONG obj, LONG child, DWORD, DWORD) {
    if (!app.w)
        return;
    if (event == EVENT_SYSTEM_FOREGROUND) {
        // An out-of-context event can arrive after focus has already moved again.
        HWND current = GetForegroundWindow();
        app.setForeground(current);
        app.placeBehind(GetForegroundWindow());
        if (app.open && app.tab == 0 && !app.modal && !app.animating)
            app.draw();
    } else if (event == EVENT_OBJECT_LOCATIONCHANGE && obj == OBJID_WINDOW && child == CHILDID_SELF &&
               win && win == app.fullscreenWatch) {
        app.updateFullscreen();
    } else if (event == EVENT_OBJECT_SHOW && win && obj == OBJID_WINDOW && child == CHILDID_SELF &&
               app.prefs.alerts && !app.focus &&
               (notifications::shellPopup(win) || notifications::callPopup(win))) {
        app.pendingToast = win;
        SetTimer(app.w, ToastRead, 180, nullptr);
    }
}
void App::watchLocation(HWND window) {
    if (window == fullscreenWatch)
        return;
    if (locationHook)
        UnhookWinEvent(locationHook);
    DWORD thread = window ? GetWindowThreadProcessId(window, nullptr) : 0;
    locationHook = thread ? SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE, nullptr,
                                            winEvent, 0, thread, WINEVENT_OUTOFCONTEXT)
                          : nullptr;
    fullscreenWatch = locationHook ? window : nullptr;
}
void App::configureToast() {
    if (showHook) {
        UnhookWinEvent(showHook);
        showHook = nullptr;
    }
    if (prefs.alerts)
        showHook = SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_SHOW, nullptr, winEvent, 0, 0,
                                   WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
}
LRESULT CALLBACK procedure(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    if (taskbarCreated && msg == taskbarCreated) {
        app.registerTray();
        if (!app.trayReady && app.inTray) {
            app.inTray = false;
            app.display();
        }
        return 0;
    }
    switch (msg) {
    case WM_TIMER:
        if (wp == Motion) {
            if (!app.animating) return 0;
            auto elapsed = std::chrono::duration<double, std::milli>(App::MotionClock::now() - app.animStart);
            float t = std::min(1.f, float(elapsed.count() / app.motionMs));
            float easing = 1 - (1 - t) * (1 - t) * (1 - t);
            app.progress = app.from + ((app.open ? 1.f : 0.f) - app.from) * easing;
            if (t >= 1) {
                app.animating = false;
                KillTimer(w, Motion);
                app.progress = app.open ? 1 : 0;
                app.schedule();
            }
            app.draw();
        } else if (wp == MusicWave) {
            app.drawWave();
            if (app.waveOn && GetTickCount64() - app.lastMedia >= 4000) app.music();
        } else if (wp == Accounting) {
            app.setForeground(GetForegroundWindow());
            if (GetTickCount64() - app.lastSave >= 60000)
                app.save();
            bool onHome = app.visible() && app.open && app.tab == 0;
            if (onHome)
                app.usage();
            if (!app.sleeping && !app.locked && (onHome || (app.visible() && !app.open) || app.prefs.logMusic) &&
                GetTickCount64() - app.lastMedia >= 10000)
                app.music();
            app.draw(true);
        } else if (wp == ToastRead) {
            KillTimer(w, ToastRead);
            app.inspectToast(app.pendingToast);
        } else if (wp == VisibleClock || wp == Wakeup) {
            app.deadlines();
            if (app.visible() && app.open && app.tab == 0 && GetTickCount64() - app.lastMedia >= 5000)
                app.music();
            app.draw(true);
        }
        return 0;
    case WM_LBUTTONUP:
        app.kfocus = -1;
        app.click(GET_X_LPARAM(lp) / app.layoutScale, GET_Y_LPARAM(lp) / app.layoutScale);
        return 0;
    case WM_MOUSEWHEEL:
        if (app.open) {
            app.offset -= GET_WHEEL_DELTA_WPARAM(wp) / WHEEL_DELTA;
            app.draw();
        }
        return 0;
    case WM_CONTEXTMENU:
        app.menu(false);
        return 0;
    case WM_APP + 24:
        app.recordingNow = false;
        app.showNotice(L"Запись экрана",
                       wp ? L"MP4 сохранён в папке IslandTime → Видео"
                          : L"Не удалось записать MP4. Проверьте компоненты мультимедиа Windows.");
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE && app.open && !app.modal && !app.selecting &&
            GetAncestor(reinterpret_cast<HWND>(lp), GA_ROOTOWNER) != w)
            app.toggle(false, false);
        break;
    case trayMessage:
        if (lp == WM_LBUTTONUP)
            app.reveal();
        else if (lp == WM_RBUTTONUP)
            app.menu(true);
        return 0;
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE) {
            if (app.noticeUntil) {
                app.clearNotice();
                app.schedule();
                app.draw();
            } else
                app.toggle(false);
        } else if (wp == VK_TAB && !app.hits.empty()) {
            int n = int(app.hits.size());
            app.kfocus = (app.kfocus + (GetKeyState(VK_SHIFT) < 0 ? n - 1 : 1) + n) % n;
            app.draw();
        } else if (wp == VK_RETURN || wp == VK_SPACE) {
            if (app.kfocus >= 0 && app.kfocus < int(app.hits.size())) {
                auto action = app.hits[app.kfocus].action;
                action();
            } else
                app.toggle(!app.open);
        } else if (app.open && app.tab == 3 && (wp == VK_LEFT || wp == VK_RIGHT))
            app.navigate(wp == VK_LEFT ? -1 : 1);
        return 0;
    case WM_DPICHANGED:
        app.dpi = HIWORD(wp) / 96.f;
        [[fallthrough]];
    case WM_DISPLAYCHANGE:
    case WM_SETTINGCHANGE:
        app.animating = false;
        KillTimer(w, Motion);
        app.progress = app.open ? 1.f : 0.f;
        app.updateScale();
        app.draw();
        return 0;
    case WM_WTSSESSION_CHANGE:
        if (wp == WTS_SESSION_LOCK || wp == WTS_CONSOLE_DISCONNECT || wp == WTS_REMOTE_DISCONNECT ||
            wp == WTS_SESSION_LOGOFF) {
            app.sampleNow();
            app.stopRecording = true;
            app.locked = true;
            app.lastTrack = {};
            app.clearNotice();
            app.save();
            app.display();
        } else if (wp == WTS_SESSION_UNLOCK || wp == WTS_CONSOLE_CONNECT || wp == WTS_REMOTE_CONNECT) {
            app.locked = !sessionReady();
            app.prev = sample();
            app.setForeground(GetForegroundWindow());
            app.display();
        }
        return 0;
    case WM_POWERBROADCAST:
        if (wp == PBT_APMSUSPEND) {
            app.sampleNow();
            app.stopRecording = true;
            app.sleeping = true;
            app.lastTrack = {};
            app.save();
            app.display();
        } else if (wp == PBT_APMRESUMEAUTOMATIC || wp == PBT_APMRESUMESUSPEND) {
            app.sleeping = false;
            app.locked = !sessionReady();
            app.prev = sample();
            app.deadlines();
            app.display();
        }
        return TRUE;
    case mediaMessage: {
        std::unique_ptr<media::Track> next(reinterpret_cast<media::Track *>(lp));
        app.receiveTrack(std::move(*next));
        app.mediaBusy = false;
        while (!app.mediaCommands.empty() && !app.mediaBusy) {
            auto cmd = app.mediaCommands.front();
            app.mediaCommands.pop_front();
            if (cmd.session == app.track.sessionId) app.music(cmd.action, cmd.fraction);
        }
        app.schedule();
        if (!app.open || app.tab == 0)
            app.draw();
        return 0;
    }
    case toastMessage: {
        std::unique_ptr<notifications::Toast> next(reinterpret_cast<notifications::Toast *>(lp));
        app.toastBusy = false;
        if (wp) {
            app.clearNotice();
            app.schedule();
            app.draw();
        } else if (app.prefs.alerts && app.visible() && !app.focus && !next->source.empty()) {
            app.incoming = *next;
            app.showNotice(next->source, next->text);
        }
        return 0;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(w, &ps);
        EndPaint(w, &ps);
        return 0;
    }
    case WM_QUERYENDSESSION:
        app.sampleNow();
        app.save();
        return TRUE;
    case WM_ENDSESSION:
        if (wp)
            DestroyWindow(w);
        return 0;
    case WM_CLOSE:
        DestroyWindow(w);
        return 0;
    case WM_DESTROY:
        app.shutdown();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(w, msg, wp, lp);
}
} // namespace
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, LPWSTR, int) {
    try {
        if (!app.store.open(app.history)) {
            MessageBoxW(nullptr, L"Остров уже запущен.", L"Остров", MB_OK);
            return 0;
        }
        if (!app.songs.open(app.songHistory, L"Музыка"))
            return 1;
        app.prefs.load(app.store.directory);
        for (auto &day : app.history.records)
            day.second.erase("Остров");

    } catch (const std::exception &) {
        MessageBoxW(nullptr,
                    L"Не удалось прочитать данные в %LOCALAPPDATA%\\IslandTime. Проверьте права доступа и "
                    L"целостность файлов.",
                    L"Остров", MB_ICONERROR);
        return 1;
    }
    ULONG_PTR token;
    GdiplusStartupInput input;
    if (GdiplusStartup(&token, &input, nullptr) != Ok)
        return 1;
    auto com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    WNDCLASSW cls{};
    cls.hInstance = instance;
    cls.lpfnWndProc = procedure;
    cls.lpszClassName = L"IslandTimeOverlay";
    cls.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(201));
    cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&cls);
    app.w = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW, cls.lpszClassName, L"Остров", WS_POPUP, 0, 0, 1,
                            1, nullptr, nullptr, instance, nullptr);
    if (!app.w)
        return 1;
    app.dpi = GetDpiForWindow(app.w) / 96.f;
    if (app.dpi <= 0)
        app.dpi = 1;
    app.updateScale();
    if (!app.prefs.fontName.empty()) {
        FontFamily family(app.prefs.fontName.c_str());
        if (family.GetLastStatus() == Ok)
            fonts.name = app.prefs.fontName;
    }
    app.loadPhoto();
    app.startup = autorun();
    app.locked = !sessionReady();
    app.prev = sample();
    app.setForeground(GetForegroundWindow());
    app.usage();
    WTSRegisterSessionNotification(app.w, NOTIFY_FOR_THIS_SESSION);
    app.frontHook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, winEvent, 0, 0,
                                    WINEVENT_OUTOFCONTEXT);
    app.configureToast();
    app.registerTray();
    SetTimer(app.w, Accounting, 15000, nullptr);
    if (!app.locked) app.music();
    app.display();
    app.deadlines();
    app.frameTimer = CreateWaitableTimerExW(nullptr, nullptr, 2, TIMER_ALL_ACCESS);
    if (!app.frameTimer)
        app.frameTimer = CreateWaitableTimerW(nullptr, FALSE, nullptr);
    MSG msg{};
    while (true) {
        if (app.animating && app.frameTimer) {
            LARGE_INTEGER due{};
            auto now = App::MotionClock::now();
            if (now >= app.nextFrame) {
                constexpr auto interval = std::chrono::nanoseconds(1000000000 / 120);
                app.nextFrame += interval * (1 + (now - app.nextFrame) / interval);
                SendMessageW(app.w, WM_TIMER, Motion, 0);
                if (!PeekMessageW(&msg, nullptr, 0, 0, PM_NOREMOVE)) continue;
            } else {
                auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(app.nextFrame - now).count();
                due.QuadPart = -std::max<LONGLONG>(1, ns / 100);
                if (!SetWaitableTimer(app.frameTimer, &due, 0, nullptr, nullptr, FALSE)) {
                    CloseHandle(app.frameTimer);
                    app.frameTimer = nullptr;
                    SetTimer(app.w, Motion, 15, nullptr);
                    continue;
                }
                MsgWaitForMultipleObjectsEx(1, &app.frameTimer, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
                if (!PeekMessageW(&msg, nullptr, 0, 0, PM_NOREMOVE)) continue;
            }
        }
        if (GetMessageW(&msg, nullptr, 0, 0) <= 0)
            break;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (app.frameTimer)
        CloseHandle(app.frameTimer);
    app.track = {};
    app.photo.reset();
    app.blur.reset();
    fonts.cache.clear();
    if (SUCCEEDED(com))
        CoUninitialize();
    GdiplusShutdown(token);
    return 0;
}
