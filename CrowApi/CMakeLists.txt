# CMakeList.txt : CMake project for CrowApi, include source and define
# project specific logic here.
#

# Add source to this project's executable.
add_executable (CrowApi "CrowApi.cpp" "CrowApi.h" "OfficeFlow.h" "OfficeFlow.cpp")

find_package(Crow CONFIG REQUIRED)

if (CMAKE_VERSION VERSION_GREATER 3.12)
  set_property(TARGET CrowApi PROPERTY CXX_STANDARD 20)
endif()

target_link_libraries(CrowApi PRIVATE Crow::Crow)