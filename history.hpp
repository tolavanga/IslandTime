#pragma once
#include <algorithm>
#include <string>
#include <cstdlib>
#include <ctime>
#include <map>
#include <numeric>
#include <set>
#include <vector>

namespace island {
struct Date {
    int y, m, d;
    int key() const {
        return y * 10000 + m * 100 + d;
    }
    static Date decode(int k) {
        return {k / 10000, k / 100 % 100, k % 100};
    }
};
inline int days(int y, int m) {
    constexpr int lengths[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return lengths[m - 1] + (m == 2 && y % 4 == 0 && (y % 100 != 0 || y % 400 == 0));
}
inline Date date(const std::tm &t) {
    return {t.tm_year + 1900, t.tm_mon + 1, t.tm_mday};
}
inline std::tm local(std::time_t t) {
    std::tm out{};
#ifdef _WIN32
    localtime_s(&out, &t);
#else
    localtime_r(&t, &out);
#endif
    return out;
}
enum class Period { Day, Month, Year };
inline Date start(Date d, Period p) {
    if (p != Period::Day)
        d.d = 1;
    if (p == Period::Year)
        d.m = 1;
    return d;
}
inline Date step(Date d, Period p, int delta) {
    d = start(d, p);
    if (p == Period::Year) {
        d.y += delta;
        return d;
    }
    if (p == Period::Day) {
        d.d += delta;
        if (d.d >= 1 && d.d <= days(d.y, d.m))
            return d;
    }
    d.m += delta;
    if (d.m == 0) {
        d.m = 12;
        --d.y;
    }
    if (d.m == 13) {
        d.m = 1;
        ++d.y;
    }
    d.d = (p == Period::Day && delta < 0) ? days(d.y, d.m) : 1;
    return d;
}
using Apps = std::map<std::string, long long>;
struct History {
    std::map<int, Apps> records;
    std::set<int> dirty;
    void add(std::time_t from, std::time_t to, const std::string &app) {
        while (from < to) {
            auto t = local(from);
            // Convert the next local midnight separately so that DST days can be 23 or 25 hours.
            auto midnight = t;
            midnight.tm_hour = midnight.tm_min = midnight.tm_sec = 0;
            ++midnight.tm_mday;
            midnight.tm_isdst = -1;
            auto next = std::mktime(&midnight);
            auto end = next > from ? std::min(next, to) : std::min(from + 1, to);
            records[date(t).key()][app] += end - from;
            dirty.insert(t.tm_year + 1900);
            from = end;
        }
    }
    Apps totals(Date d, Period p) const {
        d = start(d, p);
        Apps sums;
        auto end = records.lower_bound(step(d, p, 1).key());
        for (auto it = records.lower_bound(d.key()); it != end; ++it)
            for (const auto &item : it->second)
                sums[item.first] += item.second;
        return sums;
    }
};
struct Sample {
    std::time_t wall;
    long long awakeMs;
    unsigned idleSeconds;
};
constexpr int idleLimit = 300;
inline void account(History &history, Sample prev, Sample now, const std::string &app) {
    auto elapsed = now.wall - prev.wall;
    auto awake = now.awakeMs - prev.awakeMs;
    if (elapsed <= 0 || awake < 0 || std::abs(elapsed * 1000 - awake) > 2500)
        return;
    auto end = prev.wall + std::clamp(idleLimit - int(std::min(prev.idleSeconds, unsigned(idleLimit))), 0,
                                      int(std::min<std::time_t>(elapsed, idleLimit)));
    history.add(prev.wall, end, app);
    auto lastInput = now.wall - now.idleSeconds;
    if (lastInput >= prev.wall) {
        history.add(std::max(end, lastInput), std::min(now.wall, lastInput + idleLimit), app);
    }
}
} // namespace island
