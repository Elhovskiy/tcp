#ifndef CONNECTION_H
#define CONNECTION_H

#include <netinet/in.h>
#include <memory>

static constexpr int default_queue_length = 5;

// TCP-обертка над серверным сокетом.
// Требование ТЗ "используемый протокол транспортного уровня - TCP"
// подтверждается именно этим классом (socket/bind/listen/accept).
class Connection {
public:
    // Создает и подготавливает серверный TCP-сокет.
    Connection(int port, int queue_len = default_queue_length);
    ~Connection();
    // Блокирующее ожидание подключения нового клиента.
    // Возвращает клиентский socket descriptor.
    int accept_client() const;

private:
    int sock;
    std::unique_ptr<sockaddr_in> self_addr;
    std::unique_ptr<sockaddr_in> foreign_addr;
    int queue_length;
};

#endif // CONNECTION_H
