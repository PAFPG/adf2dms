#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <windows.h>
#else
#include <time.h>
#endif

#include "cli.h"
#include "encoder.h"

#if defined(_WIN32)
typedef struct BenchmarkTimer
{
    LARGE_INTEGER start;
} BenchmarkTimer;

static double benchmark_timer_frequency(void) {
    static LARGE_INTEGER frequency;

    if (frequency.QuadPart == 0) {
        (void)QueryPerformanceFrequency(&frequency);
    }

    return (double)frequency.QuadPart;
}

static void benchmark_timer_start(BenchmarkTimer* timer) {
    (void)QueryPerformanceCounter(&timer->start);
}

static double benchmark_timer_elapsed_milliseconds(
    const BenchmarkTimer* timer) {
    LARGE_INTEGER end_time;

    (void)QueryPerformanceCounter(&end_time);
    return ((double)(end_time.QuadPart - timer->start.QuadPart) * 1000.0)
           / benchmark_timer_frequency();
}
#else
typedef struct BenchmarkTimer
{
    clock_t start;
} BenchmarkTimer;

static void benchmark_timer_start(BenchmarkTimer* timer) {
    timer->start = clock();
}

static double benchmark_timer_elapsed_milliseconds(
    const BenchmarkTimer* timer) {
    clock_t end_time;

    end_time = clock();
    if (end_time < timer->start) {
        return 0.0;
    }

    return ((double)(end_time - timer->start) * 1000.0)
           / (double)CLOCKS_PER_SEC;
}
#endif

static long calculate_gain_percent(size_t input_size, size_t output_size) {
    long long delta;
    long long numerator;

    if (input_size == 0u) {
        return 0;
    }

    delta = (long long)input_size - (long long)output_size;
    if (delta >= 0) {
        numerator = delta * 100ll + (long long)(input_size / 2u);
    } else {
        numerator = delta * 100ll - (long long)(input_size / 2u);
    }

    return (long)(numerator / (long long)input_size);
}

static const char* mode_name(Adf2dmsMode mode) {
    switch (mode) {
        case ADF2DMS_MODE_NOCOMP:
            return "nocomp";
        case ADF2DMS_MODE_SIMPLE:
            return "simple";
        case ADF2DMS_MODE_QUICK:
            return "quick";
        case ADF2DMS_MODE_MEDIUM:
            return "medium";
        case ADF2DMS_MODE_DEEP:
            return "deep";
        case ADF2DMS_MODE_HEAVY1:
            return "heavy1";
        case ADF2DMS_MODE_HEAVY2:
            return "heavy2";
    }

    return "unknown";
}

static void print_table_border(void) {
    printf("+---------+--------------+--------+-----------+\n");
}

static char* derive_output_path(const char* input_path) {
    const char* filename_start;
    const char* last_dot;
    const char* scan;
    size_t base_length;
    char* output_path;

    filename_start = input_path;
    last_dot = NULL;
    for (scan = input_path; *scan != '\0'; ++scan) {
        if (*scan == '/' || *scan == '\\') {
            filename_start = scan + 1;
            last_dot = NULL;
        } else if (*scan == '.') {
            last_dot = scan;
        }
    }

    base_length = strlen(input_path);
    if (last_dot != NULL && last_dot > filename_start) {
        base_length = (size_t)(last_dot - input_path);
    }

    output_path = (char*)malloc(base_length + 5u);
    if (output_path == NULL) {
        return NULL;
    }

    (void)memcpy(output_path, input_path, base_length);
    (void)memcpy(output_path + base_length, ".dms", 5u);
    return output_path;
}

static int run_benchmark(const Adf2dmsOptions* base_options) {
    static const Adf2dmsMode benchmark_modes[]
        = {ADF2DMS_MODE_NOCOMP, ADF2DMS_MODE_SIMPLE, ADF2DMS_MODE_QUICK,
           ADF2DMS_MODE_MEDIUM, ADF2DMS_MODE_DEEP,   ADF2DMS_MODE_HEAVY1,
           ADF2DMS_MODE_HEAVY2};
    Adf2dmsOptions benchmark_options;
    Adf2dmsEncodeResult result;
    char error[256];
    long gain_percent;
    size_t index;

    printf("Benchmarking %s without writing output\n",
           base_options->input_path);
    print_table_border();
    printf("| %-7s | %12s | %6s | %9s |\n", "Mode", "Size (bytes)", "Gain",
           "Time (ms)");
    print_table_border();

    for (index = 0u;
         index < sizeof(benchmark_modes) / sizeof(benchmark_modes[0]);
         ++index) {
        BenchmarkTimer timer;
        double elapsed_ms;

        benchmark_options = *base_options;
        benchmark_options.mode = benchmark_modes[index];
        benchmark_options.dry_run = true;

        benchmark_timer_start(&timer);
        if (!adf2dms_encode(&benchmark_options, &result, error,
                            sizeof(error))) {
            fprintf(stderr, "Error: %s\n", error);
            return 1;
        }

        elapsed_ms = benchmark_timer_elapsed_milliseconds(&timer);
        gain_percent
            = calculate_gain_percent(result.input_size, result.output_size);
        printf("| %-7s | %12zu | %+5ld%% | %9.2f |\n",
               mode_name(benchmark_modes[index]), result.output_size,
               gain_percent, elapsed_ms);
    }

    print_table_border();

    return 0;
}

int main(int argc, char** argv) {
    Adf2dmsOptions options;
    Adf2dmsEncodeResult result;
    CliParseResult parse_result;
    char error[256];
    char* derived_output_path;
    long gain_percent;

    derived_output_path = NULL;

    parse_result
        = parse_cli_options(argc, argv, &options, error, sizeof(error));
    if (parse_result == CLI_PARSE_HELP) {
        print_usage(argv[0]);
        return 0;
    }

    if (parse_result == CLI_PARSE_ERROR) {
        fprintf(stderr, "Error: %s\n\n", error);
        print_usage(argv[0]);
        return 1;
    }

    if (!options.benchmark && options.output_path == NULL) {
        derived_output_path = derive_output_path(options.input_path);
        if (derived_output_path == NULL) {
            fprintf(stderr, "Error: Unable to allocate output path\n");
            adf2dms_cleanup_runtime();
            return 1;
        }

        options.output_path = derived_output_path;
    }

    if (options.benchmark) {
        int exit_code;

        exit_code = run_benchmark(&options);
        adf2dms_cleanup_runtime();
        free(derived_output_path);
        return exit_code;
    }

    if (!adf2dms_encode(&options, &result, error, sizeof(error))) {
        fprintf(stderr, "Error: %s\n", error);
        adf2dms_cleanup_runtime();
        free(derived_output_path);
        return 1;
    }

    gain_percent
        = calculate_gain_percent(result.input_size, result.output_size);
    printf("Compressed %zu bytes to %zu bytes (%ld%% gain)\n",
           result.input_size, result.output_size, gain_percent);
    printf("Saved to %s\n", options.output_path);
    adf2dms_cleanup_runtime();
    free(derived_output_path);
    return 0;
}
