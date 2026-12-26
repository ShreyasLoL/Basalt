#include "basalt/chronos/protocol.hpp"
#include "archive.hpp"
#include <iostream>

int main(int argc, char** argv) try {
    using namespace basalt::chronos::protocol;
    RunLimits limits;
    if (argc == 2 && std::string_view(argv[1]) == "--archive") limits.inspect = archive;
    else if (argc != 1) throw std::invalid_argument("expected no arguments or --archive");
    std::string bytes;
    char ch;
    while (std::cin.get(ch)) {
        if (bytes.size() == input_limit) throw std::length_error("Chronos request exceeds 2 MiB");
        bytes += ch;
    }
    if (!std::cin.eof()) throw std::runtime_error("Chronos input failed");
    const auto output = run(decode(bytes),limits).dump();
    std::cout << output << '\n';
    return std::cout ? 0 : 1;
} catch (const nlohmann::json::exception&) {
    std::cerr << "Invalid Chronos JSON, missing field or wrong field type\n";
    return 2;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 2;
}
