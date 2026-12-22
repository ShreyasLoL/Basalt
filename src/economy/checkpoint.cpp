#include "basalt/economy/checkpoint.hpp"
#include "basalt/persistence/checkpoint.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <limits>
#include <map>
#include <set>
#include <unordered_set>

namespace basalt::economy {
namespace {
using Json = nlohmann::json;
constexpr const char* format = "basalt-world-journal-v1";
Json parse_bounded_json(std::string_view text) {
    std::array<std::unordered_set<std::string>, 65> keys{};
    const auto callback = [&](int depth, Json::parse_event_t event, Json& value) {
        if (depth < 0 || depth > 64) throw std::invalid_argument("JSON nesting exceeds limit");
        if (event == Json::parse_event_t::object_start) keys[static_cast<std::size_t>(depth)].clear();
        if (event == Json::parse_event_t::key) {
            if (depth < 1 || !keys[static_cast<std::size_t>(depth - 1)].insert(value.get<std::string>()).second)
                throw std::invalid_argument("duplicate JSON key");
        }
        return true;
    };
    return Json::parse(text, callback);
}
std::uint64_t u64(const Json& value) {
    if (!value.is_number_unsigned() && (!value.is_number_integer() || value.get<std::int64_t>() < 0))
        throw std::invalid_argument("unsigned integer required");
    return value.get<std::uint64_t>();
}
std::int64_t i64(const Json& value) {
    if (!value.is_number_integer()) throw std::invalid_argument("integer required");
    if (value.is_number_unsigned() && value.get<std::uint64_t>() > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()))
        throw std::invalid_argument("integer overflow");
    return value.get<std::int64_t>();
}
std::uint32_t u32(const Json& value) {
    const auto n = u64(value);
    if (n > UINT32_MAX) throw std::invalid_argument("32-bit value overflow");
    return static_cast<std::uint32_t>(n);
}

EconomyPolicy parse_economy(const Json& j, bool trial) {
    if (!j.is_object() || j.size() != (trial ? 6U : 5U)) throw std::invalid_argument("economy policy");
    EconomyPolicy p{u64(j.at("household")), u32(j.at("period_steps")),
        u32(j.at("failure_periods")), u32(j.at("publication_steps"))};
    if (trial) {
        const auto& x = j.at("trial");
        if (!x.is_object() || x.size() != 10 || !x.at("rotate").is_boolean())
            throw std::invalid_argument("trial policy");
        p.trial = {u32(x.at("bonus_bps")), x.at("rotate").get<bool>(), u64(x.at("firm")),
            u32(x.at("start")), u32(x.at("periods")), u32(x.at("capacity_bps")),
            u32(x.at("demand_bps")), u32(x.at("overhead_bps")), u32(x.at("pause_step")), u32(x.at("pause_steps"))};
    }
    const auto& firms = j.at("firms");
    if (!firms.is_array() || firms.size() > 64) throw std::invalid_argument("firms");
    for (const auto& f : firms) {
        if (!f.is_array() || f.size() != 9) throw std::invalid_argument("firm policy");
        p.firms.push_back({u64(f[0]), u64(f[1]), u64(f[2]), u32(f[3]), u32(f[4]),
            u32(f[5]), u32(f[6]), u32(f[7]), u32(f[8])});
    }
    return p;
}

GenesisConfig parse_genesis(const Json& j) {
        GenesisConfig g;
        const auto version = u64(j.at("version"));
        const auto decimals = u64(j.at("currency_decimals"));
        if (version > UINT32_MAX || decimals > UINT32_MAX) throw std::invalid_argument("metadata overflow");
        g.version = static_cast<std::uint32_t>(version);
        if (g.version >= 7) g.economy = parse_economy(j.at("economy"), g.version == 8);
        else if (j.contains("economy")) throw std::invalid_argument("economy requires version 7");
        if (g.version >= 6) {
            const auto fee = u64(j.at("buyer_fee_bps"));
            if (fee > UINT32_MAX) throw std::invalid_argument("fee overflow");
            g.buyer_fee_bps = static_cast<std::uint32_t>(fee);
            g.fee_recipient_participant_id = u64(j.at("fee_recipient_participant_id"));
        } else if (j.contains("buyer_fee_bps") || j.contains("fee_recipient_participant_id")) {
            throw std::invalid_argument("fee configuration requires genesis version 6");
        }
        g.world_id = j.at("world_id").get<std::string>();
        g.seed = u64(j.at("seed")); g.start_time_ns = i64(j.at("start_time_ns"));
        g.currency = j.at("currency").get<std::string>(); g.currency_decimals = static_cast<std::uint32_t>(decimals);
        g.issued_cash = i64(j.at("issued_cash")); g.instrument_id = u64(j.at("instrument_id"));
        g.asset_symbol = j.at("asset_symbol").get<std::string>(); g.tick_size = i64(j.at("tick_size"));
        g.issued_assets = u64(j.at("issued_assets"));
        if (j.contains("scenario_name")) g.scenario_name = j.at("scenario_name").get<std::string>();
        if (j.contains("autonomous_demo")) g.autonomous_demo = j.at("autonomous_demo").get<bool>();
        if (j.contains("participant_model_version")) {
            const auto model = u64(j.at("participant_model_version"));
            if (model > UINT32_MAX) throw std::invalid_argument("participant model overflow");
            g.participant_model_version = static_cast<std::uint32_t>(model);
        }
        if (j.contains("participants")) {
            const auto& participants = j.at("participants");
            if (!participants.is_array() || participants.size() > 10000) throw std::invalid_argument("participants");
            for (const auto& p : participants) {
                if (!p.is_array() || (g.version >= 7 ? p.size() != 13 : p.size() < 5 || p.size() > 7))
                    throw std::invalid_argument("participant");
                const auto interval = u64(p[1]), phase = u64(p[2]), reference = u64(p[3]);
                if (interval > UINT32_MAX || phase > UINT32_MAX || reference > UINT32_MAX)
                    throw std::invalid_argument("participant overflow");
                const auto strategy = p.size() >= 6 ? u64(p[5]) : 0;
                if (strategy > (g.version >= 7 ? 7U : 5U)) throw std::invalid_argument("participant strategy");
                g.participants.push_back({u64(p[0]), static_cast<std::uint32_t>(interval),
                    static_cast<std::uint32_t>(phase), static_cast<std::uint32_t>(reference), u64(p[4]),
                    static_cast<ParticipantStrategy>(strategy), p.size() >= 7 ? u64(p[6]) : 0});
                if (g.version >= 7) g.participants.back().mandate = {
                    u32(p[7]), u32(p[8]), u32(p[9]), u32(p[10]), u32(p[11]), p[12].get<bool>()};
            }
        }
        if (j.contains("additional_instruments")) {
            const auto& instruments = j.at("additional_instruments");
            if (!instruments.is_array() || instruments.size() > 256) throw std::invalid_argument("instruments");
            std::size_t total_allocations = 0;
            for (const auto& item : instruments) {
                InstrumentGenesis instrument;
                instrument.instrument_id = u64(item.at("instrument_id"));
                instrument.symbol = item.at("symbol").get<std::string>();
                instrument.tick_size = i64(item.at("tick_size"));
                instrument.issued_assets = u64(item.at("issued_assets"));
                const auto& holdings = item.at("allocations");
                if (!holdings.is_array() || holdings.size() > 10000 ||
                    holdings.size() > 1'000'000 - total_allocations) throw std::invalid_argument("asset allocations");
                total_allocations += holdings.size();
                for (const auto& a : holdings) {
                    if (!a.is_array() || a.size() != 2) throw std::invalid_argument("asset allocation");
                    instrument.allocations.push_back({u64(a[0]), u64(a[1])});
                }
                g.additional_instruments.push_back(std::move(instrument));
            }
        }
        if (j.contains("companies")) {
            const auto& companies = j.at("companies");
            if (!companies.is_array() || companies.size() > 257) throw std::invalid_argument("companies");
            for (const auto& company : companies) {
                if (!company.is_array() || company.size() != 5) throw std::invalid_argument("company");
                const auto fundamental = u64(company[4]);
                if (fundamental > UINT32_MAX) throw std::invalid_argument("company fundamental");
                g.companies.push_back({u64(company[0]), company[1].get<std::string>(), company[2].get<std::string>(),
                                       u64(company[3]), static_cast<std::uint32_t>(fundamental)});
            }
        }
        if (j.contains("indices")) {
            const auto& indices = j.at("indices");
            if (!indices.is_array() || indices.size() > 256) throw std::invalid_argument("indices");
            for (const auto& index : indices) {
                if (!index.is_array() || index.size() != 4 || !index[3].is_array() || index[3].size() > 257)
                    throw std::invalid_argument("index");
                IndexGenesis item{u64(index[0]), index[1].get<std::string>(), u64(index[2]), {}};
                for (const auto& company : index[3]) item.company_ids.push_back(u64(company));
                g.indices.push_back(std::move(item));
            }
        }
        if (j.contains("events")) {
            const auto& events = j.at("events");
            if (!events.is_array() || events.size() > 1024) throw std::invalid_argument("events");
            for (const auto& event : events) {
                if (!event.is_array() || (event.size() != 6 && event.size() != 8)) throw std::invalid_argument("event");
                const auto delta = i64(event[5]);
                if (delta < -1000 || delta > 1000) throw std::invalid_argument("event delta");
                const auto cadence = event.size() == 8 ? u64(event[6]) : 1;
                const auto jitter = event.size() == 8 ? u64(event[7]) : 0;
                if (cadence < 1 || cadence > 16 || jitter > 100) throw std::invalid_argument("event parameters");
                g.events.push_back({u64(event[0]), event[1].get<std::string>(), u64(event[2]),
                    u64(event[3]), u64(event[4]), static_cast<std::int32_t>(delta),
                    static_cast<std::uint32_t>(cadence), static_cast<std::uint32_t>(jitter)});
            }
        }
        const auto& allocations = j.at("allocations");
        if (!allocations.is_array() || allocations.size() > 10000) throw std::invalid_argument("allocations");
        for (const auto& a : allocations) {
            if (!a.is_array() || a.size() != 3) throw std::invalid_argument("allocation");
            g.allocations.push_back({u64(a[0]), i64(a[1]), u64(a[2])});
        }
        return g;
}

}
common::Result<GenesisConfig> parse_genesis_json(std::string_view text) {
    using Result = common::Result<GenesisConfig>;
    if (text.empty() || text.size() > 4U * 1024U * 1024U)
        return Result::failure({"GENESIS_INVALID", "Genesis JSON is empty or exceeds 4 MiB"});
    try {
        const auto j = parse_bounded_json(text);
        if (!j.is_object()) throw std::invalid_argument("genesis object required");
        static const std::set<std::string> allowed{"version", "world_id", "seed", "start_time_ns", "currency", "currency_decimals", "issued_cash", "instrument_id", "asset_symbol", "tick_size", "issued_assets", "allocations", "autonomous_demo", "participant_model_version", "participants", "additional_instruments", "companies", "indices", "events", "scenario_name", "buyer_fee_bps", "fee_recipient_participant_id"};
        for (auto it = j.begin(); it != j.end(); ++it)
            if (!allowed.contains(it.key()) && it.key() != "economy") throw std::invalid_argument("unknown genesis field");
        if (j.contains("additional_instruments") && j.at("additional_instruments").is_array()) {
            static const std::set<std::string> instrument_allowed{"instrument_id", "symbol", "tick_size", "issued_assets", "allocations"};
            for (const auto& instrument : j.at("additional_instruments")) {
                if (!instrument.is_object()) throw std::invalid_argument("instrument object required");
                for (auto it = instrument.begin(); it != instrument.end(); ++it)
                    if (!instrument_allowed.contains(it.key())) throw std::invalid_argument("unknown instrument field");
            }
        }
        auto config = parse_genesis(j);
        auto world = World::create(config);
        if (!world) return Result::failure(world.error());
        return Result::success(std::move(config));
    } catch (const std::exception&) {
        return Result::failure({"GENESIS_INVALID", "Genesis JSON is invalid"});
    }
}
static Json encode_genesis(const GenesisConfig& g) {
    Json allocations = Json::array(), participants = Json::array(), instruments = Json::array(), companies = Json::array(), indices = Json::array(), events = Json::array();
    for (const auto& event : g.events) events.push_back({event.event_id, event.name, event.instrument_id, event.start_step, event.duration_steps, event.reference_delta_ticks, event.cadence_multiplier, event.jitter_ticks});
    for (const auto& index : g.indices) indices.push_back({index.index_id, index.name, index.base_value, index.company_ids});
    for (const auto& company : g.companies) companies.push_back({company.company_id, company.name, company.sector, company.instrument_id, company.fundamental_ticks});
    for (const auto& instrument : g.additional_instruments) {
        Json holdings = Json::array();
        for (const auto& a : instrument.allocations) holdings.push_back({a.participant_id, a.quantity});
        instruments.push_back({{"instrument_id", instrument.instrument_id}, {"symbol", instrument.symbol},
            {"tick_size", instrument.tick_size}, {"issued_assets", instrument.issued_assets}, {"allocations", std::move(holdings)}});
    }
    for (const auto& p : g.participants) {
        Json participant = {p.participant_id, p.interval_steps, p.phase, p.reference_ticks, p.inventory_limit, static_cast<unsigned>(p.strategy)};
        if (g.version >= 7) {
            const auto& m = p.mandate;
            participant.insert(participant.end(), {p.instrument_id, m.risk_bps, m.horizon,
                m.decision_steps, m.feed_steps, m.sensitivity, m.reports});
        } else if (p.instrument_id != 0) participant.push_back(p.instrument_id);
        participants.push_back(std::move(participant));
    }
    for (const auto& a : g.allocations) allocations.push_back({a.participant_id, a.cash, a.asset_quantity});
    Json result{{"version", g.version}, {"world_id", g.world_id}, {"seed", g.seed},
        {"start_time_ns", g.start_time_ns}, {"currency", g.currency}, {"currency_decimals", g.currency_decimals},
        {"issued_cash", g.issued_cash}, {"instrument_id", g.instrument_id}, {"asset_symbol", g.asset_symbol},
        {"tick_size", g.tick_size}, {"issued_assets", g.issued_assets}, {"allocations", std::move(allocations)},
        {"autonomous_demo", g.autonomous_demo}, {"participant_model_version", g.participant_model_version},
        {"participants", std::move(participants)}, {"additional_instruments", std::move(instruments)}, {"companies", std::move(companies)}, {"indices", std::move(indices)}, {"events", std::move(events)}, {"scenario_name", g.scenario_name}};
    if (g.version >= 7) {
        const auto& p = g.economy;
        Json firms = Json::array();
        for (const auto& f : p.firms)
            firms.push_back({f.company_id, f.treasury, f.supplier, f.capacity, f.demand,
                f.price, f.unit_wage, f.overhead, f.dividend_bps});
        result["economy"] = {{"household", p.household}, {"period_steps", p.period_steps},
            {"failure_periods", p.failure_periods}, {"publication_steps", p.publication_steps},
            {"firms", std::move(firms)}};
        if (g.version == 8) {
            const auto& x = p.trial;
            result["economy"]["trial"] = {{"bonus_bps",x.bonus_bps},{"rotate",x.rotate},
                {"firm",x.firm},{"start",x.start},{"periods",x.periods},{"capacity_bps",x.capacity_bps},
                {"demand_bps",x.demand_bps},{"overhead_bps",x.overhead_bps},
                {"pause_step",x.pause_step},{"pause_steps",x.pause_steps}};
        }
    }
    if (g.version >= 6) {
        result["buyer_fee_bps"] = g.buyer_fee_bps;
        result["fee_recipient_participant_id"] = g.fee_recipient_participant_id;
    }
    return result;
}
std::string serialize_genesis_json(const GenesisConfig& config) { return encode_genesis(config).dump(); }

