cmake_minimum_required(VERSION 3.16)
project(alfs_scheduler LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(alfs
  src/scheduler/Scheduler.cpp
  src/scheduler/Cgroup.cpp
  src/scheduler/Event.cpp
  src/utils/Socket.cpp
  src/utils/Config.cpp
)

target_include_directories(alfs PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_compile_options(alfs PRIVATE -Wall -Wextra -Wpedantic)

add_executable(alfs_sched
  src/main.cpp
)

target_link_libraries(alfs_sched PRIVATE alfs)

option(ALFS_BUILD_TESTS "Build unit tests" ON)

if(ALFS_BUILD_TESTS)
  enable_testing()
  add_executable(alfs_tests
    tests/test_main.cpp
    tests/test_runqueue.cpp
    tests/test_scheduler_basic.cpp
  )
  target_link_libraries(alfs_tests PRIVATE alfs)
  add_test(NAME alfs_tests COMMAND alfs_tests)
endif()
