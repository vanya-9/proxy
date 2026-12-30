#include "http.h"
#include "statuscode.h"
#include "cache.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#include <pthread.h>

#define LISTEN_BACKLOG 16
#define READ_TIMEOUT 5

int PROXY_PORT;

int listen_on(void){
    int fd = socket(AF_INET, SOCK_STREAM, 0); //IPV4, TCP, автоматический выбор протокола TCP.
    if (fd < 0) {
        return -1;
    }
    struct sockaddr_in address = { //Выше определили сокет, а тут порт и адрес, на котором будем слушать сокет
        .sin_family = AF_INET,
        .sin_port = htons(PROXY_PORT),
        .sin_addr.s_addr = htonl(INADDR_LOOPBACK),
    };

    int reuse = 1;
        if (setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse)) < 0 ||
            bind(fd, (struct sockaddr *)&address, sizeof(address)) < 0 ||
            listen(fd, LISTEN_BACKLOG) < 0) {
            int error = errno;
            close(fd);
            errno = error;
            return -1;
        }
    return fd;
}

bool send_all(int fd, const char *data, size_t length){
    size_t sent = 0;
    while (sent < length) {
        ssize_t count = send(fd, data + sent, length - sent, MSG_NOSIGNAL);
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count <= 0) {
            return false;
        }
        sent += count;
    }
    return true;
}

void send_reply(int fd, int status, const char *reason, const char *body){
    char head[160];
    size_t body_length = strlen(body);
    int length = snprintf(head, sizeof(head),
                          "HTTP/1.0 %d %s\r\nContent-Type: text/plain\r\n"
                          "Content-Length: %zu\r\nConnection: close\r\n\r\n",
                          status, reason, body_length);
    if (length > 0 && (size_t)length < sizeof(head)) {
        if (!send_all(fd, head, length)) {
            return;
        }
        send_all(fd, body, body_length);
    }

}

bool start_thread(void *(*routine)(void *), void *argument){
    pthread_t thread;
    if (pthread_create(&thread, NULL, routine, argument) != 0) {
        return false;
    }

    pthread_detach(thread);
    return true;
}

int connect_origin(struct HttpTarget *target){
    char port[6];
    snprintf(port, sizeof(port), "%d", target->port);

    struct addrinfo hints = {
        .ai_family = AF_INET,
        .ai_socktype = SOCK_STREAM,
    };

    struct addrinfo *addresses;
    if (getaddrinfo(target->host, port, &hints, &addresses) != 0) {
        return -1;
    }

    int fd = -1;
    for (struct addrinfo *addr = addresses; addr != NULL; addr = addr->ai_next) {
        fd = socket(addr->ai_family, addr->ai_socktype, addr->ai_protocol);
        if (fd < 0) {
            continue;
        }

        if (connect(fd, addr->ai_addr, addr->ai_addrlen) == 0) {
            break;
        }

        close(fd);
        fd = -1;
    }

    freeaddrinfo(addresses);
    return fd;
}

bool download_response(struct CacheEntry *entry){
    struct HttpTarget *target = &entry->target;
    int origin = connect_origin(target);
    if (origin < 0) {
        return false;
    }

    struct timeval timeout = {.tv_sec = READ_TIMEOUT};
    if (setsockopt(origin, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) < 0) {
        close(origin);
        return false;
    }

    char request[HTTP_HEAD_LIMIT + HOST_LIMIT + 64];
    int length = snprintf(request, sizeof(request),
                          "GET %s HTTP/1.0\r\n"
                          "Host: %s:%d\r\n"
                          "Connection: close\r\n\r\n",
                          target->path, target->host, target->port);

    if (length <= 0 || !send_all(origin, request, length)) {
        close(origin);
        return false;
    }

    char buffer[4096];
    ssize_t count;

    while ((count = recv(origin, buffer, sizeof(buffer), 0)) > 0) {
        if (!cache_append(entry, buffer, count)) {
            break;
        }
    }

    close(origin);
    return count == 0 && http_response_complete(entry->data, entry->size);
}

void *load_response(void *argument){
    struct CacheEntry *entry = argument;
    bool success = download_response(entry);

    cache_finish(entry, success);
    cache_release(entry);
    return NULL;
}

void forward_request(int client, struct HttpTarget *target){
    bool created_now;
    struct CacheEntry *entry = cache_acquire(target, &created_now);
    if (entry == NULL) {
        send_reply(client, SERVICE_UNAVAILABLE, "Service Unavailable",
                   "Could not allocate cache entry\n");
        return;
    }

    if (created_now) {
        bool started = start_thread(load_response, entry);

        if (!started) {
            cache_finish(entry, false);
            cache_release(entry);
        }
    }

    char buffer[4096];
    size_t sent = 0;
    ssize_t count;

    while ((count = cache_read(entry, sent, buffer, sizeof(buffer))) > 0) {
        if (!send_all(client, buffer, count)) {
            break;
        }
        sent += count;
    }

    if (count < 0 && sent == 0) {
        send_reply(client, BAD_GATEWAY, "Bad Gateway", "Could not load origin response\n");
    }

    cache_release(entry);
}
void send_parsed_reply(int fd, char *head){
    struct HttpTarget target;
    int status = http_parse_request(head, &target);
    if (status == NOT_IMPLEMENTED) {
        send_reply(fd, NOT_IMPLEMENTED, "Not Implemented", "accepts GET\n");
        return;
    }
    if (status != 0) {
        send_reply(fd, BAD_REQUEST, "Bad Request", "Expected GET http://host[:port]/path HTTP/1.0\n");
        return;
    }

    forward_request(fd, &target);
}

void serve_request(int fd){
    char head[HTTP_HEAD_LIMIT + 1];
    ssize_t received = http_read_head(fd, head, sizeof(head));
    if (received <= 0) {
        if (received < 0 && errno == EMSGSIZE) {
            send_reply(fd, REQUEST_HEADER_LARGE, "Request Header Fields Too Large", "Headers exceed 16 KiB\n");
        } else if (received < 0) {
            send_reply(fd, BAD_REQUEST, "Bad Request", "Could not read complete headers\n");
        }
        return;
    }
    send_parsed_reply(fd, head);
}

void *handle_client(void *argument){
    int client = *(int *)argument;
    free(argument);

    serve_request(client);
    close(client);
    return NULL;
}

int main(){

    if (cache_init() != 0) {
        fprintf(stderr, "Could not initialize cache\n");
        return EXIT_FAILURE;
    }

    printf("Enter port\n");

    if (scanf("%d", &PROXY_PORT) != 1){
        return EXIT_FAILURE;
    }

    if (PROXY_PORT < 1 || PROXY_PORT > 65535){
            fprintf(stderr, "Invalid port number\n");
            return EXIT_FAILURE;
        }

    int listener = listen_on();
    if (listener < 0) {
        fprintf(stderr, "Cannot listen on 127.0.0.1:%d\n", PROXY_PORT);
        return EXIT_FAILURE;
    }
    fprintf(stderr, "Proxy listening on 127.0.0.1:%d\n", PROXY_PORT);

    while(1) {
        int client = accept(listener, NULL, NULL);
        if (client < 0) {
            if (errno == EINTR) {
                continue;
            }
            perror("accept");
            close(listener);
            return EXIT_FAILURE;
        }

        int *argument = malloc(sizeof(*argument));
        if (argument == NULL) {
            close(client);
            continue;
        }

        *argument = client;
        if (!start_thread(handle_client, argument)) {
            free(argument);
            close(client);
        }
    }
}