namespace {
bool check_ownership_bounds(const WorldState& state) {
    constexpr std::size_t max_positions = 1'000'000;
    if (state.version != 1 || state.genesis.allocations.size() > 10000 || state.genesis.additional_instruments.size() > 256 ||
        state.accounts.size() > 10000 || state.reservations.size() > ExchangeWorld::accepted_order_capacity) return false;
    std::size_t total_positions = 0;
    for (const auto& [id, account] : state.accounts) {
        (void)id;
        if (account.additional_assets.size() > max_positions - total_positions) return false;
        total_positions += account.additional_assets.size();
    }
    return true;
}

Json encode_ownership_json(const WorldState& state) {
    Json accounts = Json::array(), reservations = Json::array();
    for (const auto& [id, account] : state.accounts) {
        Json positions = Json::array();
        for (const auto& [instrument, position] : account.additional_assets)
            positions.push_back({instrument, position.quantity, position.reserved});
        accounts.push_back({id, account.participant_id, account.cash, account.asset_quantity,
            account.reserved_cash, account.reserved_assets, std::move(positions)});
    }
    for (const auto& [id, reservation] : state.reservations)
        reservations.push_back({id, reservation.participant_id, reservation.cash, reservation.assets, reservation.instrument_id});
    return Json{{"schema_version", 1}, {"genesis", encode_genesis(state.genesis)},
        {"accounts", std::move(accounts)}, {"reservations", std::move(reservations)}};
}

common::Result<WorldState> decode_ownership_json(const Json& document, bool validate) {
    using Result = common::Result<WorldState>;
    const auto invalid = [] { return Result::failure({"OWNERSHIP_IMAGE_INVALID", "Ownership image is invalid or exceeds its bounds"}); };
    constexpr std::size_t max_positions = 1'000'000;
    if (!document.is_object() || document.size() != 4 || u64(document.at("schema_version")) != 1) return invalid();
    WorldState state{};
    state.genesis = parse_genesis(document.at("genesis"));
    if (encode_genesis(state.genesis) != document.at("genesis")) return invalid();
    const auto& accounts = document.at("accounts");
    const auto& reservations = document.at("reservations");
    if (!accounts.is_array() || accounts.size() > 10000 || !reservations.is_array() ||
        reservations.size() > ExchangeWorld::accepted_order_capacity) return invalid();
    std::size_t total_positions = 0;
    for (const auto& item : accounts) {
        if (!item.is_array() || item.size() != 7 || !item[6].is_array() ||
            item[6].size() > max_positions - total_positions) return invalid();
        total_positions += item[6].size();
        Account account{u64(item[1]), i64(item[2]), u64(item[3]), i64(item[4]), u64(item[5])};
        for (const auto& position : item[6]) {
            if (!position.is_array() || position.size() != 3 ||
                !account.additional_assets.emplace(u64(position[0]), AssetPosition{u64(position[1]), u64(position[2])}).second) return invalid();
        }
        if (!state.accounts.emplace(u64(item[0]), std::move(account)).second) return invalid();
    }
    for (const auto& item : reservations) {
        if (!item.is_array() || item.size() != 5 ||
            !state.reservations.emplace(u64(item[0]), Reservation{u64(item[1]), i64(item[2]), u64(item[3]), u64(item[4])}).second) return invalid();
    }
    if (validate && !World::restore_state(state)) return invalid();
    return Result::success(std::move(state));
}

bool check_engine_bounds(const MultiInstrumentState& state) {
    constexpr std::size_t max_items = 1'000'000;
    return state.version == 1 && state.instruments.size() <= max_items && state.resting_orders.size() <= max_items &&
        state.stop_orders.size() <= max_items - state.resting_orders.size();
}

Json encode_engine_json(const MultiInstrumentState& state) {
    const auto request = [](const AdvancedOrderRequest& value) {
        return Json::array({value.id, value.instrument_id, static_cast<unsigned>(value.side), static_cast<unsigned>(value.type),
            value.price, value.stop_price, value.quantity, value.account_id, value.participant_id, static_cast<unsigned>(value.stp_policy)});
    };
    Json resting = Json::array(), stops = Json::array();
    for (const auto& item : state.resting_orders) resting.push_back({request(item.request), item.remaining_quantity, item.sequence});
    for (const auto& item : state.stop_orders) stops.push_back({request(item.request), item.sequence});
    return Json{{"schema_version", 1}, {"next_sequence", state.next_sequence}, {"next_trade_id", state.next_trade_id},
        {"logical_time", state.logical_time}, {"instruments", state.instruments},
        {"resting_orders", std::move(resting)}, {"stop_orders", std::move(stops)}};
}

common::Result<MultiInstrumentState> decode_engine_json(const Json& document, bool validate) {
    using Result = common::Result<MultiInstrumentState>;
    const auto invalid = [] { return Result::failure({"ENGINE_IMAGE_INVALID", "Matching engine image is invalid or exceeds its bounds"}); };
    constexpr std::size_t max_items = 1'000'000;
    if (!document.is_object() || document.size() != 7 || u64(document.at("schema_version")) != 1) return invalid();
    MultiInstrumentState state{};
    state.next_sequence = u64(document.at("next_sequence"));
    state.next_trade_id = u64(document.at("next_trade_id"));
    state.logical_time = u64(document.at("logical_time"));
    const auto& instruments = document.at("instruments");
    const auto& resting = document.at("resting_orders");
    const auto& stops = document.at("stop_orders");
    if (!instruments.is_array() || instruments.size() > max_items || !resting.is_array() || resting.size() > max_items ||
        !stops.is_array() || stops.size() > max_items - resting.size()) return invalid();
    state.instruments.reserve(instruments.size());
    for (const auto& instrument : instruments) state.instruments.push_back(u64(instrument));
    const auto request = [](const Json& item) {
        if (!item.is_array() || item.size() != 10) throw std::invalid_argument("engine request");
        const auto side = u64(item[2]), type = u64(item[3]), policy = u64(item[9]);
        if (side > 1 || type > 6 || policy > 2) throw std::invalid_argument("engine enum");
        return AdvancedOrderRequest{u64(item[0]), u64(item[1]), static_cast<Side>(side), static_cast<AdvancedOrderType>(type),
            i64(item[4]), i64(item[5]), u64(item[6]), item[7].get<std::string>(), item[8].get<std::string>(), static_cast<STPPolicy>(policy)};
    };
    state.resting_orders.reserve(resting.size());
    for (const auto& item : resting) {
        if (!item.is_array() || item.size() != 3) return invalid();
        state.resting_orders.push_back({request(item[0]), u64(item[1]), u64(item[2])});
    }
    state.stop_orders.reserve(stops.size());
    for (const auto& item : stops) {
        if (!item.is_array() || item.size() != 2) return invalid();
        state.stop_orders.push_back({request(item[0]), u64(item[1])});
    }
    if (validate) {
        MultiInstrumentEngine validation;
        if (!validation.restore_state(state)) return invalid();
    }
    return Result::success(std::move(state));
}
}

