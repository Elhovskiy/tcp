#include "../include/Connection.h"
#include "../include/interface.h"
#include "../include/work.h"

#include <atomic>
#include <csignal>
#include <iostream>
#include <stdexcept>
#include <unistd.h>

std::atomic<bool> stop(false);

namespace {
void signal_handler(int) {
    stop = true;
}

void ensure_ok_status(const work::Response& response, const std::string& stage) {
    // Единая проверка, что сервер вернул успех (status=200).
    // В противном случае поднимаем исключение с детальным кодом/описанием.
    if (response.status != 200) {
        throw std::runtime_error(
            stage + " failed: status=" + std::to_string(response.status) +
            ", description=" + response.description);
    }
}
} // namespace

int main(int argc, char** argv) {
    try {
        // Корректное завершение клиента по системным сигналам.
        std::signal(SIGINT, signal_handler);
        std::signal(SIGTERM, signal_handler);
        std::signal(SIGPIPE, SIG_IGN);

        interface cli_interface;
        if (!cli_interface.parser(argc, argv)) {
            return 0;
        }

        Params params = cli_interface.getParams();
        // Валидация ограничений из формата протокола.
        if (params.client_id.empty() || params.client_id.size() > 24) {
            throw std::runtime_error("client-id must have length 1..24");
        }
        if (params.client_type != 1 && params.client_type != 2) {
            throw std::runtime_error("client-type must be 1 or 2");
        }
        if (params.login.empty() || params.login.size() > 32 ||
            params.password.empty() || params.password.size() > 32) {
            throw std::runtime_error("login/password must have length 1..32");
        }

        work worker;
        // Устанавливаем TCP-подключение к серверу.
        Connection client_connection(params.host, params.port);
        int sock = client_connection.run();

        uint32_t message_id = 1;
        // --- Шаг 1: CONNECT ---
        // Сообщаем идентификатор клиента и версию clientType (1/2).
        worker.send_message(sock, "connection",
                            {
                                {"clientID", params.client_id},
                                {"messageID", std::to_string(message_id)},
                                {"clientType", std::to_string(params.client_type)},
                            });
        work::Response connect_response = worker.receive_response(sock);
        ensure_ok_status(connect_response, "CONNECT");

        ++message_id;
        // --- Шаг 2: AUTH ---
        worker.send_message(sock, "auth",
                            {
                                {"clientID", params.client_id},
                                {"messageID", std::to_string(message_id)},
                                {"login", params.login},
                                {"password", params.password},
                            });
        work::Response auth_response = worker.receive_response(sock);
        ensure_ok_status(auth_response, "AUTH");

        ++message_id;
        // --- Шаг 3: FILE_REQUEST ---
        // Запрашиваем файл из каталога хранения сервера.
        worker.send_message(sock, "file_request",
                            {
                                {"clientID", params.client_id},
                                {"messageID", std::to_string(message_id)},
                                {"filename", params.remote_file},
                            });
        work::Response file_ready = worker.receive_response(sock);
        ensure_ok_status(file_ready, "FILE_REQUEST");

        // --- Шаг 4: FILE ---
        // Получаем заголовок файла и затем бинарные данные.
        work::FileHeader file_header = worker.receive_file_header(sock);
        worker.receive_file_data(sock, params.destination_path, file_header.filesize);

        ++message_id;
        // --- Шаг 5: CLOSE ---
        worker.send_message(sock, "close",
                            {
                                {"clientID", params.client_id},
                                {"messageID", std::to_string(message_id)},
                            });
        work::Response close_response = worker.receive_response(sock);
        ensure_ok_status(close_response, "CLOSE");

        close(sock);
        std::cout << "File '" << file_header.filename << "' saved to " << params.destination_path << std::endl;
    } catch (const po::error& e) {
        std::cerr << "CLI error: " << e.what() << std::endl;
        return 1;
    } catch (const std::exception& e) {
        std::cerr << "Client error: " << e.what() << std::endl;
        return 2;
    }
    return 0;
}
