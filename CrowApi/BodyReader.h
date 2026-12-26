#pragma once

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <vector>

#include "ApiError.h"

// Reads and validates the fields of a JSON body. Problems are collected so the
// client gets all of them at once: call throwIfInvalid() after reading, and
// before using any of the values.
class BodyReader
{
public:
    explicit BodyReader(const Json& body);

    std::string text(const std::string& field, std::size_t maxLength = 120);
    std::optional<std::string> optionalText(const std::string& field, std::size_t maxLength = 500);
    std::string oneOf(const std::string& field, std::initializer_list<const char*> allowed);
    std::string date(const std::string& field);

    std::int64_t id(const std::string& field);
    std::optional<std::int64_t> optionalId(const std::string& field);

    double number(const std::string& field);
    std::optional<double> optionalNumber(const std::string& field);
    // Greater than zero, rounded to three decimals (grams when the unit is kg).
    double quantity(const std::string& field);

    bool boolean(const std::string& field);
    bool booleanOr(const std::string& field, bool fallback);

    void addError(const std::string& field, const std::string& message);
    void rejectUnknown(std::initializer_list<const char*> allowed);
    void throwIfInvalid() const;

private:
    // nullptr when the field is missing or null.
    const Json* find(const std::string& field) const;
    const Json* require(const std::string& field);

    std::string readText(const std::string& field, const Json& value, std::size_t maxLength);
    std::int64_t readId(const std::string& field, const Json& value);
    double readNumber(const std::string& field, const Json& value);
    bool readBoolean(const std::string& field, const Json& value);

    const Json& body_;
    std::vector<FieldError> errors_;
};
