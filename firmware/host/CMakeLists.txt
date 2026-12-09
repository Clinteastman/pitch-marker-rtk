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
  ${CORE}/rtcm.cpp ${CORE}/settings.cpp ${CORE}/status.cpp ${CORE}/websocket.cpp ${CORE}/net.cpp
  ${CORE}/web_server.cpp ${CORE}/setup_page.cpp)
target_include_directories(pmcore PUBLIC ${CORE})
if(MSVC)
  target_compile_options(pmcore PRIVATE /W4)
else()
  target_compile_options(pmcore PRIVATE -Wall -Wextra -Wshadow -Wconversion -Wno-sign-conversion)
endif()

if(WIN32)
  target_link_libraries(pmcore PUBLIC ws2_32)
endif()

# The phone page, gzipped into a header, exactly as the ESP32 build does it.
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(WEB_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../../sim/web CACHE PATH "phone page folder to serve")
file(GLOB WEB_FILES ${WEB_DIR}/*)
set(WEB_HEADER ${CMAKE_CURRENT_BINARY_DIR}/gen/web_assets.h)
add_custom_command(OUTPUT ${WEB_HEADER}
  COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/../tools/embed_web.py ${WEB_DIR} ${WEB_HEADER}
  DEPENDS ${WEB_FILES} ${CMAKE_CURRENT_SOURCE_DIR}/../tools/embed_web.py)
add_custom_target(web_assets DEPENDS ${WEB_HEADER})

add_executable(pmcore_tests
  tests/main.cpp tests/test_framing.cpp tests/test_settings.cpp tests/test_ntrip.cpp tests/test_web.cpp)
target_link_libraries(pmcore_tests pmcore)

add_executable(pmrover_host host_main.cpp)
target_link_libraries(pmrover_host pmcore)
add_dependencies(pmrover_host web_assets)
target_include_directories(pmrover_host PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/gen)

enable_testing()
add_test(NAME pmcore_tests COMMAND pmcore_tests)
