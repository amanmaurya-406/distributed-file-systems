#ifndef DARRAY_H
#define DARRAY_H

#include <stdlib.h>

typedef struct {
    int size;
    int capacity;
} Header;

#define INITIAL_CAPACITY 4

#define arr_push(arr, elem)                                                 \
    do {                                                                    \
        if ((arr) == NULL) {                                                \
            Header* header = malloc(sizeof(Header) +                        \
                                    INITIAL_CAPACITY * sizeof(*(arr)));     \
            if (!header) {                                                  \
                perror("malloc");                                           \
                break;                                                      \
            }                                                               \
                                                                            \
            header->size     = 0;                                           \
            header->capacity = INITIAL_CAPACITY;                            \
                                                                            \
            (arr) = (void*)(header + 1);                                    \
        }                                                                   \
                                                                            \
        Header* header = (Header*)(arr) - 1;                                \
                                                                            \
        if (header->size == header->capacity) {                             \
            int new_capacity = header->capacity * 2;                        \
            Header* new_header = realloc((header), sizeof(Header) +         \
                             new_capacity * sizeof(*(arr)));                \
            if (!new_header) {                                              \
                perror("realloc");                                          \
                break;                                                      \
            }                                                               \
                                                                            \
            new_header->capacity = new_capacity;                            \
            header = new_header;                                            \
                                                                            \
            (arr) = (void*)(header + 1);                                    \
        }                                                                   \
                                                                            \
        (arr)[header->size++] = (elem);                                     \
    } while (0)

#define arr_free(arr)                       \
    do {                                    \
        if (arr) {                          \
            free((Header*)(arr) - 1);       \
            (arr) = NULL;                   \
        }                                   \
    } while (0)

#define arr_len(arr) ((arr) ? ((Header*)(arr) - 1)->size : 0)

#endif
