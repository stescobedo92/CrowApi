find_package (GTest CONFIG REQUIRED)
include (GoogleTest)

add_executable (CrowApiTests
  "ApiDocsTests.cpp"
  "AuthTests.cpp"
  "ApiTest.h"
  "ConfigTests.cpp"
  "DatabaseTests.cpp"
  "HttpTests.cpp"
  "InventoryTests.cpp"
  "ReportTests.cpp"
  "StaffTests.cpp"
)

target_link_libraries (CrowApiTests PRIVATE CrowApiCore GTest::gtest_main)

# PRE_TEST: the DLLs are not next to the executable yet when it is linked.
gtest_discover_tests (CrowApiTests DISCOVERY_MODE PRE_TEST)
