#include "http.h"
#include "statuscode.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>


ssize_t http_read_head(int fd, char *buffer, size_t capacity){
    size_t used = 0;

    while (used < capacity - 1) {
        ssize_t count = recv(fd, buffer + used, capacity - 1 - used, 0);

        if (count < 0 && errno == EINTR) {
            continue;
        }

        if (count < 0) { // ошибка при чтении
            return count;
        }

        if (count == 0 && used == 0){ // клиент подключился и ничего не отправил
            return count;
        }

        if (count == 0) { // клиент отправил часть данных, но закрыл соединение
            errno = EPROTO; // Ошибка протокола
            return -1;
        }

        used += count;

        for (size_t i = 0; i + 4 <= used; ++i) {
            if (memcmp(buffer + i, "\r\n\r\n", 4) == 0) {
                size_t head_length = i + 4;

                if (memchr(buffer, '\0', head_length) != NULL) {
                    errno = EPROTO;
                    return -1;
                }

                buffer[head_length] = '\0';
                return head_length;
            }
        }
    }

    errno = EMSGSIZE;
    return -1;
}

int http_port(const char *text, size_t length){
    if (length == 0 || length > 5) {
        return 0;
    }

    int port = 0;
    for (size_t i = 0; i < length; ++i) {
        if (text[i] < '0' || text[i] > '9') {
            return 0;
        }
        port = port * 10 + (text[i] - '0');
    }

    if (port > 65535) {
        return 0;
    }
    return port;
}

//Заполняем HttpTarget
bool parse_target(char *url, struct HttpTarget *target){
    if (strncasecmp(url, "http://", 7) != 0) {
        return false;
    }

    char *host = url + 7;
    size_t host_length = strcspn(host, ":/?");
    if (host_length == 0 || host_length >= sizeof(target->host)) {
        return false;
    }

    char *host_chars = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-.";
    if (strspn(host, host_chars) != host_length) {
        return false;
    }
    memcpy(target->host, host, host_length);
    target->host[host_length] = '\0';

    char *path = host + host_length;
    target->port = 80;
    if (*path == ':') {
        char *port = path + 1;
        size_t port_length = strcspn(port, "/?");
        target->port = http_port(port, port_length);
        if (target->port == 0) {
            return false;
        }
        path = port + port_length;
    }

    size_t path_length = strlen(path);
    size_t prefix = 0;
    if (*path != '/') {
        target->path[0] = '/';
        prefix = 1;
    }

    if (prefix + path_length >= sizeof(target->path)) {
        return false;
    }
    
    for (size_t i = 0; i < path_length; ++i) {
        char ch = path[i];
        if (ch <= ' ' || ch >= 127 || ch == '#' || ch == '\\') {
            return false;
        }
    }

    memcpy(target->path + prefix, path, path_length + 1);
    return true;
}

// парсим "GET http://example.com:8080/index.html HTTP/1.0\r\n"
//                       "Host: example.com:8080\r\n"
//                      "\r\n";
int http_parse_request(char *buffer, struct HttpTarget *target){
    char *end = strstr(buffer, "\r\n");
    if (!end) {
        return BAD_REQUEST;
    }
    *end = '\0';

    char *url = strchr(buffer, ' ');
    if (!url || url == buffer) {
        return BAD_REQUEST;
    }
    *url = '\0';
    url++;

    char *version = strchr(url, ' ');
    if (!version || version == url) {
        return BAD_REQUEST;
    }
    *version = '\0';
    version++;

    if (strcmp(version, "HTTP/1.0") != 0 && strcmp(version, "HTTP/1.1") != 0) {
        return BAD_REQUEST;
    }
    
    if (strcmp(buffer, "GET") != 0) {
        return NOT_IMPLEMENTED;
    }

    if (!parse_target(url, target)) {
        return BAD_REQUEST;
    }
    
    return 0;
}

bool http_response_complete(char *data, size_t size){
    if (size == 0) {
        return false;
    }

    char head[HTTP_HEAD_LIMIT + 1];
    size_t n = size < HTTP_HEAD_LIMIT ? size : HTTP_HEAD_LIMIT;
    memcpy(head, data, n);
    head[n] = '\0';

    char *end = strstr(head, "\r\n\r\n");
    if (end == NULL) {
        return false;
    }

    size_t body_size = size - (end - head) - 4;
    for (char *line = head; line < end; line = strstr(line, "\r\n") + 2) {
        if (strncasecmp(line, "Content-Length:", 15) == 0) {
            char *number = line + 15;
            char *tail;
            unsigned long length = strtoul(number, &tail, 10);
            return tail != number && length == body_size;
        }
    }

    return true;
}