common::Result<std::string> serialize_ownership_state_json(const WorldState& state) {
    using Result = common::Result<std::string>;
    const auto invalid = [] { return Result::failure({"OWNERSHIP_IMAGE_INVALID", "Ownership image is invalid or exceeds its bounds"}); };
    if (!check_ownership_bounds(state) || !World::restore_state(state)) return invalid();
    try {
        auto bytes = encode_ownership_json(state).dump();
        if (bytes.size() > 128U * 1024U * 1024U) return invalid();
        return Result::success(std::move(bytes));
    } catch (const std::exception&) { return invalid(); }
}

common::Result<WorldState> parse_ownership_state_json(std::string_view text) {
    using Result = common::Result<WorldState>;
    const auto invalid = [] { return Result::failure({"OWNERSHIP_IMAGE_INVALID", "Ownership image is invalid or exceeds its bounds"}); };
    if (text.empty() || text.size() > 128U * 1024U * 1024U) return invalid();
    try {
        return decode_ownership_json(parse_bounded_json(text), true);
    } catch (const std::exception&) { return invalid(); }
}

common::Result<std::string> serialize_engine_state_json(const MultiInstrumentState& state) {
    using Result = common::Result<std::string>;
    const auto invalid = [] { return Result::failure({"ENGINE_IMAGE_INVALID", "Matching engine image is invalid or exceeds its bounds"}); };
    if (!check_engine_bounds(state)) return invalid();
    MultiInstrumentEngine validation;
    if (!validation.restore_state(state)) return invalid();
    try {
        auto bytes = encode_engine_json(state).dump();
        if (bytes.size() > 128U * 1024U * 1024U) return invalid();
        return Result::success(std::move(bytes));
    } catch (const std::exception&) { return invalid(); }
}

