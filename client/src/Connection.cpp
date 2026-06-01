#include "../include/Connection.h"

#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <stdexcept>
#include <system_error>
#include <unistd.h>

Connection::Connection(std::string host, int port)
    : sock(socket(AF_INET, SOCK_STREAM, 0)),
      self_addr(new sockaddr_in),
      serv_addr(new sockaddr_in) {
    // SOCK_STREAM => TCP на транспортном уровне.
    if (sock == -1) {
        throw std::system_error(errno, std::generic_category(), "Socket creation failed");
    }

    std::memset(self_addr.get(), 0, sizeof(sockaddr_in));
    self_addr->sin_family = AF_INET;
    // Клиентский адрес выбирается локальной ОС автоматически.
    self_addr->sin_addr.s_addr = INADDR_ANY;
    self_addr->sin_port = htons(0);

    std::memset(serv_addr.get(), 0, sizeof(sockaddr_in));
    serv_addr->sin_family = AF_INET;
    if (inet_pton(AF_INET, host.c_str(), &serv_addr->sin_addr) != 1) {
        throw std::runtime_error("Invalid host address");
    }
    serv_addr->sin_port = htons(port);
}

int Connection::run() {
    // bind() на порту 0 разрешает ОС выбрать временный локальный порт.
    int rc = bind(sock, reinterpret_cast<sockaddr*>(self_addr.get()), sizeof(sockaddr_in));
    if (rc == -1) {
        throw std::system_error(errno, std::generic_category(), "Bind failed");
    }

    // Установление TCP-соединения с сервером.
    rc = connect(sock, reinterpret_cast<sockaddr*>(serv_addr.get()), sizeof(sockaddr_in));
    if (rc == -1) {
        throw std::system_error(errno, std::generic_category(), "Connect failed");
    }

    return sock;
}
