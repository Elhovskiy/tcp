#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

extern std::atomic<bool> stop;

// Главная бизнес-логика сервера.
//
// Здесь реализованы ключевые требования КР:
// 1) протокол прикладного уровня (connection/auth/file_request/response/file/close);
// 2) аутентификация пользователя и регистрация нового;
// 3) обработка ошибок протокола и сетевых исключений;
// 4) передача файлов по TCP;
// 5) контроль доступа по clientType (текстовый/бинарный файл);
// 6) журналирование объема переданных данных.
class work {
public:
    work(std::string storage_dir, std::string users_file, std::string log_file);

    // Полный обработчик одной клиентской сессии:
    // CONNECT -> AUTH -> FILE_REQUEST -> FILE -> CLOSE.
    void handle_client(int work_sock);
    // Быстрый ответ при превышении лимита одновременных клиентов.
    static void send_busy_response(int work_sock);

private:
    using MessageFields = std::unordered_map<std::string, std::string>;

    struct ParsedMessage {
        std::string type;
        MessageFields fields;
    };

    // Ограничение защищает сервер от слишком больших служебных сообщений.
    static constexpr uint32_t max_frame_size = 64 * 1024;
    // Размер пробы для эвристики "текстовый или бинарный файл".
    static constexpr size_t probe_size = 4096;

    static bool send_all(int fd, const uint8_t* data, size_t size);
    static bool recv_all(int fd, uint8_t* data, size_t length);
    static void send_frame(int fd, const std::string& payload);
    static std::string recv_frame(int fd);

    static ParsedMessage parse_frame(const std::string& payload);
    static std::string build_frame(
        const std::string& type,
        const std::vector<std::pair<std::string, std::string>>& fields);

    static uint32_t parse_message_id(const MessageFields& fields);
    static std::string require_field(const MessageFields& fields, const std::string& key);
    static std::string trim_copy(const std::string& value);
    // Проверка типа файла нужна для требования "версия клиента 1/2".
    static bool is_text_file(const std::filesystem::path& path);

    // Защита от path traversal: клиент запрашивает только имя файла.
    std::filesystem::path resolve_safe_path(const std::string& filename) const;
    void send_response(int sock, uint32_t message_id, int status, const std::string& description) const;
    void send_file_message(
        int sock,
        uint32_t message_id,
        const std::string& filename,
        const std::filesystem::path& file_path) const;

    // AUTH: проверка существующего пользователя или регистрация нового.
    bool authenticate_or_register(const std::string& login, const std::string& password, bool& was_registered) const;
    // Логирование объема переданных данных по каждой успешной выдаче файла.
    void log_transfer(
        const std::string& client_id,
        const std::string& login,
        const std::string& filename,
        uint64_t bytes) const;

    static bool parse_int(const std::string& value, int& out);

    std::filesystem::path storage_dir;
    std::filesystem::path users_file;
    std::filesystem::path log_file;

    static std::mutex users_mutex;
    static std::mutex log_mutex;
};
