#pragma once
#include <boost/program_options.hpp>
#include <string>

namespace po = boost::program_options;

// Параметры запуска клиента.
// По ТЗ клиент должен:
// - подключаться по TCP к серверу;
// - проходить AUTH;
// - запрашивать файл;
// - сохранять полученные данные локально.
struct Params {
    std::string host = "127.0.0.1";
    int port = 11111;
    std::string client_id;
    int client_type = 1;
    std::string login;
    std::string password;
    std::string remote_file;
    std::string destination_path;
};

class interface {
public:
    // Инициализирует доступные опции клиента.
    interface();
    // Разбор CLI-аргументов. false -> только если запрошена справка.
    bool parser(int argc, char* argv[]);
    std::string getDescription() const;
    Params getParams() const { return params; }

private:
    po::options_description desc;
    po::variables_map vm;
    Params params;
};
