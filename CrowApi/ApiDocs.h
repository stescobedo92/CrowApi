#pragma once

#include <string>

#include <swaggercpp/document.hpp>

// The OpenAPI description of every route in Routes.cpp. serverUrl is where
// Swagger UI sends the "Try it out" requests.
swaggercpp::Document buildApiDocument(const std::string& serverUrl);
