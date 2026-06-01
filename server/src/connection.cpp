#include "../include/connection.h"

#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <system_error>
#include <unistd.h>

Connection::Connection(int port, int queue_len)
    :
    sock(socket(AF_INET, SOCK_STREAM, 0)),
    self_addr(new sockaddr_in),
    foreign_addr(new sockaddr_in),
    queue_length(queue_len)
{
    // SOCK_STREAM => TCP на транспортном уровне (требование ТЗ).
    int reuse = 1;
    if (sock == -1) {
        throw std::system_error(errno, std::generic_category(), "Socket creation failed");
    }

    // SO_REUSEADDR позволяет быстро перезапускать сервер после остановки.
    int rc = setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(int));
    if (rc == -1) {
        throw std::system_error(errno, std::generic_category(), "Set socket options failed");
    }

    std::memset(self_addr.get(), 0, sizeof(sockaddr_in));
    self_addr->sin_family = AF_INET;
    // Слушаем на всех интерфейсах машины.
    self_addr->sin_addr.s_addr = htonl(0x7f000001); // 127.0.0.1
    self_addr->sin_port = htons(port);
    if (bind(sock, reinterpret_cast<const sockaddr*>(self_addr.get()), sizeof(sockaddr_in)) == -1) {
        throw std::system_error(errno, std::generic_category(), "Bind failed");
    }

    // Перевод сокета в режим прослушивания.
    if (listen(sock, queue_length) == -1) {
        throw std::system_error(errno, std::generic_category(), "Listen failed");
    }
}

Connection::~Connection() {
    close(sock);
}

int Connection::accept_client() const {
    socklen_t socklen = sizeof(sockaddr_in);
    // Блокирующее ожидание нового клиента.
    int work_sock = accept(sock, reinterpret_cast<sockaddr*>(foreign_addr.get()), &socklen);
    if (work_sock == -1 && errno != EINTR) {
        throw std::system_error(errno, std::generic_category(), "Accept failed");
    }
    return work_sock;
}
