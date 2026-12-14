cmake_minimum_required(VERSION 3.24)
project(Constellation LANGUAGES CXX)

add_executable(constellation src/main.cpp)
target_compile_features(constellation PRIVATE cxx_std_20)

enable_testing()
add_test(NAME brightest COMMAND constellation)
set_tests_properties(brightest PROPERTIES PASS_REGULAR_EXPRESSION "Sirius")
