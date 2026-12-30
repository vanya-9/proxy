#include "cache.h"

#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

struct CacheEntry *cache_head;
pthread_mutex_t cache_lock;
pthread_cond_t cache_changed;

int cache_init(void){
    int result = pthread_mutex_init(&cache_lock, NULL);
    if (result != 0) {
        return result;
    }

    result = pthread_cond_init(&cache_changed, NULL);
    if (result != 0) {
        pthread_mutex_destroy(&cache_lock);
    }

    return result;
}

bool same_target(const struct HttpTarget *a, const struct HttpTarget *b){
    return a->port == b->port &&
           strcmp(a->host, b->host) == 0 &&
           strcmp(a->path, b->path) == 0;
}

struct CacheEntry *cache_acquire(struct HttpTarget *target, bool *created_now){
    *created_now = false;
    pthread_mutex_lock(&cache_lock);

    for (struct CacheEntry *entry = cache_head; entry != NULL; entry = entry->next) {
        if (entry->state != CACHE_FAILED && same_target(&entry->target, target)) {
            entry->users++;
            pthread_mutex_unlock(&cache_lock);
            return entry;
        }
    }

    struct CacheEntry *entry = calloc(1, sizeof(*entry));
    if (entry != NULL) {
        entry->target = *target;
        entry->state = CACHE_LOADING;
        entry->users = 2;
        entry->next = cache_head;
        cache_head = entry;
        *created_now = true;
    }

    pthread_mutex_unlock(&cache_lock);
    return entry;
}

bool cache_append(struct CacheEntry *entry, char *part, size_t length){
    if (length == 0) {
        return true;
    }

    pthread_mutex_lock(&cache_lock);

    if (length > SIZE_MAX - entry->size) {
        pthread_mutex_unlock(&cache_lock);
        return false;
    }

    size_t needed = entry->size + length;
    char *data = realloc(entry->data, needed);
    if (data == NULL) {
        pthread_mutex_unlock(&cache_lock);
        return false;
    }
    entry->data = data;

    memcpy(entry->data + entry->size, part, length);
    entry->size = needed;
    pthread_cond_broadcast(&cache_changed);
    pthread_mutex_unlock(&cache_lock);

    return true;
}

void cache_finish(struct CacheEntry *entry, bool success){
    pthread_mutex_lock(&cache_lock);
    entry->state = success ? CACHE_READY : CACHE_FAILED;
    pthread_cond_broadcast(&cache_changed);
    pthread_mutex_unlock(&cache_lock);
}

ssize_t cache_read(struct CacheEntry *entry, size_t offset, char *out, size_t capacity){
    pthread_mutex_lock(&cache_lock);

    while (offset == entry->size && entry->state == CACHE_LOADING) {
        pthread_cond_wait(&cache_changed, &cache_lock);
    }

    size_t available = entry->size - offset;
    if (available == 0) {
        ssize_t result = entry->state == CACHE_FAILED ? -1 : 0;
        pthread_mutex_unlock(&cache_lock);
        return result;
    }

    if (available > capacity) {
        available = capacity;
    }
    memcpy(out, entry->data + offset, available);
    pthread_mutex_unlock(&cache_lock);

    return available;
}

void cache_release(struct CacheEntry *entry){
    pthread_mutex_lock(&cache_lock);
    entry->users--;
    if (entry->users != 0 || entry->state != CACHE_FAILED) {
        pthread_mutex_unlock(&cache_lock);
        return;
    }

    struct CacheEntry **link = &cache_head;
    while (*link != entry) {
        link = &(*link)->next;
    }
    *link = entry->next;
    pthread_mutex_unlock(&cache_lock);

    free(entry->data);
    free(entry);
}
