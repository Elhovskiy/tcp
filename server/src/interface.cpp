#include "../include/interface.h"

#include <iostream>
#include <sstream>

interface::interface()
    : desc("Server options") {
    // CLI-параметры отражают конфигурацию требований КР:
    // где храним файлы, где база пользователей и где журнал трафика.
    desc.add_options()
        ("help,h", "Show help")
        ("port,p", po::value<int>(&params.port)->default_value(11111), "Port number")
        ("storage,s", po::value<std::string>(&params.storage_dir)->default_value("./storage"),
         "Directory with files to be served")
        ("users,u", po::value<std::string>(&params.users_file)->default_value("./users.db"),
         "Path to users database file")
        ("log,l", po::value<std::string>(&params.log_file)->default_value("./server_transfer.log"),
         "Path to transfer log file");
}

bool interface::parser(int argc, char* argv[]) {
    // Стандартный двухфазный разбор аргументов boost::program_options.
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