common::Result<MultiInstrumentState> parse_engine_state_json(std::string_view text) {
    using Result = common::Result<MultiInstrumentState>;
    const auto invalid = [] { return Result::failure({"ENGINE_IMAGE_INVALID", "Matching engine image is invalid or exceeds its bounds"}); };
    if (text.empty() || text.size() > 128U * 1024U * 1024U) return invalid();
    try {
        return decode_engine_json(parse_bounded_json(text), true);
    } catch (const std::exception&) { return invalid(); }
}

namespace {
Json encode_image_trade(const InstrumentTrade& t) {
    const auto& v = t.trade;
    return Json::array({t.instrument_id, v.trade_id, v.buy_order_id, v.sell_order_id, v.aggressor_order_id,
        v.resting_order_id, static_cast<unsigned>(v.aggressor_side), v.price, v.quantity, v.sequence, v.timestamp_ns,
        t.buyer_account_id, t.seller_account_id, t.buyer_participant_id, t.seller_participant_id,
        t.buyer_fee_minor, t.fee_recipient_participant_id});
}
InstrumentTrade decode_image_trade(const Json& j) {
    if (!j.is_array() || j.size() != 17 || u64(j[6]) > 1) throw std::invalid_argument("trade");
    InstrumentTrade t;
    t.instrument_id = u64(j[0]);
    t.trade = {u64(j[1]), u64(j[2]), u64(j[3]), u64(j[4]), u64(j[5]), static_cast<Side>(u64(j[6])),
               i64(j[7]), u64(j[8]), u64(j[9]), u64(j[10])};
    t.buyer_account_id = j[11].get<std::string>(); t.seller_account_id = j[12].get<std::string>();
    t.buyer_participant_id = j[13].get<std::string>(); t.seller_participant_id = j[14].get<std::string>();
    t.buyer_fee_minor = i64(j[15]); t.fee_recipient_participant_id = u64(j[16]);
    return t;
}
bool valid_exchange_image(const ExchangeState& state) {
    auto initial = World::create(state.ownership.genesis);
    if (!initial) return false;
    ExchangeWorld candidate(std::move(initial.value()));
    return static_cast<bool>(candidate.restore_state(state));
}
Json image_optional(const std::optional<std::uint64_t>& v) { return v ? Json(*v) : Json(nullptr); }
std::optional<std::uint64_t> image_optional_u64(const Json& v) { return v.is_null() ? std::nullopt : std::optional<std::uint64_t>(u64(v)); }
}

