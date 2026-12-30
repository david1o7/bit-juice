#include "../Header_files/file_cache.h"

#include <stdlib.h>
#include <string.h>
#include <stdio.h>

void cache_init(file_cache_t *c) {
    memset(c, 0, sizeof(*c));
}

void cache_free(file_cache_t *c) {
    for (int i = 0; i < c->count; i++) {
        free(c->entries[i].path);
        free(c->entries[i].body);
        free(c->entries[i].content_type);
    }
    c->count = 0;
    c->total_bytes = 0;
}

const cache_entry_t *cache_get(file_cache_t *c, const char *path) {
    for (int i = 0; i < c->count; i++) {
        if (strcmp(c->entries[i].path, path) == 0) {
            return &c->entries[i];
        }
    }
    return NULL;
}

int cache_put(file_cache_t *c, const char *path,
              const char *body, size_t body_len,
              const char *content_type) {
    if (cache_get(c, path) != NULL) {
        return 0; 
    }
    if (c->count >= CACHE_MAX_ENTRIES) {
        return -1;
    }
    if (c->total_bytes + body_len > CACHE_MAX_TOTAL_BYTES) {
        return -1;
    }

    cache_entry_t *e = &c->entries[c->count];
    e->path = strdup(path);
    e->body = malloc(body_len ? body_len : 1);
    e->content_type = strdup(content_type ? content_type : "application/octet-stream");
    if (!e->path || !e->body || !e->content_type) {
        free(e->path);
        free(e->body);
        free(e->content_type);
        memset(e, 0, sizeof(*e));
        return -1;
    }
    if (body_len > 0) {
        memcpy(e->body, body, body_len);
    }
    e->body_len = body_len;

    c->count++;
    c->total_bytes += body_len;
    return 0;
}