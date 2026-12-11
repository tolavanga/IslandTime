#include "history.hpp"
#include <cassert>
#include <iostream>
using namespace island;
std::time_t stamp(int y, int m, int d, int h, int min, int s) {
    std::tm t{};
    t.tm_year = y - 1900;
    t.tm_mon = m - 1;
    t.tm_mday = d;
    t.tm_hour = h;
    t.tm_min = min;
    t.tm_sec = s;
    t.tm_isdst = -1;
    return std::mktime(&t);
}
int main() {
#ifdef _WIN32
    _putenv_s("TZ", "EST5EDT");
    _tzset();
#else
    setenv("TZ", "America/New_York", 1);
    tzset();
#endif
    History H;
    auto t = stamp(2024, 12, 31, 23, 59, 50);
    H.add(t, t + 30, "Редактор");
    assert(H.totals({2024, 12, 31}, Period::Day)["Редактор"] == 10);
    assert(H.totals({2025, 1, 1}, Period::Year)["Редактор"] == 20);
    assert(H.totals({2024, 7, 5}, Period::Year)["Редактор"] == 10);
    auto a = stamp(2024, 2, 29, 23, 59, 55);
    H.add(a, a + 10, "Chat");
    assert(H.totals({2024, 2, 15}, Period::Month)["Chat"] == 5);
    assert(step({2024, 3, 1}, Period::Day, -1).key() == 20240229);
    assert(step({2025, 1, 1}, Period::Month, -1).key() == 20241201);
    H.add(stamp(2024, 3, 10, 0, 0, 0), stamp(2024, 3, 11, 0, 0, 0), "DST");
    H.add(stamp(2024, 11, 3, 0, 0, 0), stamp(2024, 11, 4, 0, 0, 0), "DST");
    assert(H.totals({2024, 3, 10}, Period::Day)["DST"] == 23 * 3600);
    assert(H.totals({2024, 11, 3}, Period::Day)["DST"] == 25 * 3600);
    History idle;
    account(idle, {t, 1000, 296}, {t + 15, 16000, 311}, "A");
    account(idle, {t + 15, 16000, 311}, {t + 30, 31000, 3}, "A");
    account(idle, {t + 30, 31000, 3}, {t + 3630, 31010, 5}, "A");
    assert(idle.totals({2024, 12, 31}, Period::Year)["A"] == 4);
    assert(idle.totals({2025, 1, 1}, Period::Year)["A"] == 3);
    std::cout << "PASS midnight, leap day, day/month/year totals, date navigation, 23/25-hour dates, idle "
                 "cutoff, resumed input and sleep\n";
}
