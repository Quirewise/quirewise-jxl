cmake_minimum_required(VERSION 3.21)
project(QuirewiseJxl VERSION 0.9.0 LANGUAGES C)

# Quirewise JPEG XL: standalone lossless Modular codec in ISO C11.
# No external dependencies. The only link dependency is the C standard library.

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
include(CTest)
include(CheckLinkerFlag)

# Reproducible binaries: omit the PE build timestamp when the active linker
# accepts the flag. Probing keeps GCC MinGW/MSVC reproducible and lets
# toolchains whose linkers reject the flag (for example Zig CC) build as-is.
set(QUIREWISE_JXL_NO_TIMESTAMP_LINK_OPTIONS "")
if(MINGW)
    check_linker_flag(C "-Wl,--no-insert-timestamp"
        QUIREWISE_JXL_LINKER_NO_INSERT_TIMESTAMP)
    if(QUIREWISE_JXL_LINKER_NO_INSERT_TIMESTAMP)
        set(QUIREWISE_JXL_NO_TIMESTAMP_LINK_OPTIONS
            "-Wl,--no-insert-timestamp")
    endif()
elseif(MSVC)
    check_linker_flag(C "/Brepro" QUIREWISE_JXL_LINKER_BREPRO)
    if(QUIREWISE_JXL_LINKER_BREPRO)
        set(QUIREWISE_JXL_NO_TIMESTAMP_LINK_OPTIONS "/Brepro")
    endif()
endif()

option(QUIREWISE_JXL_BUILD_SHARED "Build as a shared library" OFF)
option(QUIREWISE_JXL_BUILD_TOOL "Build the jxltool command line tool" ON)
option(QUIREWISE_JXL_BUILD_EXAMPLES "Build the direct-call examples" ON)

if(QUIREWISE_JXL_BUILD_SHARED)
    set(QW_LIBRARY_TYPE SHARED)
else()
    set(QW_LIBRARY_TYPE STATIC)
endif()

add_library(quirewise_jxl ${QW_LIBRARY_TYPE}
    src/jxl_ans.c
    src/jxl_bits.c
    src/jxl_decode.c
    src/jxl_encode.c
    src/jxl_entropy.c
    src/jxl_headers.c
    src/jxl_histogram.c
    src/jxl_huffman.c
    src/jxl_modular.c
    src/jxl_public.c)
add_library(Quirewise::Jxl ALIAS quirewise_jxl)
set_target_properties(quirewise_jxl PROPERTIES
    EXPORT_NAME Jxl
    OUTPUT_NAME quirewise_jxl
    POSITION_INDEPENDENT_CODE ON
    C_STANDARD 11
    C_STANDARD_REQUIRED ON
    C_VISIBILITY_PRESET hidden)
if(NOT WIN32)
    set_target_properties(quirewise_jxl PROPERTIES
        VERSION ${PROJECT_VERSION}
        SOVERSION ${PROJECT_VERSION_MAJOR})
endif()
target_compile_features(quirewise_jxl PUBLIC c_std_11)
target_include_directories(quirewise_jxl
    PUBLIC
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
        "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>"
    PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_definitions(quirewise_jxl PRIVATE
    QUIREWISE_JXL_BUILD_VERSION="${PROJECT_VERSION}"
    QUIREWISE_JXL_BUILDING)
if(QUIREWISE_JXL_BUILD_SHARED)
    target_compile_definitions(quirewise_jxl PUBLIC QUIREWISE_JXL_SHARED)
    if(QUIREWISE_JXL_NO_TIMESTAMP_LINK_OPTIONS)
        target_link_options(quirewise_jxl PRIVATE
            ${QUIREWISE_JXL_NO_TIMESTAMP_LINK_OPTIONS})
    endif()
endif()
if(MSVC)
    target_compile_options(quirewise_jxl PRIVATE /W4)
else()
    target_compile_options(quirewise_jxl PRIVATE -Wall -Wextra -Wpedantic
        -Wshadow -Wstrict-prototypes -Wmissing-prototypes)
endif()

if(QUIREWISE_JXL_BUILD_TOOL)
    add_executable(jxltool tools/jxltool.c)
    target_compile_features(jxltool PRIVATE c_std_11)
    target_link_libraries(jxltool PRIVATE Quirewise::Jxl)
    if(MSVC)
        target_compile_options(jxltool PRIVATE /W4)
    else()
        target_compile_options(jxltool PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    if(QUIREWISE_JXL_NO_TIMESTAMP_LINK_OPTIONS)
        target_link_options(jxltool PRIVATE
            ${QUIREWISE_JXL_NO_TIMESTAMP_LINK_OPTIONS})
    endif()
    install(TARGETS jxltool RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()

if(QUIREWISE_JXL_BUILD_EXAMPLES)
    add_executable(jxl_direct_call_example examples/direct_call.c)
    target_compile_features(jxl_direct_call_example PRIVATE c_std_11)
    target_link_libraries(jxl_direct_call_example PRIVATE Quirewise::Jxl)
    if(MSVC)
        target_compile_options(jxl_direct_call_example PRIVATE /W4)
    else()
        target_compile_options(jxl_direct_call_example PRIVATE -Wall -Wextra
            -Wpedantic)
    endif()
endif()

install(TARGETS quirewise_jxl EXPORT QuirewiseJxlTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(FILES README.md CHANGELOG.md LICENSE SECURITY.md DEPENDENCIES.md
    DESTINATION ${CMAKE_INSTALL_DOCDIR})
install(DIRECTORY docs DESTINATION ${CMAKE_INSTALL_DOCDIR})
install(EXPORT QuirewiseJxlTargets
    NAMESPACE Quirewise::
    FILE QuirewiseJxlTargets.cmake
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/QuirewiseJxl)

configure_package_config_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/QuirewiseJxlConfig.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/QuirewiseJxlConfig.cmake"
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/QuirewiseJxl)
write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/QuirewiseJxlConfigVersion.cmake"
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMajorVersion)
install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/QuirewiseJxlConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/QuirewiseJxlConfigVersion.cmake"
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/QuirewiseJxl)

if(BUILD_TESTING)
    function(qw_jxl_test name source)
        add_executable(${name} ${source})
        target_compile_features(${name} PRIVATE c_std_11)
        target_link_libraries(${name} PRIVATE Quirewise::Jxl)
        target_compile_definitions(${name} PRIVATE
            QUIREWISE_JXL_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data")
        if(MSVC)
            target_compile_options(${name} PRIVATE /W4)
        else()
            target_compile_options(${name} PRIVATE -Wall -Wextra -Wpedantic)
        endif()
        add_test(NAME ${name} COMMAND ${name})
    endfunction()

    qw_jxl_test(quirewise_jxl_decode_test tests/jxl_decode_test.c)
    qw_jxl_test(quirewise_jxl_encode_test tests/jxl_encode_test.c)
    qw_jxl_test(quirewise_jxl_fuzz_smoke tests/jxl_fuzz_smoke.c)

    if(TARGET jxltool)
        find_package(Python3 COMPONENTS Interpreter QUIET)
        if(Python3_Interpreter_FOUND)
            add_test(NAME quirewise_jxl_tool
                COMMAND "${Python3_EXECUTABLE}"
                        "${CMAKE_CURRENT_SOURCE_DIR}/tests/jxl_tool_test.py"
                        "$<TARGET_FILE:jxltool>"
                        "${CMAKE_CURRENT_SOURCE_DIR}/tests/data")
        else()
            message(STATUS "Python3 not found; quirewise_jxl_tool is skipped")
        endif()
    endif()
endif()
