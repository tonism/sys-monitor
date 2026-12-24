cmake_minimum_required(VERSION 3.21)
project(sys-monitor LANGUAGES CXX RC)

add_executable(sys-monitor WIN32
  src/main.cpp
  src/config.cpp
  src/sensors.cpp
  src/shared_memory.cpp
  src/identity.cpp
  src/counters.cpp
  src/layout.cpp
  src/snap.cpp
  src/render.cpp
  src/trayicon.cpp
  src/selftest.cpp
  src/sys-monitor.rc
  src/sys-monitor.manifest
)
set_source_files_properties(src/sys-monitor.rc PROPERTIES
  OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/sys-monitor.ico;${CMAKE_CURRENT_SOURCE_DIR}/src/sys-monitor.manifest")

target_compile_features(sys-monitor PRIVATE cxx_std_17)
target_compile_definitions(sys-monitor PRIVATE
  UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX
  WINVER=0x0A00 _WIN32_WINNT=0x0A00
)
target_include_directories(sys-monitor PRIVATE src)

if(MSVC)
  target_compile_options(sys-monitor PRIVATE
    "$<$<COMPILE_LANGUAGE:CXX>:/utf-8;/W4;/permissive-;/GS>"
    "$<$<AND:$<COMPILE_LANGUAGE:CXX>,$<CONFIG:Release>>:/O1>")
  set_property(TARGET sys-monitor PROPERTY
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

target_link_libraries(sys-monitor PRIVATE
  user32 gdi32 shell32 dwmapi dxgi advapi32 ole32 setupapi cfgmgr32 iphlpapi ws2_32
)

set_target_properties(sys-monitor PROPERTIES
  RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
  RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
)

enable_testing()
add_test(NAME sys-monitor-selftest COMMAND sys-monitor --self-test)
