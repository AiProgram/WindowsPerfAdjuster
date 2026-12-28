cmake_minimum_required(VERSION 3.20)

project(WindowsPerfAdjuster VERSION 1.0.0 LANGUAGES CXX)

add_executable(winperf
    src/common.cpp
    src/winapi.cpp
    src/child_process.cpp
    src/worker.cpp
    src/demos.cpp
    src/manage.cpp
    src/process_group.cpp
    src/json.cpp
    src/registry.cpp
    src/policy_catalog.cpp
    src/policy.cpp
    src/main.cpp
)

set_target_properties(winperf PROPERTIES OUTPUT_NAME "winperf")
target_compile_features(winperf PRIVATE cxx_std_17)
target_compile_definitions(winperf PRIVATE
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    _WIN32_WINNT=0x0A00
)

if(MSVC)
    target_compile_options(winperf PRIVATE /W4 /utf-8 /EHsc)
    set_property(TARGET winperf PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

if(WIN32)
    target_link_libraries(winperf PRIVATE psapi advapi32)
endif()

install(TARGETS winperf RUNTIME DESTINATION bin)
