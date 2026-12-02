#pragma once

#include "basalt/common/types.hpp"
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace basalt::server {

struct ResearchArchiveEntry { std::string id; std::string bundle; };

// An empty directory uses the verified default private directory lazily. Any
// explicitly supplied directory must already be private and trusted.
class ResearchArchive {
public:
    explicit ResearchArchive(std::filesystem::path directory);
    [[nodiscard]] common::Result<std::string> save(std::string_view bundle);
    [[nodiscard]] common::Result<std::vector<ResearchArchiveEntry>> list();
    [[nodiscard]] common::Result<std::string> load(std::string_view id);
    [[nodiscard]] common::Result<void> remove(std::string_view id);
private:
    std::filesystem::path directory_;
};

} // namespace basalt::server