namespace {
common::Result<Json> encode_exchange_json(const ExchangeState& state, bool validate) {
    using Result = common::Result<Json>;
    const auto invalid = [] { return Result::failure({"EXCHANGE_IMAGE_INVALID", "Exchange image is invalid or exceeds its bounds"}); };
    if (state.receipts.size() > ExchangeWorld::accepted_order_capacity) return invalid();
    if (validate && !valid_exchange_image(state)) return invalid();
    WorldState opening{1, state.ownership.genesis, state.opening_accounts, {}};
    if (!check_ownership_bounds(state.ownership) || !check_ownership_bounds(opening) || !check_engine_bounds(state.engine))
        return invalid();
    Json receipts = Json::array(), trades = Json::array(), totals = Json::array(), bars = Json::array();
    for (const auto& [id, r] : state.receipts) {
        Json executions = Json::array(), cancellations = Json::array();
        for (const auto& t : r.result.trades) executions.push_back(encode_image_trade(t));
        for (const auto& c : r.result.stp_cancellations) cancellations.push_back({c.order_id, c.incoming, c.event_sequence});
        const auto& v = r.result;
        Json result = Json::array({v.instrument_id, v.order_id, static_cast<unsigned>(v.status), v.initial_quantity,
            v.filled_quantity, v.remaining_quantity, v.sequence, std::move(executions), std::move(cancellations), v.message});
        receipts.push_back({id, r.participant, static_cast<unsigned>(r.side), r.price, r.quantity, std::move(result),
            r.instrument_id, r.cumulative_filled, static_cast<unsigned>(r.current_status), r.accepted_revision,
            r.autonomous, r.immediate, r.cumulative_buyer_fee_minor});
    }
    for (const auto& [id, history] : state.trades) {
        Json entries = Json::array(); for (const auto& t : history) entries.push_back(encode_image_trade(t));
        trades.push_back({id, std::move(entries)});
    }
    for (const auto& [id, v] : state.totals) totals.push_back({id, image_optional(v.execution_count), image_optional(v.volume), image_optional(v.notional_minor), image_optional(v.buyer_fees_minor)});
    for (const auto& [id, history] : state.bars) {
        Json entries = Json::array();
        for (const auto& b : history) entries.push_back({b.start_ns, b.open, b.high, b.low, b.close, b.volume, b.trade_count});
        bars.push_back({id, std::move(entries)});
    }
    Json document{{"schema_version", state.version}, {"ownership", encode_ownership_json(state.ownership)},
        {"opening", encode_ownership_json(opening)}, {"engine", encode_engine_json(state.engine)},
        {"receipts", std::move(receipts)}, {"trades", std::move(trades)}, {"totals", std::move(totals)},
        {"trades_truncated", state.trades_truncated}, {"bars", std::move(bars)}, {"bars_truncated", state.bars_truncated}};
    if (state.version == 2) document["completed_periods"] = state.completed_periods;
    return Result::success(std::move(document));
}

common::Result<ExchangeState> decode_exchange_json(const Json& j, bool validate) {
    using Result = common::Result<ExchangeState>;
    const auto invalid = [] { return Result::failure({"EXCHANGE_IMAGE_INVALID", "Exchange image is invalid or exceeds its bounds"}); };
    if (!j.is_object()) return invalid();
    const auto schema = u32(j.at("schema_version"));
    if ((schema != 1 && schema != 2) || j.size() != (schema == 2 ? 11 : 10)) return invalid();
    auto ownership = decode_ownership_json(j.at("ownership"), false);
    auto opening = decode_ownership_json(j.at("opening"), false);
    auto engine = decode_engine_json(j.at("engine"), false);
    if (!ownership || !opening || !engine || !opening.value().reservations.empty() ||
        opening.value().genesis != ownership.value().genesis) return invalid();
    ExchangeState state;
    state.version = schema;
    if (schema == 2) state.completed_periods = u64(j.at("completed_periods"));
    state.ownership = std::move(ownership.value()); state.opening_accounts = std::move(opening.value().accounts);
    state.engine = std::move(engine.value());
    const auto& receipts = j.at("receipts");
    if (!receipts.is_array() || receipts.size() > ExchangeWorld::accepted_order_capacity) return invalid();
    std::size_t executions_count = 0, cancellations_count = 0;
    for (const auto& x : receipts) {
        if (!x.is_array() || x.size() != 13 || u64(x[2]) > 1 || u64(x[8]) > 4) return invalid();
        const auto& v = x[5];
        if (!v.is_array() || v.size() != 10 || u64(v[2]) > 4 || !v[7].is_array() || !v[8].is_array() ||
            v[7].size() > 200000 - executions_count || v[8].size() > 200000 - cancellations_count) return invalid();
        executions_count += v[7].size(); cancellations_count += v[8].size();
        OrderReceipt r;
        r.participant = u64(x[1]); r.side = static_cast<Side>(u64(x[2])); r.price = i64(x[3]); r.quantity = u64(x[4]);
        r.instrument_id = u64(x[6]); r.cumulative_filled = u64(x[7]); r.current_status = static_cast<OrderStatus>(u64(x[8]));
        r.accepted_revision = u64(x[9]); r.autonomous = x[10].get<bool>(); r.immediate = x[11].get<bool>(); r.cumulative_buyer_fee_minor = u64(x[12]);
        r.result.instrument_id = u64(v[0]); r.result.order_id = u64(v[1]); r.result.status = static_cast<OrderStatus>(u64(v[2]));
        r.result.initial_quantity = u64(v[3]); r.result.filled_quantity = u64(v[4]); r.result.remaining_quantity = u64(v[5]); r.result.sequence = u64(v[6]);
        for (const auto& t : v[7]) r.result.trades.push_back(decode_image_trade(t));
        for (const auto& c : v[8]) {
            if (!c.is_array() || c.size() != 3) return invalid();
            r.result.stp_cancellations.push_back({u64(c[0]), c[1].get<bool>(), u64(c[2])});
        }
        r.result.message = v[9].get<std::string>();
        if (!state.receipts.emplace(u64(x[0]), std::move(r)).second) return invalid();
    }
    const auto& trades = j.at("trades"); const auto& totals = j.at("totals"); const auto& bars = j.at("bars");
    if (!trades.is_array() || trades.size() > 257 || !totals.is_array() || totals.size() > 257 || !bars.is_array() || bars.size() > 257) return invalid();
    for (const auto& x : trades) {
        if (!x.is_array() || x.size() != 2 || !x[1].is_array() || x[1].size() > 1000) return invalid();
        std::deque<InstrumentTrade> history; for (const auto& t : x[1]) history.push_back(decode_image_trade(t));
        if (!state.trades.emplace(u64(x[0]), std::move(history)).second) return invalid();
    }
    for (const auto& x : totals) {
        if (!x.is_array() || x.size() != 5 || !state.totals.emplace(u64(x[0]), MarketTotals{image_optional_u64(x[1]), image_optional_u64(x[2]), image_optional_u64(x[3]), image_optional_u64(x[4])}).second) return invalid();
    }
    for (const auto& x : bars) {
        if (!x.is_array() || x.size() != 2 || !x[1].is_array() || x[1].size() > 1000) return invalid();
        std::deque<TradeBar> history;
        for (const auto& b : x[1]) {
            if (!b.is_array() || b.size() != 7) return invalid();
            history.push_back({u64(b[0]), i64(b[1]), i64(b[2]), i64(b[3]), i64(b[4]), u64(b[5]), u64(b[6])});
        }
        if (!state.bars.emplace(u64(x[0]), std::move(history)).second) return invalid();
    }
    const auto read_set = [](const Json& array, std::set<std::uint64_t>& target) {
        if (!array.is_array() || array.size() > 257) throw std::invalid_argument("truncation set");
        for (const auto& id : array) if (!target.insert(u64(id)).second) throw std::invalid_argument("duplicate id");
    };
    read_set(j.at("trades_truncated"), state.trades_truncated); read_set(j.at("bars_truncated"), state.bars_truncated);
    if (validate && !valid_exchange_image(state)) return invalid();
    return Result::success(std::move(state));
}

common::Result<RuntimeStateImage> decode_runtime_json(const Json& j, bool validate) {
    using Result = common::Result<RuntimeStateImage>;
    const auto invalid = [] { return Result::failure({"RUNTIME_IMAGE_INVALID", "Runtime image is invalid or exceeds its bounds"}); };
    if (!j.is_object() || j.size() != 4 || u64(j.at("schema_version")) != 1) return invalid();
    auto exchange = decode_exchange_json(j.at("exchange"), false);
    if (!exchange) return invalid();
    RuntimeStateImage state{1, u64(j.at("revision")), i64(j.at("virtual_time_ns")), std::move(exchange.value())};
    if (validate && !WorldRuntime::restore_state_image(state)) return invalid();
    return Result::success(std::move(state));
}
}

