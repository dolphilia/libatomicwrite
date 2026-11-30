cmake_minimum_required(VERSION 3.21)
project(atomicwrite_consumer LANGUAGES C CXX)

find_package(atomicwrite CONFIG REQUIRED)

add_executable(consumer_c main.c)
set_target_properties(consumer_c PROPERTIES
    C_STANDARD 99 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
target_link_libraries(consumer_c PRIVATE atomicwrite::atomicwrite)

add_executable(consumer_cpp main.cpp)
set_target_properties(consumer_cpp PROPERTIES
    CXX_STANDARD 11 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
target_link_libraries(consumer_cpp PRIVATE atomicwrite::atomicwrite)

enable_testing()
add_test(NAME consumer.c99 COMMAND consumer_c)
add_test(NAME consumer.cpp COMMAND consumer_cpp)
