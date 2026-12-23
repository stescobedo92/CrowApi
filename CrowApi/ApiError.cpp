#include "ApiError.h"

#include <utility>

ApiError::ApiError(int status, std::string code, const std::string& message, std::vector<FieldError> details)
    : std::runtime_error(message), status_(status), code_(std::move(code)), details_(std::move(details))
{
}

ApiError ApiError::validation(std::vector<FieldError> details)
{
    return ApiError(400, "validation_error", "Some fields have invalid values", std::move(details));
}

ApiError ApiError::notFound(const std::string& resource, std::int64_t id)
{
    return ApiError(404, "not_found", "There is no " + resource + " with id " + std::to_string(id));
}

ApiError ApiError::conflict(std::string code, const std::string& message)
{
    return ApiError(409, std::move(code), message);
}

Json ApiError::toJson() const
{
    Json error = {{"code", code_}, {"message", what()}};
    if (!details_.empty())
    {
        Json details = Json::array();
        for (const auto& detail : details_)
        {
            details.push_back({{"field", detail.field}, {"message", detail.message}});
        }
        error["details"] = std::move(details);
    }
    return {{"error", std::move(error)}};
}
