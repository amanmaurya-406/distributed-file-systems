#ifndef LOGGER_H
#define LOGGER_H

#include <stdio.h>

#define COLOR_DEBUG "\033[38;5;250m"
#define COLOR_INFO  "\033[38;5;083m"
#define COLOR_WARN  "\033[38;5;214m"
#define COLOR_ERROR "\033[38;5;196m"

#define COLOR_RESET "\033[0m"


#define LOG_DEBUG(fp, ...) logger(fp, COLOR_DEBUG"[DEBUG]"COLOR_RESET, __VA_ARGS__)
#define LOG_INFO(fp, ...)  logger(fp, COLOR_INFO"[INFO]"COLOR_RESET, __VA_ARGS__)
#define LOG_WARN(fp, ...)  logger(fp, COLOR_WARN"[WARN]"COLOR_RESET, __VA_ARGS__)
#define LOG_ERROR(fp, ...) logger(fp, COLOR_ERROR"[ERROR]"COLOR_RESET, __VA_ARGS__)

void logger(FILE* fp, char* type, char* format, ...);

#endif