common::Result<std::string> serialize_exchange_state_json(const ExchangeState& state) {
    using Result = common::Result<std::string>;
    const auto invalid = [] { return Result::failure({"EXCHANGE_IMAGE_INVALID", "Exchange image is invalid or exceeds its bounds"}); };
    try {
        auto document = encode_exchange_json(state, true);
        if (!document) return Result::failure(document.error());
        auto bytes = document.value().dump();
        if (bytes.size() > 128U * 1024U * 1024U) return invalid();
        return Result::success(std::move(bytes));
    } catch (const std::exception&) { return invalid(); }
}

common::Result<ExchangeState> parse_exchange_state_json(std::string_view text) {
    using Result = common::Result<ExchangeState>;
    const auto invalid = [] { return Result::failure({"EXCHANGE_IMAGE_INVALID", "Exchange image is invalid or exceeds its bounds"}); };
    if (text.empty() || text.size() > 128U * 1024U * 1024U) return invalid();
    try {
        return decode_exchange_json(parse_bounded_json(text), true);
    } catch (const std::exception&) { return invalid(); }
}

common::Result<std::string> serialize_runtime_state_json(const RuntimeStateImage& state) {
    using Result = common::Result<std::string>;
    const auto invalid = [] { return Result::failure({"RUNTIME_IMAGE_INVALID", "Runtime image is invalid or exceeds its bounds"}); };
    if (!WorldRuntime::restore_state_image(state)) return invalid();
    try {
        auto exchange = encode_exchange_json(state.exchange, false);
        if (!exchange) return invalid();
        auto bytes = Json{{"schema_version", 1}, {"revision", state.revision}, {"virtual_time_ns", state.virtual_time_ns},
                          {"exchange", std::move(exchange.value())}}.dump();
        if (bytes.size() > 128U * 1024U * 1024U) return invalid();
        return Result::success(std::move(bytes));
    } catch (const std::exception&) { return invalid(); }
}

