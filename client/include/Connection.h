#pragma once
#ifndef CONNECTION_H
#define CONNECTION_H

#include <cstring>
#include <stdexcept>
#include <system_error>
#include <netinet/in.h>
#include <arpa/inet.h> 
#include <sys/socket.h>
#include <iostream>
#include <memory>
#include <fstream>
#include <cstdint>
#include "work.h"


// TCP-клиентское подключение к серверу.
// Класс обеспечивает выполнение требования ТЗ:
// "программа-клиент должна обеспечивать подключение к программе-серверу по TCP".
class Connection {
public:
    // host - IPv4 адрес сервера, port - порт сервера.
    Connection(std::string host, int port);
    // Создает локальный сокет, выполняет bind(0) и connect().
    int run();

private:
    int sock;
    std::unique_ptr<sockaddr_in> self_addr;
    std::unique_ptr<sockaddr_in> serv_addr;
};
#endif
