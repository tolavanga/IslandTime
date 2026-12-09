#pragma once
#include "history.hpp"
#include <filesystem>
#include <fstream>
#include <sstream>
#include <iomanip>
#include <stdexcept>
#include <windows.h>
#include <shlobj.h>

namespace island {
namespace fs = std::filesystem;
struct Storage {
    fs::path directory;
    HANDLE lock = INVALID_HANDLE_VALUE;
    ~Storage() {
        if (lock != INVALID_HANDLE_VALUE)
            CloseHandle(lock);
    }
    bool open(History &history, const wchar_t *section = L"") {
        wchar_t buffer[MAX_PATH];
        if (FAILED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA | CSIDL_FLAG_CREATE, nullptr, 0, buffer)))
            throw std::runtime_error("LocalAppData");
        directory = fs::path(buffer) / L"IslandTime";
        if (*section)
            directory /= section;
        fs::create_directories(directory);
        lock = CreateFileW((directory / L"session.lock").c_str(), GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
        if (lock == INVALID_HANDLE_VALUE) {
            if (GetLastError() == ERROR_SHARING_VIOLATION)
                return false;
            throw std::runtime_error("lock");
        }
        for (const auto &file : fs::directory_iterator(directory)) {
            auto name = file.path().filename().wstring();
            if (name.size() != 8 || name.substr(4) != L".tsv" ||
                name.substr(0, 4).find_first_not_of(L"0123456789") != std::wstring::npos)
                continue;
            std::ifstream in(file.path());
            std::string line;
            if (!std::getline(in, line) || line != "IslandTime 1")
                throw std::runtime_error("header");
            int year = std::stoi(name.substr(0, 4));
            while (std::getline(in, line)) {
                std::istringstream row(line);
                int key;
                std::string app;
                long long seconds;
                if (!(row >> key))
                    throw std::runtime_error("date");
                Date d = Date::decode(key);
                if (d.y != year || d.m < 1 || d.m > 12 || d.d < 1 || d.d > days(d.y, d.m))
                    throw std::runtime_error("date");
                if (!(row >> std::quoted(app) >> seconds) || app.empty() || seconds <= 0)
                    throw std::runtime_error("entry");
                std::string extra;
                if ((row >> extra) || !history.records[key].emplace(app, seconds).second)
                    throw std::runtime_error("row");
            }
            if (!in.eof())
                throw std::runtime_error("read");
        }
        return true;
    }
    bool save(History &history) const {
        while (!history.dirty.empty()) {
            int year = *history.dirty.begin();
            fs::path path = directory / (std::to_wstring(year) + L".tsv"), tmp = path;
            tmp += L".tmp";
            std::ofstream out(tmp, std::ios::trunc);
            out << "IslandTime 1\n";
            for (auto it = history.records.lower_bound(year * 10000);
                 it != history.records.end() && it->first / 10000 == year; ++it) {
                for (const auto &item : it->second)
                    out << it->first << '\t' << std::quoted(item.first) << '\t' << item.second << '\n';
            }
            out.close();
            if (!out ||
                !MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
                return false;
            history.dirty.erase(year);
        }
        return true;
    }
};
} // namespace island
