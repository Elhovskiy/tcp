#include "../include/connection.h"
#include "../include/interface.h"
#include "../include/work.h"

#include <atomic>
#include <csignal>
#include <filesystem>
#include <iostream>
#include <thread>
#include <unistd.h>

std::atomic<bool> stop(false);

namespace {
// Требование ТЗ:
// "максимальное количество одновременных подключенных программ-клиентов - 3".
constexpr int max_clients = 3;
std::atomic<int> active_clients(0);

// Мягкая остановка сервера по сигналам ОС.
void signal_handler(int) {
    stop = true;
}

} // namespace

int main(int argc, char** argv) {
    try {
        // Обработка SIGINT/SIGTERM нужна для корректного завершения работы.
        std::signal(SIGINT, signal_handler);
        std::signal(SIGTERM, signal_handler);
        // Игнорируем SIGPIPE, чтобы write/send на закрытый сокет
        // превращались в обычные исключения, которые можно обработать.
        std::signal(SIGPIPE, SIG_IGN);

        interface cli_interface;
        if (!cli_interface.parser(argc, argv)) {
            return 0;
        }

        Params params = cli_interface.getParams();
        // Каталог хранения файлов создается заранее.
        std::filesystem::create_directories(params.storage_dir);

        // Инициализация TCP-сервера (socket/bind/listen).
        Connection server_connection(params.port, max_clients);
        std::cout << "Server started on 0.0.0.0:" << params.port << '\n';
        std::cout << "Storage directory: " << params.storage_dir << '\n';
        std::cout << "Users database: " << params.users_file << '\n';
        std::cout << "Transfer log: " << params.log_file << '\n';

        while (!stop) {
            // Ожидание нового TCP-клиента.
            int client_sock = server_connection.accept_client();
            if (client_sock < 0) {
                continue;
            }

            int current = active_clients.load();
            if (current >= max_clients) {
                // Если лимит подключений достигнут, сразу возвращаем
                // ответ протокола со статусом 400.
                work::send_busy_response(client_sock);
                close(client_sock);
                continue;
            }

            // Для каждого клиента запускается отдельный поток:
            // это удовлетворяет требованию "возможность одновременного
            // подключения нескольких программ-клиентов".
            active_clients.fetch_add(1);
            std::thread client_thread(
                [client_sock, params]() {
                    work worker(params.storage_dir, params.users_file, params.log_file);
                    worker.handle_client(client_sock);
                    close(client_sock);
                    active_clients.fetch_sub(1);
                });
            client_thread.detach();
        }

        std::cout << "Server shutting down..." << std::endl;
    } catch (const std::exception& e) {
        std::cerr << "Server error: " << e.what() << std::endl;
        return 1;
    }
    return 0;
}
