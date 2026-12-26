#pragma once

#include <cstdint>
#include <string>
#include <string_view>

// Local time with its UTC offset, for example 2026-12-23T08:01:12-06:00.
// The first ten characters are the local date, and SQLite understands the offset.
std::string nowIso();

// True for a real calendar date written as YYYY-MM-DD.
bool isValidDate(std::string_view text);

std::int64_t unixNow();
