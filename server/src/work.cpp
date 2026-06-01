#include "../include/work.h"

#include <arpa/inet.h>
#include <cerrno>
#include <chrono>
#include <cctype>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <system_error>
#include <thread>
#include <unistd.h>

std::mutex work::users_mutex;
std::mutex work::log_mutex;

namespace {
// Коды статусов взяты из описания протокола прикладного уровня.
constexpr int status_ok = 200;
constexpr int status_connection_error = 400;
constexpr int status_auth_error = 401;
constexpr int status_access_denied = 403;
constexpr int status_file_not_found = 404;

// Символы, допустимые для эвристики "похож на текстовый файл".
bool is_text_compatible_char(unsigned char c) {
    return std::isprint(c) || c == '\n' || c == '\r' || c == '\t';
}

// Упрощенный split по строкам для сообщений вида:
// type\nkey=value\nkey=value\n...
std::vector<std::string> split_lines(const std::string& text) {
    std::vector<std::string> lines;
    std::istringstream stream(text);
    std::string line;
    while (std::getline(stream, line)) {
        lines.push_back(line);
    }
    return lines;
}

} // namespace

work::work(std::string storage_dir, std::string users_file, std::string log_file)
    : storage_dir(std::move(storage_dir)),
      users_file(std::move(users_file)),
      log_file(std::move(log_file)) {}

bool work::send_all(int fd, const uint8_t* data, size_t size) {
    // TCP не гарантирует отправку всего буфера одним вызовом send(),
    // поэтому выполняем цикл до полной отправки.
    size_t total_sent = 0;
    while (total_sent < size) {
        ssize_t sent = send(fd, data + total_sent, size - total_sent, 0);
        if (sent == -1) {
            if (errno == EINTR) {
                continue;
            }
            throw std::system_error(errno, std::generic_category(), "Send failed");
        }
        total_sent += static_cast<size_t>(sent);
    }
    return true;
}

bool work::recv_all(int fd, uint8_t* data, size_t length) {
    // Аналогично send_all: читаем строго length байт.
    size_t total_received = 0;
    while (total_received < length) {
        ssize_t received = recv(fd, data + total_received, length - total_received, 0);
        if (received == -1) {
            if (errno == EINTR) {
                continue;
            }
            throw std::system_error(errno, std::generic_category(), "Receive failed");
        }
        if (received == 0) {
            throw std::runtime_error("Peer disconnected");
        }
        total_received += static_cast<size_t>(received);
    }
    return true;
}

void work::send_frame(int fd, const std::string& payload) {
    // Каждое сообщение протокола передается как frame:
    // [uint32 длина в network byte order] + [payload].
    if (payload.size() > max_frame_size) {
        throw std::runtime_error("Frame is too large");
    }
    uint32_t size = htonl(static_cast<uint32_t>(payload.size()));
    send_all(fd, reinterpret_cast<const uint8_t*>(&size), sizeof(size));
    send_all(fd, reinterpret_cast<const uint8_t*>(payload.data()), payload.size());
}

std::string work::recv_frame(int fd) {
    // Сначала читаем длину frame, затем полезную нагрузку.
    uint32_t size_network = 0;
    recv_all(fd, reinterpret_cast<uint8_t*>(&size_network), sizeof(size_network));
    uint32_t size = ntohl(size_network);
    if (size > max_frame_size) {
        throw std::runtime_error("Received frame is too large");
    }
    std::string payload(size, '\0');
    recv_all(fd, reinterpret_cast<uint8_t*>(payload.data()), payload.size());
    return payload;
}

std::string work::trim_copy(const std::string& value) {
    // Нормализация полей упрощает разбор сообщений клиента.
    size_t left = 0;
    while (left < value.size() && std::isspace(static_cast<unsigned char>(value[left]))) {
        ++left;
    }
    size_t right = value.size();
    while (right > left && std::isspace(static_cast<unsigned char>(value[right - 1]))) {
        --right;
    }
    return value.substr(left, right - left);
}