common::Result<RuntimeStateImage> parse_runtime_state_json(std::string_view text) {
    using Result = common::Result<RuntimeStateImage>;
    const auto invalid = [] { return Result::failure({"RUNTIME_IMAGE_INVALID", "Runtime image is invalid or exceeds its bounds"}); };
    if (text.empty() || text.size() > 128U * 1024U * 1024U) return invalid();
    try {
        return decode_runtime_json(parse_bounded_json(text), true);
    } catch (const std::exception&) { return invalid(); }
}

common::Result<void> save_checkpoint(const WorldRuntime& world, const std::filesystem::path& path) {
    CheckpointWriteCache cache;
    return save_checkpoint(world, path, cache);
}
common::Result<void> save_checkpoint(const WorldRuntime& world, const std::filesystem::path& path, CheckpointWriteCache& cache) {
    auto checkpoint = cache.build(world.journal());
    if (!checkpoint) return common::Result<void>::failure(checkpoint.error());
    return persistence::CheckpointStore(path).save(checkpoint.value());
}

common::Result<CheckpointExport> WorldRuntime::export_checkpoint() const {
    CheckpointWriteCache cache;
    auto checkpoint = cache.build(journal());
    if (!checkpoint) return common::Result<CheckpointExport>::failure(checkpoint.error());
    auto bytes = persistence::CheckpointStore::encode(checkpoint.value());
    if (!bytes) return common::Result<CheckpointExport>::failure(bytes.error());
    return common::Result<CheckpointExport>::success({std::move(bytes.value()), checkpoint.value().event_sequence, false});
}

