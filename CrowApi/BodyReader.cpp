#include "BodyReader.h"

#include <algorithm>
#include <cmath>

#include "DateTime.h"

namespace
{
    std::string trim(const std::string& text)
    {
        const char* blanks = " \t\r\n";
        const auto first = text.find_first_not_of(blanks);
        if (first == std::string::npos) return {};
        return text.substr(first, text.find_last_not_of(blanks) - first + 1);
    }

    std::size_t utf8Length(const std::string& text)
    {
        return static_cast<std::size_t>(std::count_if(text.begin(), text.end(), [](char c) {
            return (static_cast<unsigned char>(c) & 0xC0) != 0x80;
        }));
    }
}

BodyReader::BodyReader(const Json& body) : body_(body)
{
    if (!body.is_object())
    {
        throw ApiError(400, "validation_error", "The body must be a JSON object");
    }
}

const Json* BodyReader::find(const std::string& field) const
{
    const auto found = body_.find(field);
    return found == body_.end() || found->is_null() ? nullptr : &*found;
}

const Json* BodyReader::require(const std::string& field)
{
    const Json* value = find(field);
    if (value == nullptr) addError(field, "is required");
    return value;
}

std::string BodyReader::readText(const std::string& field, const Json& value, std::size_t maxLength)
{
    if (!value.is_string())
    {
        addError(field, "must be a string");
        return {};
    }
    std::string text = trim(value.get<std::string>());
    if (utf8Length(text) > maxLength)
    {
        addError(field, "cannot be longer than " + std::to_string(maxLength) + " characters");
    }
    return text;
}

std::int64_t BodyReader::readId(const std::string& field, const Json& value)
{
    if (!value.is_number_integer() || value.get<std::int64_t>() < 1)
    {
        addError(field, "must be an integer greater than 0");
        return 0;
    }
    return value.get<std::int64_t>();
}

double BodyReader::readNumber(const std::string& field, const Json& value)
{
    if (!value.is_number())
    {
        addError(field, "must be a number");
        return 0;
    }
    return value.get<double>();
}

bool BodyReader::readBoolean(const std::string& field, const Json& value)
{
    if (!value.is_boolean())
    {
        addError(field, "must be true or false");
        return false;
    }
    return value.get<bool>();
}

std::string BodyReader::text(const std::string& field, std::size_t maxLength)
{
    const Json* value = require(field);
    if (value == nullptr) return {};

    std::string text = readText(field, *value, maxLength);
    if (value->is_string() && text.empty()) addError(field, "cannot be empty");
    return text;
}

std::optional<std::string> BodyReader::optionalText(const std::string& field, std::size_t maxLength)
{
    const Json* value = find(field);
    if (value == nullptr) return std::nullopt;

    std::string text = readText(field, *value, maxLength);
    if (text.empty()) return std::nullopt;
    return text;
}

std::string BodyReader::oneOf(const std::string& field, std::initializer_list<const char*> allowed)
{
    const Json* value = require(field);
    if (value == nullptr) return {};

    if (value->is_string())
    {
        const auto text = value->get<std::string>();
        if (std::find(allowed.begin(), allowed.end(), text) != allowed.end()) return text;
    }

    std::string options;
    for (const char* option : allowed)
    {
        if (!options.empty()) options += ", ";
        options += option;
    }
    addError(field, "must be one of: " + options);
    return {};
}

std::string BodyReader::date(const std::string& field)
{
    const Json* value = require(field);
    if (value == nullptr) return {};

    if (value->is_string())
    {
        const auto text = value->get<std::string>();
        if (isValidDate(text)) return text;
    }
    addError(field, "must be a valid date in YYYY-MM-DD format");
    return {};
}

std::int64_t BodyReader::id(const std::string& field)
{
    const Json* value = require(field);
    return value == nullptr ? 0 : readId(field, *value);
}

std::optional<std::int64_t> BodyReader::optionalId(const std::string& field)
{
    const Json* value = find(field);
    if (value == nullptr) return std::nullopt;
    return readId(field, *value);
}

double BodyReader::number(const std::string& field)
{
    const Json* value = require(field);
    return value == nullptr ? 0 : readNumber(field, *value);
}

std::optional<double> BodyReader::optionalNumber(const std::string& field)
{
    const Json* value = find(field);
    if (value == nullptr) return std::nullopt;
    return readNumber(field, *value);
}

double BodyReader::quantity(const std::string& field)
{
    const Json* value = require(field);
    if (value == nullptr) return 0;

    const double rounded = std::round(readNumber(field, *value) * 1000.0) / 1000.0;
    if (value->is_number() && rounded <= 0) addError(field, "must be greater than 0");
    return rounded;
}

bool BodyReader::boolean(const std::string& field)
{
    const Json* value = require(field);
    return value != nullptr && readBoolean(field, *value);
}

bool BodyReader::booleanOr(const std::string& field, bool fallback)
{
    const Json* value = find(field);
    return value == nullptr ? fallback : readBoolean(field, *value);
}

void BodyReader::addError(const std::string& field, const std::string& message)
{
    errors_.push_back({field, message});
}

void BodyReader::rejectUnknown(std::initializer_list<const char*> allowed)
{
    for (const auto& [name, value] : body_.items())
    {
        if (std::find(allowed.begin(), allowed.end(), name) == allowed.end())
        {
            addError(name, "is not a known field");
        }
    }
}

void BodyReader::throwIfInvalid() const
{
    if (!errors_.empty()) throw ApiError::validation(errors_);
}
