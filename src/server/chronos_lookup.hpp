#pragma once

#include "basalt/chronos/protocol.hpp"
#include <charconv>

namespace basalt::server::detail {

// Project matching events during normal replay. No trace or exchange snapshots
// are retained between requests. Order references remain decimal text.
class ChronosLookup {
    using Json = nlohmann::json;
    std::string by_, text_;
    std::uint64_t id_{}, after_{}, count_{};
    Json hits_ = Json::array();

    bool matches(const Json& row) const {
        if (by_ != "order") return row.at(by_) == id_;
        for (const auto* field : {"instruction", "response"})
            if (row.contains(field) && row.at(field).at("order") == text_) return true;
        if (row.contains("changes"))
            for (const auto& change : row.at("changes"))
                if (change.at("order") == text_) return true;
        return false;
    }

public:
    explicit ChronosLookup(const Json& query) {
        using namespace chronos::protocol;
        fields(query, {"by","id","after"});
        by_ = query.at("by").get<std::string>();
        text_ = query.at("id").get<std::string>();
        if (by_ != "event" && by_ != "parent" && by_ != "order")
            throw std::invalid_argument("unknown lookup key");
        if (text_.empty() || text_.size() > 20 || text_.front() == '0')
            throw std::invalid_argument("invalid lookup ID");
        const auto end = text_.data() + text_.size();
        const auto parsed = std::from_chars(text_.data(),end,id_);
        if (parsed.ec != std::errc{} || parsed.ptr != end)
            throw std::invalid_argument("invalid lookup ID");
        after_ = query.contains("after") ? number(query.at("after"),100000) : 0;
    }

    void observe(std::uint64_t revision, const Json& row) {
        if (revision <= after_ || !matches(row)) return;
        ++count_;
        if (hits_.size() >= 128) return;
        Json hit{{"revision",revision}};
        for (const auto* key : {"event","parent","phase","entity","time_ns","outcome","trades"})
            hit[key] = row.at(key);
        hits_.push_back(std::move(hit));
    }

    Json take() {
        return {{"by",by_},{"id",text_},{"after",after_},{"count",count_},{"hits",std::move(hits_)}};
    }
};

} // namespace basalt::server::detail
