#ifndef ADF2DMS_H
#define ADF2DMS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#if defined(ADF2DMS_BUILD_DEBUG)
#define ADF2DMS_BUILD_FLAVOR "debug"
#else
#define ADF2DMS_BUILD_FLAVOR "release"
#endif

#if defined(_WIN32)
#include "adf2dms_build_info.h"

#if defined(__TINYC__)
#define ADF2DMS_COMPILER_NAME "TCC"
#elif defined(__clang__)
#define ADF2DMS_STRINGIFY_INNER(value) #value
#define ADF2DMS_STRINGIFY(value) ADF2DMS_STRINGIFY_INNER(value)
#define ADF2DMS_COMPILER_NAME                                          \
    "clang " ADF2DMS_STRINGIFY(__clang_major__) "." ADF2DMS_STRINGIFY( \
        __clang_minor__) "." ADF2DMS_STRINGIFY(__clang_patchlevel__)
#else
#define ADF2DMS_COMPILER_NAME "unknown compiler"
#endif

#if defined(_WIN64)
#define ADF2DMS_ARCHITECTURE "x64"
#else
#define ADF2DMS_ARCHITECTURE "x86"
#endif

#if defined(ADF2DMS_BUILD_OPT_NATIVE)
#define ADF2DMS_OPTIMIZATION "native"
#elif defined(ADF2DMS_BUILD_OPT_SSE2)
#define ADF2DMS_OPTIMIZATION "sse2"
#elif defined(ADF2DMS_BUILD_OPT_SSE42)
#define ADF2DMS_OPTIMIZATION "sse42"
#elif defined(ADF2DMS_BUILD_OPT_AVX2)
#define ADF2DMS_OPTIMIZATION "avx2"
#elif defined(ADF2DMS_BUILD_OPT_O0)
#define ADF2DMS_OPTIMIZATION "O0"
#elif defined(ADF2DMS_BUILD_OPT_O1)
#define ADF2DMS_OPTIMIZATION "O1"
#elif defined(ADF2DMS_BUILD_OPT_O2)
#define ADF2DMS_OPTIMIZATION "O2"
#else
#define ADF2DMS_OPTIMIZATION "unspecified"
#endif

#if defined(ADF2DMS_BUILD_ABI_MSVC)
#define ADF2DMS_ABI_NAME "MSVC"
#elif defined(ADF2DMS_BUILD_ABI_MINGW)
#define ADF2DMS_ABI_NAME "MinGW"
#elif defined(ADF2DMS_BUILD_ABI_TCC)
#define ADF2DMS_ABI_NAME "TCC"
#else
#define ADF2DMS_ABI_NAME "unknown"
#endif

#if defined(ADF2DMS_BUILD_CRT_STATIC)
#define ADF2DMS_CRT_NAME "static"
#elif defined(ADF2DMS_BUILD_CRT_DYNAMIC)
#define ADF2DMS_CRT_NAME "dynamic"
#elif defined(ADF2DMS_BUILD_CRT_UCRT)
#define ADF2DMS_CRT_NAME "UCRT dynamic"
#elif defined(ADF2DMS_BUILD_CRT_MSVCRT)
#define ADF2DMS_CRT_NAME "MSVCRT dynamic"
#elif defined(ADF2DMS_BUILD_CRT_TCC)
#define ADF2DMS_CRT_NAME "TCC"
#else
#define ADF2DMS_CRT_NAME "unknown"
#endif

#if defined(__TINYC__)
#define ADF2DMS_BUILD_CONFIGURATION \
    ADF2DMS_COMPILER_NAME "; " ADF2DMS_ARCHITECTURE
#else
#define ADF2DMS_BUILD_CONFIGURATION                                           \
    ADF2DMS_COMPILER_NAME "; " ADF2DMS_ARCHITECTURE "; " ADF2DMS_OPTIMIZATION \
                          "; " ADF2DMS_ABI_NAME "; " ADF2DMS_CRT_NAME
#endif
#endif /* _WIN32 */

#define ADF2DMS_TRACK_LENGTH 11264u
#define ADF2DMS_CYLINDER_LENGTH ADF2DMS_TRACK_LENGTH
#define ADF2DMS_FILE_HEADER_LENGTH 56u

typedef enum Adf2dmsMode
{
    ADF2DMS_MODE_NOCOMP = 0,
    ADF2DMS_MODE_SIMPLE = 1,
    ADF2DMS_MODE_QUICK = 2,
    ADF2DMS_MODE_MEDIUM = 3,
    ADF2DMS_MODE_DEEP = 4,
    ADF2DMS_MODE_HEAVY1 = 5,
    ADF2DMS_MODE_HEAVY2 = 6
} Adf2dmsMode;

typedef struct Adf2dmsOptions
{
    const char* input_path;
    const char* output_path;
    const char* fileid_path;
    const char* banner_path;
    bool benchmark;
    bool dry_run;
    bool nozero;
    bool verbose;
    Adf2dmsMode mode;
} Adf2dmsOptions;

#endif
