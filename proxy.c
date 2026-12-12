#include "http.h"
#include "statuscode.h"

#include <arpa/inet.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define LISTEN_BACKLOG 16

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

    char body_reply[sizeof(target.host) + sizeof(target.path) + 32];
    int length = snprintf(body_reply, sizeof(body_reply), "host=%s\nport=%d\npath=%s\n",
                          target.host, target.port, target.path);

    if (length > 0) {
        send_reply(fd, STATUS_OK, "OK", body_reply);
    }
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

int main(void){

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
        serve_request(client);
        close(client);
    }
}
