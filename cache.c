#include "cache.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>

struct CacheEntry *cache_head;
pthread_mutex_t cache_lock;

bool same_target(const struct HttpTarget *a, const struct HttpTarget *b){
    return a->port == b->port &&
           strcmp(a->host, b->host) == 0 &&
           strcmp(a->path, b->path) == 0;
}

struct CacheEntry *cache_find(struct HttpTarget *target){
    pthread_mutex_lock(&cache_lock);

    for (struct CacheEntry *entry = cache_head; entry != NULL; entry = entry->next) {
        if (same_target(&entry->target, target)) {
            pthread_mutex_unlock(&cache_lock);
            return entry;
        }
    }

    pthread_mutex_unlock(&cache_lock);
    return NULL;
}

void cache_store(struct CacheEntry *response){
    struct CacheEntry *entry = malloc(sizeof(*entry));
    if (entry == NULL) {
        free(response->data);
        return;
    }

    *entry = *response;
    pthread_mutex_lock(&cache_lock);
    entry->next = cache_head;
    cache_head = entry;
    pthread_mutex_unlock(&cache_lock);
}

bool cache_append(struct CacheEntry *entry, char *part, size_t length){
    if (length > SIZE_MAX - entry->size) {
        return false;
    }

    size_t needed = entry->size + length;
    if (needed > entry->capacity) {
        size_t capacity = needed;

        char *data = realloc(entry->data, capacity);
        if (data == NULL) {
            return false;
        }

        entry->data = data;
        entry->capacity = capacity;
    }

    memcpy(entry->data + entry->size, part, length);
    entry->size = needed;
    return true;
}