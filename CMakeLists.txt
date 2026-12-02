cmake_minimum_required(VERSION 3.16)
project(adf2dms LANGUAGES C)

if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    message(FATAL_ERROR "This build targets Linux. On Windows use build.ps1.")
endif()

# Read the Windows manifest as data, without running PowerShell or reserving a build number.
set(manifest "${CMAKE_CURRENT_SOURCE_DIR}/version.psd1")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${manifest}")
file(READ "${manifest}" metadata)
if(NOT metadata MATCHES "(^|[\n;{])[ \t]*Version[ \t]*=[ \t]*'([0-9]+\\.[0-9]+(\\.[0-9]+)?)'[ \t\r]*([\n;}]|$)")
    message(FATAL_ERROR "Missing or invalid Version in version.psd1")
endif()
set(version "${CMAKE_MATCH_2}")
if(NOT metadata MATCHES "(^|[\n;{])[ \t]*BuildNumber[ \t]*=[ \t]*([0-9]+)[ \t\r]*([\n;}]|$)")
    message(FATAL_ERROR "Missing or invalid BuildNumber in version.psd1")
endif()
set(build_number "${CMAKE_MATCH_2}")
string(REPLACE "." ";" version_parts "${version}")
foreach(part IN ITEMS ${version_parts} ${build_number})
    if(part GREATER 65535)
        message(FATAL_ERROR "Version and BuildNumber components must not exceed 65535")
    endif()
endforeach()
string(TIMESTAMP build_date "%d.%m.%Y" UTC)

add_executable(adf2dms
    src/main.c src/cli.c src/adf_bitmap.c src/bit_writer.c src/buffer.c
    src/checksum.c src/deep.c src/encoder.c src/file_io.c src/heavy.c
    src/lz_position.c src/lz_search.c src/medium.c src/quick.c src/rle.c)
set_target_properties(adf2dms PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)

set(compiler "${CMAKE_C_COMPILER_ID}")
if(compiler STREQUAL "GNU")
    set(compiler "GCC")
endif()
target_compile_definitions(adf2dms PRIVATE
    ADF2DMS_VERSION_STRING="${version}"
    ADF2DMS_BUILD_STRING="${build_number}"
    ADF2DMS_RELEASE_DATE_STRING="${build_date}"
    ADF2DMS_BUILD_CONFIGURATION="${compiler} ${CMAKE_C_COMPILER_VERSION}, Linux ${CMAKE_SYSTEM_PROCESSOR}"
    $<$<CONFIG:Debug>:ADF2DMS_BUILD_DEBUG>)
