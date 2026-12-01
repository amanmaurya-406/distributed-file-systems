#include <stdarg.h>
#include <stdio.h>

#include "logger.h"

void logger(FILE* fp, char* type, char* format, ...)
{
    va_list args;
    va_start(args, format);

    fprintf(fp, "%s ", type);
    vfprintf(fp, format, args);
    fprintf(fp, "\n");

    va_end(args);
}
