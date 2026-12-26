#include "DateTime.h"

#include <charconv>
#include <chrono>
#include <ctime>

std::string nowIso()
{
    const std::time_t now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif

    char buffer[32];
    const std::size_t length = std::strftime(buffer, sizeof(buffer), "%Y-%m-%dT%H:%M:%S%z", &local);
    std::string text(buffer, length);
    // strftime writes the offset as -0600 and ISO 8601 extended format needs -06:00.
    text.insert(text.size() - 2, ":");
    return text;
}

std::int64_t unixNow()
{
    return std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

bool isValidDate(std::string_view text)
{
    if (text.size() != 10 || text[4] != '-' || text[7] != '-') return false;

    const auto number = [text](std::size_t start, std::size_t count) {
        int value = -1;
        const char* first = text.data() + start;
        const auto [parsedUntil, error] = std::from_chars(first, first + count, value);
        return error == std::errc{} && parsedUntil == first + count ? value : -1;
    };

    const int year = number(0, 4);
    const int month = number(5, 2);
    const int day = number(8, 2);
    if (year < 0 || month < 0 || day < 0) return false;

    return std::chrono::year_month_day{
        std::chrono::year{year},
        std::chrono::month{static_cast<unsigned>(month)},
        std::chrono::day{static_cast<unsigned>(day)}}.ok();
}
