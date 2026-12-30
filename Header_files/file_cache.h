#ifndef FILE_CACHE_H
#define FILE_CACHE_H

#include <stddef.h>

#define CACHE_MAX_ENTRIES 32
#define CACHE_MAX_TOTAL_BYTES (8 * 1024 * 1024)

typedef struct {
    char  *path;         
    char  *body;          
    size_t body_len;
    char  *content_type;  
} cache_entry_t;

typedef struct {
    cache_entry_t entries[CACHE_MAX_ENTRIES];
    int    count;
    size_t total_bytes;
} file_cache_t;

void cache_init(file_cache_t *c);
void cache_free(file_cache_t *c);


const cache_entry_t *cache_get(file_cache_t *c, const char *path);

int cache_put(file_cache_t *c, const char *path, const char *body, size_t body_len, const char *content_type);

#endif