#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

extern std::atomic<bool> stop;

// Клиентская логика протокола и приема файла.
//
// Здесь реализованы требования КР для клиента:
// 1) обмен сообщениями прикладного уровня;
// 2) прием файла и сохранение его в локальной файловой системе;
// 3) обработка сетевых/протокольных ошибок;
// 4) вывод прогресса передачи данных.
class work {
public:
    struct Response {
        uint32_t message_id = 0;
        int status = 0;
        std::string description;
    };

    struct FileHeader {
        uint32_t message_id = 0;
        std::string filename;
        uint64_t filesize = 0;
    };

    // Ограничение размера одного служебного сообщения протокола.
    static constexpr uint32_t max_frame_size = 64 * 1024;

    bool send_all(int fd, const uint8_t* data, size_t size) const;
    bool recv_all(int sock, uint8_t* data, size_t length) const;

    void send_message(
        int sock,
        const std::string& type,
        const std::vector<std::pair<std::string, std::string>>& fields) const;
    std::pair<std::string, std::unordered_map<std::string, std::string>> receive_message(int sock) const;

    // Получение стандартного response от сервера (status/description).
    Response receive_response(int sock) const;
    // Получение заголовка "file" перед чтением бинарных данных.
    FileHeader receive_file_header(int sock) const;
    // Прием бинарных данных файла и атомарное сохранение на диск.
    void receive_file_data(int sock, const std::string& destination_path, uint64_t file_size) const;

    void print_progress(uint64_t transferred, uint64_t total) const;
    void print_done() const;

private:
    // Временный файл защищает от частично записанных данных при ошибках сети.
    int open_temp_file(const std::string& path, std::string& out_temp_path) const;
    void commit_temp(const std::string& temp_path, const std::string& final_path) const;
    void remove_temp(const std::string& temp_path) const;

    static std::string build_frame(
        const std::string& type,
        const std::vector<std::pair<std::string, std::string>>& fields);
    std::string recv_frame(int sock) const;
    void send_frame(int sock, const std::string& payload) const;

    static std::string require_field(
        const std::unordered_map<std::string, std::string>& fields,
        const std::string& key);
    static uint32_t parse_message_id(const std::unordered_map<std::string, std::string>& fields);
    static int parse_int(const std::string& value);
    static uint64_t parse_u64(const std::string& value);
};
