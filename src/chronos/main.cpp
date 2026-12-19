#include "basalt/chronos/protocol.hpp"
#include <iostream>

int main() try {
    using namespace basalt::chronos::protocol;
    std::string bytes;
    char ch;
    while (std::cin.get(ch)) {
        if (bytes.size() == input_limit) throw std::length_error("Chronos request exceeds 2 MiB");
        bytes += ch;
    }
    if (!std::cin.eof()) throw std::runtime_error("Chronos input failed");
    const auto output = run(decode(bytes)).dump();
    std::cout << output << '\n';
    return std::cout ? 0 : 1;
} catch (const nlohmann::json::exception&) {
    std::cerr << "Invalid Chronos JSON, missing field or wrong field type\n";
    return 2;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 2;
}
