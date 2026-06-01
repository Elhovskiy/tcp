#include "../include/work.h"

#include <arpa/inet.h>
#include <cerrno>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <unistd.h>

namespace {
std::string trim_copy(const std::string& value) {
    // Удаляем лишние пробелы по краям для надежного разбора полей.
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
} // namespace

bool work::send_all(int fd, const uint8_t* data, size_t size) const {
    // send() может отправить только часть буфера, поэтому работаем в цикле.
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

bool work::recv_all(int sock, uint8_t* data, size_t length) const {
    // recv() может вернуть меньше запрошенного, дочитываем строго length.
    size_t total_received = 0;
    while (total_received < length) {
        ssize_t received = recv(sock, data + total_received, length - total_received, 0);
        if (received == -1) {
            if (errno == EINTR) {
                continue;
            }
            throw std::system_error(errno, std::generic_category(), "Receive failed");
        }
        if (received == 0) {
            throw std::runtime_error("Server disconnected");
        }
        total_received += static_cast<size_t>(received);
    }
    return true;
}

std::string work::build_frame(
    const std::string& type,
    const std::vector<std::pair<std::string, std::string>>& fields) {
    // Сериализация служебных сообщений прикладного протокола.
    std::ostringstream out;
    out << type << '\n';
    for (const auto& [key, value] : fields) {
        out << key << "=" << value << '\n';
    }
    return out.str();
}

void work::send_frame(int sock, const std::string& payload) const {
    // Формат frame: [4 байта длины в network order] + payload.
    if (payload.size() > max_frame_size) {
        throw std::runtime_error("Frame is too large");
    }
    uint32_t size = htonl(static_cast<uint32_t>(payload.size()));
    send_all(sock, reinterpret_cast<const uint8_t*>(&size), sizeof(size));
    send_all(sock, reinterpret_cast<const uint8_t*>(payload.data()), payload.size());
}

std::string work::recv_frame(int sock) const {
    // Читаем длину и затем строго указанное число байт.
    uint32_t size_network = 0;
    recv_all(sock, reinterpret_cast<uint8_t*>(&size_network), sizeof(size_network));
    uint32_t size = ntohl(size_network);
    if (size > max_frame_size) {
        throw std::runtime_error("Frame is too large");
    }
    std::string payload(size, '\0');
    recv_all(sock, reinterpret_cast<uint8_t*>(payload.data()), payload.size());
    return payload;
}

void work::send_message(
    int sock,
    const std::string& type,
    const std::vector<std::pair<std::string, std::string>>& fields) const {
    // Универсальная отправка connection/auth/file_request/close.
    send_frame(sock, build_frame(type, fields));
}

std::pair<std::string, std::unordered_map<std::string, std::string>> work::receive_message(int sock) const {
    // Универсальный парсер входящих сообщений response/file.
    std::string payload = recv_frame(sock);
    std::istringstream stream(payload);
    std::string line;

    if (!std::getline(stream, line)) {
        throw std::runtime_error("Empty message");
    }
    std::string message_type = trim_copy(line);
    if (message_type.empty()) {
        throw std::runtime_error("Message type is missing");
    }

    std::unordered_map<std::string, std::string> fields;
    while (std::getline(stream, line)) {
        std::string clean_line = trim_copy(line);
        if (clean_line.empty()) {
            continue;
        }
        size_t eq_pos = clean_line.find('=');
        if (eq_pos == std::string::npos) {
            throw std::runtime_error("Malformed message line: " + clean_line);
        }
        std::string key = trim_copy(clean_line.substr(0, eq_pos));
        std::string value = trim_copy(clean_line.substr(eq_pos + 1));
        fields[key] = value;
    }

    return {message_type, fields};
}

std::string work::require_field(
    const std::unordered_map<std::string, std::string>& fields,
    const std::string& key) {
    auto it = fields.find(key);
    if (it == fields.end()) {
        throw std::runtime_error("Missing field: " + key);
    }
    return it->second;
}

int work::parse_int(const std::string& value) {
    // Безопасный парсинг int с контролем переполнения.
    size_t parsed = 0;
    long raw = std::stol(value, &parsed, 10);
    if (parsed != value.size() || raw < std::numeric_limits<int>::min() || raw > std::numeric_limits<int>::max()) {
        throw std::runtime_error("Invalid integer field");
    }
    return static_cast<int>(raw);
}

uint64_t work::parse_u64(const std::string& value) {
    // Безопасный парсинг беззнакового 64-битного значения.
    size_t parsed = 0;
    unsigned long long raw = std::stoull(value, &parsed, 10);
    if (parsed != value.size()) {
        throw std::runtime_error("Invalid unsigned integer field");
    }
    return static_cast<uint64_t>(raw);
}

uint32_t work::parse_message_id(const std::unordered_map<std::string, std::string>& fields) {
    int value = parse_int(require_field(fields, "messageID"));
    if (value < 0) {
        throw std::runtime_error("messageID must be non-negative");
    }
    return static_cast<uint32_t>(value);
}

work::Response work::receive_response(int sock) const {
    // Ответ сервера содержит code + описание ошибки/успеха.
    auto [type, fields] = receive_message(sock);
    if (type != "response") {
        throw std::runtime_error("Expected response message");
    }

    Response response;
    response.message_id = parse_message_id(fields);
    response.status = parse_int(require_field(fields, "status"));
    response.description = require_field(fields, "description");
    return response;
}

work::FileHeader work::receive_file_header(int sock) const {
    // Заголовок file приходит перед бинарным телом файла.
    auto [type, fields] = receive_message(sock);
    if (type != "file") {
        throw std::runtime_error("Expected file message");
    }

    FileHeader header;
    header.message_id = parse_message_id(fields);
    header.filename = require_field(fields, "filename");
    header.filesize = parse_u64(require_field(fields, "filesize"));
    return header;
}

int work::open_temp_file(const std::string& path, std::string& out_temp_path) const {
    // Пишем во временный файл, чтобы при обрыве сети не повредить целевой файл.
    std::string tmpl = path + ".partXXXXXX";
    std::vector<char> buffer(tmpl.begin(), tmpl.end());
    buffer.push_back('\0');

    int fd = mkstemp(buffer.data());
    if (fd == -1) {
        throw std::runtime_error("Failed to create temporary file");
    }

    out_temp_path = buffer.data();
    return fd;
}

void work::commit_temp(const std::string& temp_path, const std::string& final_path) const {
    // Атомарное завершение записи: временный -> итоговый.
    if (rename(temp_path.c_str(), final_path.c_str()) == -1) {
        throw std::runtime_error("Failed to rename temporary file");
    }
}

void work::remove_temp(const std::string& temp_path) const {
    if (!temp_path.empty() && std::filesystem::exists(temp_path)) {
        std::filesystem::remove(temp_path);
    }
}

void work::receive_file_data(int sock, const std::string& destination_path, uint64_t file_size) const {
    // Требование ТЗ: клиент получает файл от сервера и сохраняет локально.
    std::filesystem::path destination(destination_path);
    if (!destination.parent_path().empty()) {
        std::filesystem::create_directories(destination.parent_path());
    }

    std::string temp_path;
    int fd = open_temp_file(destination_path, temp_path);
    std::vector<uint8_t> buffer(1);

    uint64_t received = 0;
    try {
        while (received < file_size) {
            size_t need = buffer.size();
            uint64_t left = file_size - received;
            if (left < need) {
                need = static_cast<size_t>(left);
            }

            recv_all(sock, buffer.data(), need);
            ssize_t written = write(fd, buffer.data(), need);
            if (written == -1 || static_cast<size_t>(written) != need) {
                throw std::system_error(errno, std::generic_category(), "Write to temporary file failed");
            }

            received += need;
            // Отображаем прогресс передачи для пользователя.
            print_progress(received, file_size);
        }

        close(fd);
        commit_temp(temp_path, destination_path);
        print_done();
    } catch (...) {
        // На любой ошибке удаляем временный файл.
        close(fd);
        remove_temp(temp_path);
        throw;
    }
}

void work::print_progress(uint64_t transferred, uint64_t total) const {
    double percent = 0.0;
    if (total > 0) {
        percent = static_cast<double>(transferred) * 100.0 / static_cast<double>(total);
    }

    std::cout << '\r'
              << std::fixed << std::setprecision(2) << percent << "% "
              << "<передано " << transferred << " байт>/<всего " << total << " байт>"
              << std::flush;
}

void work::print_done() const {
    std::cout << std::endl;
}
