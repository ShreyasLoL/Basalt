#pragma once

#include <httplib.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <string>
#include <system_error>
#include <utility>

namespace basalt::server::http {

inline void send_json(httplib::Response& response, const nlohmann::json& value, const int status = 200) {
    response.status = status;
    response.set_content(value.dump(), "application/json; charset=utf-8");
}

inline bool parse_unsigned_path(const std::string& text, std::uint64_t& value) {
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    return error == std::errc{} && end == text.data() + text.size();
}

inline std::string request_id(const httplib::Request& request) {
    constexpr std::size_t max_request_id_length = 128;
    std::string value;
    if (request.has_header("X-Request-ID")) value = request.get_header_value("X-Request-ID");
    else if (request.has_param("request_id")) value = request.get_param_value("request_id");
    else return {};
    if (value.size() > max_request_id_length ||
        !std::all_of(value.begin(), value.end(), [](unsigned char ch) { return ch >= 0x20 && ch <= 0x7e; })) {
        return {};
    }
    return value;
}

inline void send_v1_error(httplib::Response& response, const httplib::Request& request,
                   const int status, const std::string& code, const std::string& message,
                   nlohmann::json details = nlohmann::json::object()) {
    send_json(response, nlohmann::json{{"schema_version", 1}, {"code", code}, {"message", message},
                             {"request_id", request_id(request)}, {"details", std::move(details)}}, status);
}

} // namespace basalt::server::http
