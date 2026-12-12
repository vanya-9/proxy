#ifndef CACHE_H
#define CACHE_H

#include "http.h"

#include <stdbool.h>

struct CacheEntry {
    struct HttpTarget target;
    char *data;
    size_t size;
    size_t capacity;
    struct CacheEntry *next;
};

struct CacheEntry *cache_find(struct HttpTarget *target);
void cache_store(struct CacheEntry *response);
bool cache_append(struct CacheEntry *entry, char *part, size_t length);
#endif