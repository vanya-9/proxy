#ifndef NEVER_HTTP_H
#define NEVER_HTTP_H

#include <stddef.h>
#include <sys/types.h>

#define HTTP_HEAD_LIMIT (16 * 1024)

ssize_t http_read_head(int fd, char *buffer, size_t capacity);

#endif