work::ParsedMessage work::parse_frame(const std::string& payload) {
    // Парсер сообщений прикладного уровня:
    // первая строка - тип сообщения, остальные строки - key=value.
    const std::vector<std::string> lines = split_lines(payload);
    if (lines.empty()) {
        throw std::runtime_error("Empty message");
    }

    ParsedMessage message;
    message.type = trim_copy(lines[0]);
    if (message.type.empty()) {
        throw std::runtime_error("Message type is missing");
    }

    for (size_t i = 1; i < lines.size(); ++i) {
        const std::string line = trim_copy(lines[i]);
        if (line.empty()) {
            continue;
        }
        size_t eq_pos = line.find('=');
        if (eq_pos == std::string::npos) {
            throw std::runtime_error("Malformed field line: " + line);
        }
        std::string key = trim_copy(line.substr(0, eq_pos));
        std::string value = trim_copy(line.substr(eq_pos + 1));
        if (key.empty()) {
            throw std::runtime_error("Empty field name");
        }
        message.fields[key] = value;
    }

    return message;
}

std::string work::build_frame(
    const std::string& type,
    const std::vector<std::pair<std::string, std::string>>& fields) {
    // Унифицированная сериализация ответа/запроса.
    std::ostringstream out;
    out << type << '\n';
    for (const auto& [key, value] : fields) {
        out << key << "=" << value << '\n';
    }
    return out.str();
}

std::string work::require_field(const MessageFields& fields, const std::string& key) {
    auto it = fields.find(key);
    if (it == fields.end()) {
        throw std::runtime_error("Field is missing: " + key);
    }
    return it->second;
}

bool work::parse_int(const std::string& value, int& out) {
    try {
        size_t parsed = 0;
        long raw = std::stol(value, &parsed, 10);
        if (parsed != value.size() || raw < std::numeric_limits<int>::min() || raw > std::numeric_limits<int>::max()) {
            return false;
        }
        out = static_cast<int>(raw);
        return true;
    } catch (...) {
        return false;
    }
}

uint32_t work::parse_message_id(const MessageFields& fields) {
    // messageID используется для связи request/response в протоколе.
    const std::string value = require_field(fields, "messageID");
    int parsed = 0;
    if (!parse_int(value, parsed) || parsed < 1) {
        throw std::runtime_error("Invalid messageID");
    }
    return static_cast<uint32_t>(parsed);
}

void work::send_response(int sock, uint32_t message_id, int status, const std::string& description) const {
    // Единая форма ответа сервера:
    // response + messageID + status + description.
    send_frame(sock, build_frame("response", {
                                           {"messageID", std::to_string(message_id)},
                                           {"status", std::to_string(status)},
                                           {"description", description},
                                       }));
}

bool work::is_text_file(const std::filesystem::path& path) {
    // Требование ТЗ о "версии клиента 1/2":
    // clientType=1 получает текстовые файлы, clientType=2 - бинарные.
    // Для этого выполняем простую эвристику типа файла.
    std::ifstream input(path, std::ios::binary);
    if (!input.is_open()) {
        throw std::runtime_error("Cannot open file for type check");
    }

    std::vector<char> buffer(probe_size);
    input.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
    std::streamsize bytes = input.gcount();
    if (bytes <= 0) {
        return true;
    }

    size_t compatible_count = 0;
    for (std::streamsize i = 0; i < bytes; ++i) {
        unsigned char c = static_cast<unsigned char>(buffer[static_cast<size_t>(i)]);
        if (c == '\0') {
            return false;
        }
        if (is_text_compatible_char(c)) {
            ++compatible_count;
        }
    }

    double ratio = static_cast<double>(compatible_count) / static_cast<double>(bytes);
    return ratio >= 0.9;
}

std::filesystem::path work::resolve_safe_path(const std::string& filename) const {
    // Клиент может передавать только имя файла, без каталогов.
    // Это защищает сервер от выхода за storage_dir.
    if (filename.empty() || filename.size() > 255) {
        throw std::runtime_error("Invalid filename");
    }
    if (filename.find('/') != std::string::npos ||
        filename.find('\\') != std::string::npos ||
        filename.find("..") != std::string::npos) {
        throw std::runtime_error("Path traversal is not allowed");
    }
    return storage_dir / filename;
}