common::Result<persistence::Checkpoint> CheckpointWriteCache::build(const WorldJournal& journal) {
    using Result = common::Result<persistence::Checkpoint>;
    const auto& g = journal.genesis;
    if (g.allocations.size() > 10000)
        return Result::failure({"WORLD_CHECKPOINT_SIZE", "Too many genesis allocations"});
    Json commands = Json::array();
    std::uint64_t sequence = journal.base ? journal.base->revision : 0;
    for (const auto& c : journal.commands) {
        sequence += c.repeat;
        if (c.kind == WorldCommandKind::Step) {
            commands.push_back({static_cast<int>(WorldCommandKind::Step), c.repeat});
            continue;
        }
        Json command = {static_cast<int>(c.kind), c.participant, c.id, static_cast<int>(c.side), c.price, c.quantity};
        if (c.instrument_id != 0) command.push_back(c.instrument_id);
        commands.push_back(std::move(command));
    }
    Json genesis = encode_genesis(g);
    const bool protected_orders = std::any_of(journal.commands.begin(), journal.commands.end(), [](const auto& command) {
        return command.kind == WorldCommandKind::SubmitProtected;
    });
    if (journal.base) {
        if (base_.lock() != journal.base) {
            auto base = serialize_runtime_state_json(*journal.base);
            if (!base) return Result::failure(base.error());
            encoded_ = std::move(base.value());
            base_ = journal.base;
        }
        // The cached bytes were produced by the bounded, validating image encoder.
        // Compose the JSON object directly to avoid reparsing an immutable image.
        const auto genesis_bytes = genesis.dump();
        const auto commands_bytes = commands.dump();
        constexpr std::string_view head = "{\"schema_version\":4,\"genesis\":";
        constexpr std::string_view mid = ",\"commands\":";
        constexpr std::string_view tail = ",\"base\":";
        constexpr std::size_t max_blob = 128U * 1024U * 1024U;
        const std::size_t prefix_size = head.size() + genesis_bytes.size() + mid.size() + commands_bytes.size() + tail.size();
        if (prefix_size >= max_blob || encoded_.size() > max_blob - prefix_size - 1)
            return Result::failure({"CHECKPOINT_SIZE", "Checkpoint state blob is outside the supported bounds"});
        std::string blob;
        blob.reserve(prefix_size + encoded_.size() + 1);
        blob.append(head).append(genesis_bytes).append(mid).append(commands_bytes).append(tail).append(encoded_).push_back('}');
        return Result::success({sequence, format, std::move(blob)});
    }
    return Result::success({sequence, format,
        Json{{"schema_version", protected_orders ? 3 : 2}, {"genesis", std::move(genesis)}, {"commands", std::move(commands)}}.dump()});
}
common::Result<std::unique_ptr<WorldRuntime>> load_checkpoint(const std::filesystem::path& path) {
    using Result = common::Result<std::unique_ptr<WorldRuntime>>;
    const auto stored = persistence::CheckpointStore(path).load();
    if (!stored) return Result::failure(stored.error());
    if (stored.value().state_hash != format) return Result::failure({"WORLD_CHECKPOINT_VERSION", "Unsupported world checkpoint format"});
    try {
        const auto document = parse_bounded_json(stored.value().state_blob);
        const auto schema = u64(document.at("schema_version"));
        if (schema != 1 && schema != 2 && schema != 3 && schema != 4) throw std::invalid_argument("schema");
        if (schema == 4 && (!document.is_object() || document.size() != 4)) throw std::invalid_argument("schema fields");
        const auto& j = document.at("genesis");
        auto g = parse_genesis(j);
        if (schema == 4 && encode_genesis(g) != j) throw std::invalid_argument("noncanonical genesis");
        const auto& commands = document.at("commands");
        if (!commands.is_array() || commands.size() > WorldRuntime::max_journal_entries ||
            stored.value().event_sequence > WorldRuntime::max_revision) throw std::invalid_argument("invalid bounds");
        WorldJournal journal{std::move(g), {}};
        std::uint64_t expanded = 0;
        std::unique_ptr<WorldRuntime> restored_base;
        if (schema == 4) {
            auto base = decode_runtime_json(document.at("base"), false);
            if (!base || !(journal.genesis == base.value().exchange.ownership.genesis))
                throw std::invalid_argument("base image");
            auto restored = WorldRuntime::restore_state_image(base.value());
            if (!restored) throw std::invalid_argument("base image");
            expanded = base.value().revision;
            restored_base = std::move(restored.value());
        }
        const auto tail_capacity = std::min<std::uint64_t>(WorldRuntime::max_commands, WorldRuntime::max_revision - expanded);
        std::uint64_t tail_count = 0;
        for (const auto& c : commands) {
            if (schema >= 2 && c.is_array() && c.size() == 2) {
                const auto count = u64(c[1]);
                if (u64(c[0]) != static_cast<std::uint64_t>(WorldCommandKind::Step) || count == 0 ||
                    count > tail_capacity - tail_count) throw std::invalid_argument("step run");
                WorldCommand step{WorldCommandKind::Step};
                step.repeat = count;
                journal.commands.push_back(step);
                expanded += count;
                tail_count += count;
                continue;
            }
            if (!c.is_array() || (c.size() != 6 && c.size() != 7) || tail_count >= tail_capacity) throw std::invalid_argument("command");
            const auto kind = u64(c[0]), side = u64(c[3]);
            if (kind > (schema >= 3 ? 3U : 2U) || side > 1 || (c.size() == 7 && ((kind != 0 && kind != 3) || u64(c[6]) == 0)))
                throw std::invalid_argument("enum or instrument");
            journal.commands.push_back({static_cast<WorldCommandKind>(kind), u64(c[1]), u64(c[2]),
                static_cast<Side>(side), i64(c[4]), u64(c[5]), c.size() == 7 ? u64(c[6]) : 0});
            ++expanded;
            ++tail_count;
        }
        if (stored.value().event_sequence != expanded) throw std::invalid_argument("sequence");
        if (!restored_base) return WorldRuntime::replay(journal);
        for (const auto& command : journal.commands) {
            for (std::uint64_t i = 0; i < command.repeat; ++i) {
                const auto previous_revision = restored_base->status().revision;
                bool accepted = false;
                switch (command.kind) {
                case WorldCommandKind::Submit:
                    accepted = static_cast<bool>(restored_base->submit_instrument(command.instrument_id, command.participant, command.id, command.side, command.price, command.quantity));
                    break;
                case WorldCommandKind::SubmitProtected:
                    accepted = static_cast<bool>(restored_base->submit_protected(command.instrument_id, command.participant, command.id, command.side, command.price, command.quantity));
                    break;
                case WorldCommandKind::Cancel:
                    accepted = static_cast<bool>(restored_base->cancel(command.participant, command.id));
                    break;
                case WorldCommandKind::Step:
                    accepted = static_cast<bool>(restored_base->step());
                    break;
                default: break;
                }
                if (!accepted || restored_base->status().revision != previous_revision + 1)
                    return Result::failure({"INVALID_JOURNAL", "World command did not produce exactly one committed transition"});
            }
        }
        return Result::success(std::move(restored_base));
    } catch (const std::exception&) {
        return Result::failure({"WORLD_CHECKPOINT_INVALID", "World checkpoint contents are invalid"});
    }
}
}
