cmake_minimum_required(VERSION 3.24)
project(CppCode VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
include(CTest)
include(GNUInstallDirs)
find_package(Qt6 6.5 REQUIRED COMPONENTS Widgets Concurrent)
find_package(PkgConfig REQUIRED)
pkg_check_modules(VTERM REQUIRED IMPORTED_TARGET vterm>=0.3)

add_library(workbench STATIC
    src/core/files.cpp
    src/core/search.cpp
    src/core/process.cpp
    src/core/protocol.cpp
)
target_include_directories(workbench PUBLIC src)
target_link_libraries(workbench PUBLIC Qt6::Widgets Qt6::Concurrent PkgConfig::VTERM)
target_compile_options(workbench PRIVATE -Wall -Wextra -Wpedantic)
install(TARGETS workbench ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})

if(BUILD_TESTING)
    find_package(Qt6 6.5 REQUIRED COMPONENTS Test)
    function(cppcode_test name)
        add_executable(${name} tests/${name}.cpp)
        target_link_libraries(${name} PRIVATE workbench Qt6::Test)
        add_test(NAME ${name} COMMAND ${name})
        set_tests_properties(${name} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)
    endfunction()
    cppcode_test(core_test)
endif()
