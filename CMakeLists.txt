cmake_minimum_required(VERSION 3.16)

project(Linux2026-27)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(watcher Demo/Process/Watcher/Watcher.cpp)