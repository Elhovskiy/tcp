#include "../include/interface.h"

#include <iostream>
#include <sstream>

interface::interface()
    : desc("Client options") {
    // Параметры задают все поля, необходимые для этапов
    // connection/auth/file_request.
    desc.add_options()
        ("help,h", "Show help")
        ("host", po::value<std::string>(&params.host)->default_value("127.0.0.1"), "Server host")
        ("port,p", po::value<int>(&params.port)->default_value(11111), "Server port")
        ("client-id", po::value<std::string>(&params.client_id)->required(), "Client identifier (1..24 chars)")
        ("client-type", po::value<int>(&params.client_type)->default_value(1), "Client version: 1=text, 2=binary")
        ("login", po::value<std::string>(&params.login)->required(), "User login (1..32 chars)")
        ("password", po::value<std::string>(&params.password)->required(), "User password (1..32 chars)")
        ("file", po::value<std::string>(&params.remote_file)->required(), "File name in server storage")
        ("dst", po::value<std::string>(&params.destination_path)->required(), "Local destination file path");
}

bool interface::parser(int argc, char* argv[]) {
    // Разбор аргументов клиента.
    po::store(po::parse_command_line(argc, argv, desc), vm);
    if (vm.count("help")) {
        std::cerr << getDescription() << std::endl;
        return false;
    }
    po::notify(vm);
    return true;
}

std::string interface::getDescription() const {
    std::stringstream ss;
    ss << desc;
    return ss.str();
}
