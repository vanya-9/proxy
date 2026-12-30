#ifndef HTTP_H
#define HTTP_H

#include <stdbool.h>
#include <stddef.h>
#include <sys/types.h>

#define HTTP_HEAD_LIMIT (16 * 1024)
#define HOST_LIMIT 256

struct HttpTarget {
    char host[HOST_LIMIT];
    int port;
    char path[HTTP_HEAD_LIMIT];
};

ssize_t http_read_head(int fd, char *buffer, size_t capacity);
int http_parse_request(char *buffer, struct HttpTarget *target);
bool http_response_complete(char *data, size_t size);

#endif
