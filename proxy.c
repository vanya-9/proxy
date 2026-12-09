#include "http.h"

#include <arpa/inet.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define PROXY_PORT 80
#define LISTEN_BACKLOG 16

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


void serve_request(int fd){
    char head[HTTP_HEAD_LIMIT + 1];
    ssize_t received = http_read_head(fd, head, sizeof(head));
    if (received <= 0) {
        if (received < 0 && errno == EMSGSIZE) {
            send_reply(fd, 431, "Request Header Fields Too Large", "Headers exceed 16 KiB\n");
        } else if (received < 0) {
            send_reply(fd, 400, "Bad Request", "Could not read complete headers\n");
        }
        return;
    }
    send_reply(fd, 200, "OK", "Headers received\n");


}

int main(void){
    int listener = listen_on();
    if (listener < 0) {
        fprintf(stderr, "Cannot listen on 127.0.0.1:%d: %s\n", PROXY_PORT, strerror(errno));
        return EXIT_FAILURE;
    }
    fprintf(stderr, "Proxy stage 1 listening on 127.0.0.1:%d\n", PROXY_PORT);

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
        serve_request(client);
        close(client);
    }
}
