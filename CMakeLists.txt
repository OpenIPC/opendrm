cmake_minimum_required(VERSION 3.10)

project(opendrm
    VERSION 1.0.0
    DESCRIPTION "Linux DRM/KMS abstraction for embedded display output"
    LANGUAGES C
)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Dependencies
find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBDRM REQUIRED libdrm)

# Library target
add_library(opendrm_lib STATIC
    src/opendrm.c
    src/opendrm.h
)

target_include_directories(opendrm_lib
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${LIBDRM_INCLUDE_DIRS}
)

target_compile_options(opendrm_lib PRIVATE
    ${LIBDRM_CFLAGS_OTHER}
    -Wall
    -Wextra
    -Wno-unused-parameter
)

target_link_libraries(opendrm_lib
    PUBLIC ${LIBDRM_LIBRARIES}
)

# CLI executable
add_executable(opendrm
    src/main.c
)

target_include_directories(opendrm
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${LIBDRM_INCLUDE_DIRS}
)

target_compile_options(opendrm PRIVATE
    ${LIBDRM_CFLAGS_OTHER}
    -Wall
    -Wextra
    -Wno-unused-parameter
)

target_link_libraries(opendrm
    PRIVATE opendrm_lib
)

# Installation
include(GNUInstallDirs)

install(TARGETS opendrm
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)

install(TARGETS opendrm_lib
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
)

install(FILES src/opendrm.h
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/opendrm
)