bool work::authenticate_or_register(
    const std::string& login,
    const std::string& password,
    bool& was_registered) const {
    // Требование ТЗ: аутентификация клиента.
    // Реализация: если логин уже есть -> проверка пароля.
    // Если логина нет -> регистрация нового пользователя.
    was_registered = false;
    std::lock_guard<std::mutex> lock(users_mutex);

    std::filesystem::create_directories(users_file.parent_path().empty() ? "." : users_file.parent_path());

    std::ifstream input(users_file);
    if (!input.is_open()) {
        std::ofstream create(users_file, std::ios::app);
        if (!create.is_open()) {
            throw std::runtime_error("Cannot initialize users database");
        }
        create.close();
        input.open(users_file);
    }
    if (!input.is_open()) {
        throw std::runtime_error("Cannot read users database");
    }
    std::string line;
    while (std::getline(input, line)) {
        if (line.empty()) {
            continue;
        }
        size_t sep = line.find(':');
        if (sep == std::string::npos) {
            continue;
        }
        std::string stored_login = line.substr(0, sep);
        std::string stored_password = line.substr(sep + 1);
        if (stored_login == login) {
            return stored_password == password;
        }
    }

    std::ofstream output(users_file, std::ios::app);
    if (!output.is_open()) {
        throw std::runtime_error("Cannot write users database");
    }
    output << login << ":" << password << '\n';
    was_registered = true;
    return true;
}

void work::log_transfer(
    const std::string& client_id,
    const std::string& login,
    const std::string& filename,
    uint64_t bytes) const {
    // Требование ТЗ: логирование сведений об объеме переданных данных.
    std::lock_guard<std::mutex> lock(log_mutex);
    std::filesystem::create_directories(log_file.parent_path().empty() ? "." : log_file.parent_path());

    std::ofstream output(log_file, std::ios::app);
    if (!output.is_open()) {
        throw std::runtime_error("Cannot write transfer log");
    }

    auto now = std::chrono::system_clock::now();
    std::time_t now_time = std::chrono::system_clock::to_time_t(now);
    std::tm tm_buf {};
    localtime_r(&now_time, &tm_buf);

    output << std::put_time(&tm_buf, "%Y-%m-%d %H:%M:%S")
           << " clientID=" << client_id
           << " login=" << login
           << " filename=" << filename
           << " bytes=" << bytes
           << '\n';
}

void work::send_file_message(
    int sock,
    uint32_t message_id,
    const std::string& filename,
    const std::filesystem::path& file_path) const {
    // Сначала отправляем служебный заголовок file (без бинарных данных),
    // затем отдельным потоком байт передаем содержимое файла.
    const uint64_t file_size = std::filesystem::file_size(file_path);
    send_frame(sock, build_frame("file", {
                                      {"messageID", std::to_string(message_id)},
                                      {"filename", filename},
                                      {"filesize", std::to_string(file_size)},
                                  }));

    std::ifstream input(file_path, std::ios::binary);
    if (!input.is_open()) {
        throw std::runtime_error("Failed to open file");
    }

    std::vector<uint8_t> buffer(1);
    while (input.good()) {
        input.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(buffer.size()));
        std::streamsize bytes_read = input.gcount();
        if (bytes_read <= 0) {
            break;
        }
        send_all(sock, buffer.data(), static_cast<size_t>(bytes_read));
    }
}

void work::send_busy_response(int work_sock) {
    // Ответ при превышении лимита одновременных клиентов.
    try {
        send_frame(work_sock, build_frame("response", {
                                               {"messageID", "0"},
                                               {"status", std::to_string(status_connection_error)},
                                               {"description", "Too many clients connected"},
                                           }));
    } catch (...) {
    }
}

