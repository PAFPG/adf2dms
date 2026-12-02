#include "cli.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#if defined(_WIN32)
#include <windows.h>
#ifndef ENABLE_VIRTUAL_TERMINAL_PROCESSING
#define ENABLE_VIRTUAL_TERMINAL_PROCESSING 0x0004
#endif
#endif

#define ADF2DMS_ANSI_BRIGHT_BLUE "\x1b[94m"
#define ADF2DMS_ANSI_YELLOW "\x1b[33m"
#define ADF2DMS_ANSI_GREEN "\x1b[32m"
#define ADF2DMS_ANSI_RESET "\x1b[0m"

static int adf2dms_usage_color_enabled(void) {
#if defined(_WIN32)
    DWORD mode;
    HANDLE output_handle = GetStdHandle(STD_OUTPUT_HANDLE);

    if (output_handle == INVALID_HANDLE_VALUE
        || !GetConsoleMode(output_handle, &mode)) {
        return 0;
    }

    return SetConsoleMode(output_handle,
                          mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING)
           != 0;
#else
    return 0;
#endif
}

static const char* adf2dms_usage_color(int enabled, const char* color) {
    return enabled ? color : "";
}

static void set_error_message(char* error,
                              size_t error_size,
                              const char* format,
                              ...) {
    va_list args;

    if (error == NULL || error_size == 0u) {
        return;
    }

    va_start(args, format);
    (void)vsnprintf(error, error_size, format, args);
    va_end(args);
}

static bool parse_mode_value(const char* value, Adf2dmsMode* mode) {
    if (strcmp(value, "nocomp") == 0) {
        *mode = ADF2DMS_MODE_NOCOMP;
        return true;
    }

    if (strcmp(value, "simple") == 0) {
        *mode = ADF2DMS_MODE_SIMPLE;
        return true;
    }

    if (strcmp(value, "quick") == 0) {
        *mode = ADF2DMS_MODE_QUICK;
        return true;
    }

    if (strcmp(value, "medium") == 0) {
        *mode = ADF2DMS_MODE_MEDIUM;
        return true;
    }

    if (strcmp(value, "deep") == 0) {
        *mode = ADF2DMS_MODE_DEEP;
        return true;
    }

    if (strcmp(value, "heavy1") == 0) {
        *mode = ADF2DMS_MODE_HEAVY1;
        return true;
    }

    if (strcmp(value, "heavy2") == 0) {
        *mode = ADF2DMS_MODE_HEAVY2;
        return true;
    }

    return false;
}

static const char* mode_description(Adf2dmsMode mode) {
    switch (mode) {
        case ADF2DMS_MODE_NOCOMP:
            return "No compression";
        case ADF2DMS_MODE_SIMPLE:
            return "Simple RLE compression";
        case ADF2DMS_MODE_QUICK:
            return "RLE + LZ with 256-byte dictionary";
        case ADF2DMS_MODE_MEDIUM:
            return "RLE + LZ (table-coded) with 16 KB dictionary";
        case ADF2DMS_MODE_DEEP:
            return "RLE + dynamic Huffman + LZ with 32 KB dictionary";
        case ADF2DMS_MODE_HEAVY1:
            return "Lempel-Ziv-Huffman with 4 KB dictionary";
        case ADF2DMS_MODE_HEAVY2:
            return "Lempel-Ziv-Huffman with 8 KB dictionary (default)";
    }

    return "Unknown mode";
}

void print_usage(const char* program_name) {
    int color_enabled = adf2dms_usage_color_enabled();

    printf("%s", adf2dms_usage_color(color_enabled, ADF2DMS_ANSI_BRIGHT_BLUE));
    printf(
        " ___  _   ___ ___  ___\n"
        "| _ \\/_\\ | __| _ \\/ __|\n"
        "|  _/ _ \\| _||  _/ (_ |\n"
        "|_|/_/ \\_\\_| |_|  \\___|.pl proudly presents\n\n");
    printf("%s", adf2dms_usage_color(color_enabled, ADF2DMS_ANSI_RESET));

    printf("%sadf2dms v" ADF2DMS_VERSION_STRING " build " ADF2DMS_BUILD_STRING " (" ADF2DMS_RELEASE_DATE_STRING
           "), " ADF2DMS_BUILD_FLAVOR
           " compilation [" ADF2DMS_BUILD_CONFIGURATION "], MIT License%s\n",
           adf2dms_usage_color(color_enabled, ADF2DMS_ANSI_YELLOW),
           adf2dms_usage_color(color_enabled, ADF2DMS_ANSI_RESET));
    printf(
        "Vibe-coded by ZeeWolf (zeewolf16@gmail.com) of Polish Amiga Floppy "
        "Preservation Group\n\n");
    printf("%sCreate DMS archives from Amiga ADF disk images.%s\n",
           adf2dms_usage_color(color_enabled, ADF2DMS_ANSI_GREEN),
           adf2dms_usage_color(color_enabled, ADF2DMS_ANSI_RESET));
    printf("\n");
    printf("Usage:\n");
    printf(
        "  %s [--mode "
        "nocomp|simple|quick|medium|deep|heavy1|heavy2] "
        "[--fileid file_id.diz] [--banner banner.txt] [--bam] [--verbose] "
        "<input.adf> [<output.dms>]\n",
        program_name);
    printf(
        "  %s --benchmark [--fileid file_id.diz] [--banner banner.txt] [--bam] "
        "[--verbose] <input.adf>\n",
        program_name);
    printf("\n");
    printf("Compression modes:\n\n");
    printf("  --mode nocomp   %s\n", mode_description(ADF2DMS_MODE_NOCOMP));
    printf("  --mode simple   %s\n", mode_description(ADF2DMS_MODE_SIMPLE));
    printf("  --mode quick    %s\n", mode_description(ADF2DMS_MODE_QUICK));
    printf("  --mode medium   %s\n", mode_description(ADF2DMS_MODE_MEDIUM));
    printf("  --mode deep     %s\n", mode_description(ADF2DMS_MODE_DEEP));
    printf("  --mode heavy1   %s\n", mode_description(ADF2DMS_MODE_HEAVY1));
    printf("  --mode heavy2   %s\n", mode_description(ADF2DMS_MODE_HEAVY2));
    printf("\n");
    printf("Options:\n\n");
    printf(
        "  --benchmark     Benchmark all compression modes without writing\n");
    printf(
        "  --fileid        Attach FILE_ID.DIZ file as a special DMS track\n");
    printf("  --banner        Attach banner file as a special DMS track\n");
    printf(
        "  --bam           Do not archive unused (in BAM) cylinders - use "
        "only when you know what you are doing\n");
    printf("  --verbose       Print compression details for each cylinder\n");
    printf("  --help          Show this help message\n");
    // printf("Note:\n  Compression routines were approximated/guessed to be
    // 100%% compatible with decompression routines of xdms.\n" "  Output files
    // are not 1:1 with original DMS," "but still perfectly handled by xdms and
    // other DMS unpackers.\n");
}

