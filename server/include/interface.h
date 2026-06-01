#pragma once

#include <boost/program_options.hpp>
#include <string>

namespace po = boost::program_options;

// Параметры запуска сервера.
// Эти параметры напрямую соответствуют требованиям КР:
// - порт TCP-сервера;
// - каталог, из которого отдаются файлы;
// - файл базы пользователей для AUTH;
// - журнал объема переданных данных.
struct Params {
    int port = 11111;
    std::string storage_dir = "./storage";
    std::string users_file = "./users.db";
    std::string log_file = "./server_transfer.log";
};

class interface {
public:
    // Инициализирует список CLI-параметров.
    interface();
    // Разбирает аргументы командной строки.
    // Возвращает false только при --help.
    bool parser(int argc, char* argv[]);
    std::string getDescription() const;
    Params getParams() const { return params; }

private:
    po::options_description desc;
    po::variables_map vm;
    Params params;
};
