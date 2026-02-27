cmake_minimum_required(VERSION 3.20)
project(fsrs-cpp
    VERSION 0.1.0
    DESCRIPTION "Pure C++20 FSRS-6 spaced repetition scheduler"
    LANGUAGES CXX
)

# fsrs-cpp — Zero external dependencies. MIT license.
# Source: clean-room port from FSRS-6 published formulas (Ye, 2024)

add_library(fsrs STATIC
    src/fsrs.cpp
)

target_include_directories(fsrs
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

target_compile_features(fsrs PUBLIC cxx_std_20)

# Silence warnings in third-party code
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(fsrs PRIVATE -w)
endif()

# Must be PIC when linked into shared CAPI libs
set_target_properties(fsrs PROPERTIES POSITION_INDEPENDENT_CODE ON)

# Install
install(TARGETS fsrs EXPORT FsrsCppTargets
    ARCHIVE DESTINATION lib
)

install(DIRECTORY include/fsrs DESTINATION include)

install(EXPORT FsrsCppTargets
    FILE FsrsCppTargets.cmake
    NAMESPACE fsrs::
    DESTINATION lib/cmake/fsrs-cpp
)
