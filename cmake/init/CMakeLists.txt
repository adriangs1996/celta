cmake_minimum_required(VERSION 3.21)
include(cmake/celta.cmake)
project(@NAME@ LANGUAGES C)
# Integra las operaciones de std, como at y push, donde se usan.
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)

find_package(CELTA @VERSION@ REQUIRED)
add_executable(@NAME@ src/main.c)
target_link_libraries(@NAME@ PRIVATE CELTA::std)
