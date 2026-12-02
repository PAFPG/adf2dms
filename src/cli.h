#ifndef ADF2DMS_CLI_H
#define ADF2DMS_CLI_H

#include <stddef.h>

#include "adf2dms.h"

typedef enum CliParseResult
{
    CLI_PARSE_OK,
    CLI_PARSE_HELP,
    CLI_PARSE_ERROR
} CliParseResult;

CliParseResult parse_cli_options(int argc,
                                 char** argv,
                                 Adf2dmsOptions* options,
                                 char* error,
                                 size_t error_size);
void print_usage(const char* program_name);

#endif
