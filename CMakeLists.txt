# CMakeList.txt : Top-level CMake project file, do global configuration
# and include sub-projects here.
#
cmake_minimum_required (VERSION 3.21)

# Enable Hot Reload for MSVC compilers if supported.
if (POLICY CMP0141)
  cmake_policy(SET CMP0141 NEW)
  set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT "$<IF:$<AND:$<C_COMPILER_ID:MSVC>,$<CXX_COMPILER_ID:MSVC>>,$<$<CONFIG:Debug,RelWithDebInfo>:EditAndContinue>,$<$<CONFIG:Debug,RelWithDebInfo>:ProgramDatabase>>")
endif()

option (CROWAPI_BUILD_TESTS "Build the GoogleTest tests" ON)

# vcpkg reads this when project() runs, so it has to be set before.
if (CROWAPI_BUILD_TESTS)
  list (APPEND VCPKG_MANIFEST_FEATURES "tests")
endif()

project ("CrowApi" VERSION 1.0.0 LANGUAGES C CXX)

# swaggercpp requires C++23.
set (CMAKE_CXX_STANDARD 23)
set (CMAKE_CXX_STANDARD_REQUIRED ON)
set (CMAKE_CXX_EXTENSIONS OFF)

if (MSVC)
  add_compile_options (/W4 /permissive- /utf-8 /EHsc)
  add_compile_definitions (_CRT_SECURE_NO_WARNINGS)
else()
  add_compile_options (-Wall -Wextra)
endif()

# Include sub-projects.
add_subdirectory ("CrowApi")

if (CROWAPI_BUILD_TESTS)
  enable_testing ()
  add_subdirectory ("tests")
endif()
