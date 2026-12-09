#include "http.h"

#include <errno.h>
#include <string.h>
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