void work::handle_client(int work_sock) {
    // Полный жизненный цикл сессии по диаграмме протокола:
    // 1) connection
    // 2) auth
    // 3) file_request
    // 4) file
    // 5) close
    std::string client_id;
    std::string login;
    int client_type = 0;

    try {
        // --- Шаг 1: CONNECT ---
        ParsedMessage connection = parse_frame(recv_frame(work_sock));
        if (connection.type != "connection") {
            // Неверный порядок сообщений -> ошибка протокола.
            send_response(work_sock, 0, status_connection_error, "Expected connection request");
            return;
        }

        client_id = require_field(connection.fields, "clientID");
        uint32_t connect_message_id = parse_message_id(connection.fields);
        int parsed_type = 0;
        if (!parse_int(require_field(connection.fields, "clientType"), parsed_type) || (parsed_type != 1 && parsed_type != 2)) {
            // Допустимы только версии клиента 1 и 2.
            send_response(work_sock, connect_message_id, status_connection_error, "Invalid clientType");
            return;
        }
        client_type = parsed_type;

        if (client_id.empty() || client_id.size() > 24) {
            // Ограничение длины clientID из спецификации протокола.
            send_response(work_sock, connect_message_id, status_connection_error, "Invalid clientID length");
            return;
        }

        // CONNECT обработан успешно.
        send_response(work_sock, connect_message_id, status_ok, "OK");

        // --- Шаг 2: AUTH ---
        ParsedMessage auth = parse_frame(recv_frame(work_sock));
        if (auth.type != "auth") {
            send_response(work_sock, 0, status_connection_error, "Expected auth request");
            return;
        }

        uint32_t auth_message_id = parse_message_id(auth.fields);
        if (require_field(auth.fields, "clientID") != client_id) {
            // В рамках одной сессии clientID должен быть неизменным.
            send_response(work_sock, auth_message_id, status_connection_error, "clientID mismatch");
            return;
        }

        login = require_field(auth.fields, "login");
        std::string password = require_field(auth.fields, "password");
        if (login.empty() || login.size() > 32 || password.empty() || password.size() > 32 ||
            login.find(':') != std::string::npos) {
            send_response(work_sock, auth_message_id, status_auth_error, "Invalid login or password format");
            return;
        }

        bool registered = false;
        bool auth_ok = authenticate_or_register(login, password, registered);
        if (!auth_ok) {
            // AUTH_ERROR по протоколу при неверном пароле.
            send_response(work_sock, auth_message_id, status_auth_error, "AUTH_ERROR");
            return;
        }
        // Успешная аутентификация/регистрация.
        send_response(work_sock, auth_message_id, status_ok, registered ? "AUTH_OK (registered)" : "AUTH_OK");

        // --- Шаг 3: FILE_REQUEST ---
        ParsedMessage file_request = parse_frame(recv_frame(work_sock));
        if (file_request.type != "file_request") {
            send_response(work_sock, 0, status_connection_error, "Expected file_request");
            return;
        }

        uint32_t file_message_id = parse_message_id(file_request.fields);
        if (require_field(file_request.fields, "clientID") != client_id) {
            send_response(work_sock, file_message_id, status_connection_error, "clientID mismatch");
            return;
        }

        std::string filename = require_field(file_request.fields, "filename");
        std::filesystem::path file_path;
        try {
            file_path = resolve_safe_path(filename);
        } catch (const std::exception&) {
            // Некорректное имя файла трактуется как отказ в доступе.
            send_response(work_sock, file_message_id, status_access_denied, "Invalid filename");
            return;
        }

        if (!std::filesystem::exists(file_path) || !std::filesystem::is_regular_file(file_path)) {
            // FILE_NOT_FOUND по протоколу.
            send_response(work_sock, file_message_id, status_file_not_found, "FILE_NOT_FOUND");
            return;
        }

        const bool text_file = is_text_file(file_path);
        if ((client_type == 1 && !text_file) || (client_type == 2 && text_file)) {
            // Ограничение доступа по типу клиента (версия 1/2).
            send_response(work_sock, file_message_id, status_access_denied, "ACCESS_DENIED");
            return;
        }

        // --- Шаг 4: FILE ---
        send_response(work_sock, file_message_id, status_ok, "FILE_READY");
        send_file_message(work_sock, file_message_id, filename, file_path);
        // После успешной передачи фиксируем объем в журнале.
        log_transfer(client_id, login, filename, std::filesystem::file_size(file_path));

        // --- Шаг 5: CLOSE ---
        try {
            ParsedMessage close_msg = parse_frame(recv_frame(work_sock));
            if (close_msg.type == "close") {
                uint32_t close_message_id = parse_message_id(close_msg.fields);
                send_response(work_sock, close_message_id, status_ok, "CLOSED");
            }
        } catch (...) {
            // CLOSE не критичен для целостности уже переданного файла.
        }
    } catch (const std::exception& e) {
        // Глобальная защита от сбоев в конкретной сессии.
        std::cerr << "Error handling client " << (client_id.empty() ? "<unknown>" : client_id) << ": " << e.what() << '\n';
        try {
            // При возможности возвращаем клиенту протокольную ошибку.
            send_response(work_sock, 0, status_connection_error, e.what());
        } catch (...) {
        }
    }
}
