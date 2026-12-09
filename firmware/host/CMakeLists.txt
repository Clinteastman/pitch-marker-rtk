# PC build of the firmware core: unit tests and the host rover used for the
# integration run against pmsim. See firmware/README.md.
cmake_minimum_required(VERSION 3.16)
project(pitch_rtk_host CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Debug)
endif()

set(CORE ${CMAKE_CURRENT_SOURCE_DIR}/../lib/pmcore/src)
add_library(pmcore STATIC
  ${CORE}/chunker.cpp ${CORE}/nmea.cpp ${CORE}/ntrip.cpp ${CORE}/rover_core.cpp
  ${CORE}/rtcm.cpp ${CORE}/settings.cpp ${CORE}/status.cpp)
target_include_directories(pmcore PUBLIC ${CORE})
if(MSVC)
  target_compile_options(pmcore PRIVATE /W4)
else()
  target_compile_options(pmcore PRIVATE -Wall -Wextra -Wshadow -Wconversion -Wno-sign-conversion)
endif()

add_executable(pmcore_tests
  tests/main.cpp tests/test_framing.cpp tests/test_settings.cpp tests/test_ntrip.cpp)
target_link_libraries(pmcore_tests pmcore)

add_executable(pmrover_host host_main.cpp)
target_link_libraries(pmrover_host pmcore)
if(WIN32)
  target_link_libraries(pmrover_host ws2_32)
endif()

enable_testing()
add_test(NAME pmcore_tests COMMAND pmcore_tests)
