#ifndef CACHE_H
#define CACHE_H

#include "http.h"

#include <stdbool.h>
#include <stddef.h>
#include <sys/types.h>

enum CacheState {
    CACHE_LOADING,
    CACHE_READY,
    CACHE_FAILED
};

struct CacheEntry {
    struct HttpTarget target;
    char *data;
    size_t size;
    enum CacheState state;
    size_t users;
    struct CacheEntry *next;
};

int cache_init(void);
struct CacheEntry *cache_acquire(struct HttpTarget *target, bool *created);
bool cache_append(struct CacheEntry *entry, char *part, size_t length);
void cache_finish(struct CacheEntry *entry, bool success);
ssize_t cache_read(struct CacheEntry *entry, size_t offset, char *out, size_t capacity);
void cache_release(struct CacheEntry *entry);

#endif
