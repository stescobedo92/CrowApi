#pragma once
#include "crow.h"
#include <string>
#include <iostream>
#include <fstream>
#include <sstream>
#include <string_view>

class OfficeFlow
{
public:
    crow::json::wvalue handleEntrance();
    crow::json::wvalue handleDeparture();
    crow::json::wvalue handleDepartment(const std::string&);

private:
    const std::string getCurrentTime();
    void saveToDeptFile(const std::string&);
};