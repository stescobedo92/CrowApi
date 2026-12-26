# CMakeList.txt : CMake project for CrowApi, include source and define
# project specific logic here.
#
find_package (Crow CONFIG REQUIRED)
find_package (nlohmann_json CONFIG REQUIRED)
find_package (SQLiteCpp CONFIG REQUIRED)
find_package (swaggercpp CONFIG REQUIRED)
find_package (unofficial-sodium CONFIG REQUIRED)

# Everything except main(), so the tests can link against it.
add_library (CrowApiCore STATIC
  "ApiDocs.cpp" "ApiDocs.h"
  "ApiError.cpp" "ApiError.h"
  "BodyReader.cpp" "BodyReader.h"
  "AuthService.cpp" "AuthService.h"
  "Config.cpp" "Config.h"
  "Crypto.cpp" "Crypto.h"
  "Database.cpp" "Database.h"
  "DateTime.cpp" "DateTime.h"
  "InventoryService.cpp" "InventoryService.h"
  "OfficeFlow.cpp" "OfficeFlow.h"
  "ReportService.cpp" "ReportService.h"
  "Routes.cpp" "Routes.h"
  "Sql.cpp" "Sql.h"
  "StaffService.cpp" "StaffService.h"
)

target_include_directories (CrowApiCore PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")

target_link_libraries (CrowApiCore PUBLIC
  Crow::Crow
  nlohmann_json::nlohmann_json
  SQLiteCpp
  swaggercpp::swaggercpp
  unofficial-sodium::sodium
)

add_executable (CrowApi "CrowApi.cpp")
target_link_libraries (CrowApi PRIVATE CrowApiCore)

install (TARGETS CrowApi RUNTIME DESTINATION bin)
