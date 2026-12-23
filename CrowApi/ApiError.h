#pragma once

#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

// Keeps the insertion order, so responses start with "id" instead of being sorted by key.
using Json = nlohmann::ordered_json;

struct FieldError
{
    std::string field;
    std::string message;
};

// An error the client can act on. Routes turn it into an HTTP response.
class ApiError : public std::runtime_error
{
public:
    ApiError(int status, std::string code, const std::string& message, std::vector<FieldError> details = {});

    static ApiError validation(std::vector<FieldError> details);
    static ApiError notFound(const std::string& resource, std::int64_t id);
    static ApiError conflict(std::string code, const std::string& message);

    int status() const noexcept { return status_; }
    const std::string& code() const noexcept { return code_; }
    Json toJson() const;

private:
    int status_;
    std::string code_;
    std::vector<FieldError> details_;
};