CliParseResult parse_cli_options(int argc,
                                 char** argv,
                                 Adf2dmsOptions* options,
                                 char* error,
                                 size_t error_size) {
    const char* input_path;
    const char* output_path;
    int index;
    bool mode_explicit;

    options->mode = ADF2DMS_MODE_HEAVY2;
    options->input_path = NULL;
    options->output_path = NULL;
    options->fileid_path = NULL;
    options->banner_path = NULL;
    options->benchmark = false;
    options->dry_run = false;
    options->nozero = true;
    options->verbose = false;
    input_path = NULL;
    output_path = NULL;
    mode_explicit = false;

    if (argc <= 1) {
        return CLI_PARSE_HELP;
    }

    for (index = 1; index < argc; ++index) {
        const char* argument;

        argument = argv[index];
        if (strcmp(argument, "--help") == 0) {
            return CLI_PARSE_HELP;
        }

        if (strcmp(argument, "--bam") == 0) {
            options->nozero = false;
            continue;
        }

        if (strcmp(argument, "--benchmark") == 0) {
            options->benchmark = true;
            continue;
        }

        if (strcmp(argument, "--verbose") == 0) {
            options->verbose = true;
            continue;
        }

        if (strcmp(argument, "--fileid") == 0) {
            if (index + 1 >= argc) {
                set_error_message(error, error_size, "Missing value after %s",
                                  argument);
                return CLI_PARSE_ERROR;
            }

            ++index;
            options->fileid_path = argv[index];
            continue;
        }

        if (strncmp(argument, "--fileid=", 9u) == 0) {
            options->fileid_path = argument + 9;
            if (options->fileid_path[0] == '\0') {
                set_error_message(error, error_size,
                                  "Missing value after --fileid=");
                return CLI_PARSE_ERROR;
            }
            continue;
        }

        if (strcmp(argument, "--banner") == 0) {
            if (index + 1 >= argc) {
                set_error_message(error, error_size, "Missing value after %s",
                                  argument);
                return CLI_PARSE_ERROR;
            }

            ++index;
            options->banner_path = argv[index];
            continue;
        }

        if (strncmp(argument, "--banner=", 9u) == 0) {
            options->banner_path = argument + 9;
            if (options->banner_path[0] == '\0') {
                set_error_message(error, error_size,
                                  "Missing value after --banner=");
                return CLI_PARSE_ERROR;
            }
            continue;
        }

        if (strcmp(argument, "--mode") == 0) {
            if (index + 1 >= argc) {
                set_error_message(error, error_size,
                                  "Missing value after --mode");
                return CLI_PARSE_ERROR;
            }

            ++index;
            mode_explicit = true;
            if (!parse_mode_value(argv[index], &options->mode)) {
                set_error_message(error, error_size, "Unsupported mode: %s",
                                  argv[index]);
                return CLI_PARSE_ERROR;
            }
            continue;
        }

        if (strncmp(argument, "--mode=", 7u) == 0) {
            mode_explicit = true;
            if (!parse_mode_value(argument + 7, &options->mode)) {
                set_error_message(error, error_size, "Unsupported mode: %s",
                                  argument + 7);
                return CLI_PARSE_ERROR;
            }
            continue;
        }

        if (argument[0] == '-') {
            set_error_message(error, error_size, "Unsupported option: %s",
                              argument);
            return CLI_PARSE_ERROR;
        }

        if (input_path == NULL) {
            input_path = argument;
        } else if (output_path == NULL) {
            output_path = argument;
        } else {
            set_error_message(error, error_size,
                              "Unexpected extra positional argument: %s",
                              argument);
            return CLI_PARSE_ERROR;
        }
    }

    if (input_path == NULL) {
        set_error_message(error, error_size, "Expected <input.adf>");
        return CLI_PARSE_ERROR;
    }

    if (options->benchmark && mode_explicit) {
        set_error_message(error, error_size,
                          "--benchmark cannot be combined with --mode");
        return CLI_PARSE_ERROR;
    }

    if (options->benchmark && output_path != NULL) {
        set_error_message(error, error_size,
                          "--benchmark expects only <input.adf>");
        return CLI_PARSE_ERROR;
    }

    options->input_path = input_path;
    options->output_path = output_path;
    return CLI_PARSE_OK;
}
