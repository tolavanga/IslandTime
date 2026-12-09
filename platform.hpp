#pragma once
#include "storage.hpp"
#include <commdlg.h>
#include <wtsapi32.h>
#include <vector>
#include <string>
#include <memory>
#include <winver.h>

namespace island {
inline std::string utf8(const std::wstring &s) {
    std::string out(WideCharToMultiByte(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0, nullptr, nullptr),
                    ' ');
    if (!out.empty())
        WideCharToMultiByte(CP_UTF8, 0, s.data(), int(s.size()), out.data(), int(out.size()), nullptr,
                            nullptr);
    return out;
}
inline std::wstring wide(const std::string &s) {
    std::wstring out(MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0), L' ');
    if (!out.empty())
        MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), out.data(), int(out.size()));
    return out;
}
inline Sample sample() {
    LASTINPUTINFO li{sizeof(li), 0};
    ULONGLONG awake = 0;
    QueryUnbiasedInterruptTime(&awake);
    DWORD idle = GetLastInputInfo(&li) ? (GetTickCount() - li.dwTime) / 1000 : idleLimit;
    return {std::time(nullptr), static_cast<long long>(awake / 10000), idle};
}
inline bool sessionReady() {
    LPWSTR buffer = nullptr;
    DWORD size = 0;
    if (!WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE, WTS_CURRENT_SESSION, WTSSessionInfoEx,
                                     &buffer, &size))
        return true;
    auto info = reinterpret_cast<WTSINFOEXW *>(buffer);
    bool active = size < sizeof(WTSINFOEXW) || info->Level != 1 ||
                  (info->Data.WTSInfoExLevel1.SessionFlags != WTS_SESSIONSTATE_LOCK &&
                   info->Data.WTSInfoExLevel1.SessionState == WTSActive);
    WTSFreeMemory(buffer);
    return active;
}
inline std::wstring processPath(HWND window) {
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    wchar_t path[32768];
    DWORD length = ARRAYSIZE(path);
    bool ok = process && QueryFullProcessImageNameW(process, 0, path, &length);
    if (process)
        CloseHandle(process);
    return ok ? std::wstring(path, length) : L"";
}
inline std::wstring product(const fs::path &path) {
    DWORD unused = 0, size = GetFileVersionInfoSizeW(path.c_str(), &unused);
    std::vector<BYTE> bytes(size);
    if (size && GetFileVersionInfoW(path.c_str(), 0, size, bytes.data())) {
        struct Lang {
            WORD language, codepage;
        };
        Lang *languages = nullptr;
        UINT n = 0;
        if (VerQueryValueW(bytes.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<void **>(&languages),
                           &n) &&
            n >= sizeof(Lang)) {
            wchar_t query[100];
            swprintf(query, 100, L"\\StringFileInfo\\%04x%04x\\FileDescription", languages->language,
                     languages->codepage);
            wchar_t *name = nullptr;
            if (VerQueryValueW(bytes.data(), query, reinterpret_cast<void **>(&name), &n) && n > 1) {
                std::wstring text(name);
                for (auto &ch : text)
                    if (ch < 32)
                        ch = L' ';
                return text.substr(0, 120);
            }
        }
    }
    return path.stem().wstring();
}
inline bool fullScreen(HWND win) {
    if (!win || win == GetShellWindow() || win == GetDesktopWindow() || IsIconic(win))
        return false;
    wchar_t name[64]{};
    GetClassNameW(win, name, 64);
    if (!wcscmp(name, L"Progman") || !wcscmp(name, L"WorkerW") || !wcscmp(name, L"Shell_TrayWnd"))
        return false;
    RECT r{};
    MONITORINFO m{sizeof(m)};
    if (!GetWindowRect(win, &r) || !GetMonitorInfoW(MonitorFromWindow(win, MONITOR_DEFAULTTOPRIMARY), &m) ||
        !(m.dwFlags & MONITORINFOF_PRIMARY))
        return false;
    return r.left <= m.rcMonitor.left && r.top <= m.rcMonitor.top && r.right >= m.rcMonitor.right &&
           r.bottom >= m.rcMonitor.bottom && !(GetWindowLongPtrW(win, GWL_STYLE) & WS_CAPTION);
}
struct Note {
    std::wstring text;
    bool done = false;
    std::time_t due = 0;
};
struct Prefs {
    int theme = 0, opacity = 100, background = 0, ink = -1;
    bool hideFull = true, alerts = false, sound = true, logMusic = false;
    std::wstring photo, soundFile, fontName;
    std::vector<Note> notes;
    std::vector<std::wstring> shortcuts;
    fs::path path;
    void load(const fs::path &dir) {
        path = dir / L"preferences.txt";
        if (!fs::exists(path))
            return;
        std::ifstream in(path);
        std::string key, value;
        while (in >> key) {
            if (key == "view")
                in >> theme >> opacity >> background >> hideFull >> alerts >> sound;
            else if (key == "ink")
                in >> ink;
            else if (key == "music")
                in >> logMusic;
            else if (key == "font" || key == "photo" || key == "app" || key == "sound") {
                if (in >> std::quoted(value)) {
                    if (key == "font")
                        fontName = wide(value);
                    else if (key == "app")
                        shortcuts.push_back(wide(value));
                    else if (key == "sound")
                        soundFile = wide(value);
                    else
                        photo = wide(value);
                }
            } else if (key == "note") {
                Note n;
                if (in >> n.done >> n.due >> std::quoted(value)) {
                    n.text = wide(value);
                    notes.push_back(n);
                }
            } else {
                std::getline(in, value);
            }
        }
        theme = std::clamp(theme, 0, 10);
        opacity = std::clamp(opacity, 60, 100);
        background = std::clamp(background, 0, 2);
    }
    bool save() const {
        auto tmp = path;
        tmp += L".tmp";
        std::ofstream out(tmp);
        out << "view " << theme << ' ' << opacity << ' ' << background << ' ' << hideFull << ' ' << alerts
            << ' ' << sound << '\n';
        out << "ink " << ink << '\n'
            << "music " << logMusic << '\n'
            << "sound " << std::quoted(utf8(soundFile)) << '\n';
        out << "font " << std::quoted(utf8(fontName)) << '\n';
        out << "photo " << std::quoted(utf8(photo)) << '\n';
        for (const auto &item : shortcuts)
            out << "app " << std::quoted(utf8(item)) << '\n';
        for (const auto &n : notes)
            out << "note " << n.done << ' ' << n.due << ' ' << std::quoted(utf8(n.text)) << '\n';
        out.close();
        return out &&
               MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    }
};
inline bool autorun(bool change = false) {
    constexpr wchar_t key[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
    DWORD bytes = 0;
    bool on = RegGetValueW(HKEY_CURRENT_USER, key, L"IslandTime", RRF_RT_REG_SZ, nullptr, nullptr, &bytes) ==
              ERROR_SUCCESS;
    if (!change)
        return on;
    if (on)
        return RegDeleteKeyValueW(HKEY_CURRENT_USER, key, L"IslandTime") == ERROR_SUCCESS;
    wchar_t exe[32768];
    DWORD n = GetModuleFileNameW(nullptr, exe, ARRAYSIZE(exe));
    std::wstring cmd = L"\"" + std::wstring(exe, n) + L"\"";
    return RegSetKeyValueW(HKEY_CURRENT_USER, key, L"IslandTime", REG_SZ, cmd.c_str(),
                           DWORD((cmd.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}
inline std::wstring chooseFile(HWND window, bool image, bool sound = false) {
    wchar_t file[32768]{};
    OPENFILENAMEW dialog{sizeof(dialog)};
    dialog.hwndOwner = window;
    dialog.lpstrFile = file;
    dialog.nMaxFile = ARRAYSIZE(file);
    dialog.lpstrFilter = sound   ? L"Звук WAV\0*.wav\0\0"
                         : image ? L"Изображения\0*.jpg;*.jpeg;*.png;*.bmp\0\0"
                                 : L"Программы и ярлыки\0*.exe;*.lnk\0\0";
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
    return GetOpenFileNameW(&dialog) ? file : L"";
}
} // namespace island
