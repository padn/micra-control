cmake_minimum_required(VERSION 3.20)
project(pacamara_native_tests LANGUAGES CXX)

include(CTest)
include(FetchContent)

set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)

FetchContent_Declare(
  googletest
  GIT_REPOSITORY https://github.com/google/googletest.git
  GIT_TAG v1.15.2
  GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(googletest)

add_executable(controller_tests
  ../main/controller_state.cpp
  ../main/device_settings_validation.cpp
  ../main/ha_protocol.cpp
  ../main/setup_form.cpp
  controller_state_test.cpp
  device_settings_validation_test.cpp
  ha_protocol_test.cpp
  setup_form_test.cpp
)
target_include_directories(controller_tests PRIVATE ../main)
target_compile_features(controller_tests PRIVATE cxx_std_17)
target_link_libraries(controller_tests PRIVATE GTest::gtest_main)

if(MSVC)
  target_compile_definitions(controller_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
  target_compile_options(controller_tests PRIVATE /W4 /WX)
else()
  target_compile_options(controller_tests PRIVATE -Wall -Wextra -Werror -pedantic)
endif()

include(GoogleTest)
gtest_discover_tests(controller_tests)
