#include "basalt/economy/checkpoint.hpp"
#include "basalt/persistence/checkpoint.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <limits>
#include <map>
#include <set>

namespace basalt::economy {
namespace {
using Json = nlohmann::json;
constexpr const char* format = "basalt-world-journal-v1";
Json parse_bounded_json(std::string_view text) {
    std::map<int, std::set<std::string>> keys;
    const auto callback = [&](int depth, Json::parse_event_t event, Json& value) {
        if (depth > 64) throw std::invalid_argument("JSON nesting exceeds limit");
        if (event == Json::parse_event_t::object_start) keys[depth].clear();
        if (event == Json::parse_event_t::key && !keys[depth - 1].insert(value.get<std::string>()).second)
            throw std::invalid_argument("duplicate JSON key");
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
GenesisConfig parse_genesis(const Json& j) {
        GenesisConfig g;
        const auto version = u64(j.at("version"));
        const auto decimals = u64(j.at("currency_decimals"));
        if (version > UINT32_MAX || decimals > UINT32_MAX) throw std::invalid_argument("metadata overflow");
        g.version = static_cast<std::uint32_t>(version);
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
                if (!p.is_array() || (p.size() != 5 && p.size() != 6 && p.size() != 7)) throw std::invalid_argument("participant");
                const auto interval = u64(p[1]), phase = u64(p[2]), reference = u64(p[3]);
                if (interval > UINT32_MAX || phase > UINT32_MAX || reference > UINT32_MAX)
                    throw std::invalid_argument("participant overflow");
                const auto strategy = p.size() >= 6 ? u64(p[5]) : 0;
                if (strategy > 5) throw std::invalid_argument("participant strategy");
                g.participants.push_back({u64(p[0]), static_cast<std::uint32_t>(interval),
                    static_cast<std::uint32_t>(phase), static_cast<std::uint32_t>(reference), u64(p[4]),
                    static_cast<ParticipantStrategy>(strategy), p.size() == 7 ? u64(p[6]) : 0});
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
            if (!allowed.contains(it.key())) throw std::invalid_argument("unknown genesis field");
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
        if (p.instrument_id != 0) participant.push_back(p.instrument_id);
        participants.push_back(std::move(participant));
    }
    for (const auto& a : g.allocations) allocations.push_back({a.participant_id, a.cash, a.asset_quantity});
    Json result{{"version", g.version}, {"world_id", g.world_id}, {"seed", g.seed},
        {"start_time_ns", g.start_time_ns}, {"currency", g.currency}, {"currency_decimals", g.currency_decimals},
        {"issued_cash", g.issued_cash}, {"instrument_id", g.instrument_id}, {"asset_symbol", g.asset_symbol},
        {"tick_size", g.tick_size}, {"issued_assets", g.issued_assets}, {"allocations", std::move(allocations)},
        {"autonomous_demo", g.autonomous_demo}, {"participant_model_version", g.participant_model_version},
        {"participants", std::move(participants)}, {"additional_instruments", std::move(instruments)}, {"companies", std::move(companies)}, {"indices", std::move(indices)}, {"events", std::move(events)}, {"scenario_name", g.scenario_name}};
    if (g.version >= 6) {
        result["buyer_fee_bps"] = g.buyer_fee_bps;
        result["fee_recipient_participant_id"] = g.fee_recipient_participant_id;
    }
    return result;
}
std::string serialize_genesis_json(const GenesisConfig& config) { return encode_genesis(config).dump(); }

common::Result<std::string> serialize_ownership_state_json(const WorldState& state) {
    using Result = common::Result<std::string>;
    const auto invalid = [] { return Result::failure({"OWNERSHIP_IMAGE_INVALID", "Ownership image is invalid or exceeds its bounds"}); };
    constexpr std::size_t max_positions = 1'000'000;
    if (state.version != 1 || state.genesis.allocations.size() > 10000 || state.genesis.additional_instruments.size() > 256 ||
        state.accounts.size() > 10000 || state.reservations.size() > ExchangeWorld::accepted_order_capacity) return invalid();
    std::size_t total_positions = 0;
    for (const auto& [id, account] : state.accounts) {
        (void)id;
        if (account.additional_assets.size() > max_positions - total_positions) return invalid();
        total_positions += account.additional_assets.size();
    }
    if (!World::restore_state(state)) return invalid();
    try {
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
        auto bytes = Json{{"schema_version", 1}, {"genesis", encode_genesis(state.genesis)},
            {"accounts", std::move(accounts)}, {"reservations", std::move(reservations)}}.dump();
        if (bytes.size() > 128U * 1024U * 1024U) return invalid();
        return Result::success(std::move(bytes));
    } catch (const std::exception&) { return invalid(); }
}

common::Result<WorldState> parse_ownership_state_json(std::string_view text) {
    using Result = common::Result<WorldState>;
    const auto invalid = [] { return Result::failure({"OWNERSHIP_IMAGE_INVALID", "Ownership image is invalid or exceeds its bounds"}); };
    constexpr std::size_t max_positions = 1'000'000;
    if (text.empty() || text.size() > 128U * 1024U * 1024U) return invalid();
    try {
        const auto document = parse_bounded_json(text);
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
        if (!World::restore_state(state)) return invalid();
        return Result::success(std::move(state));
    } catch (const std::exception&) { return invalid(); }
}

common::Result<std::string> serialize_engine_state_json(const MultiInstrumentState& state) {
    using Result = common::Result<std::string>;
    const auto invalid = [] { return Result::failure({"ENGINE_IMAGE_INVALID", "Matching engine image is invalid or exceeds its bounds"}); };
    constexpr std::size_t max_items = 1'000'000;
    if (state.version != 1 || state.instruments.size() > max_items || state.resting_orders.size() > max_items ||
        state.stop_orders.size() > max_items - state.resting_orders.size()) return invalid();
    MultiInstrumentEngine validation;
    if (!validation.restore_state(state)) return invalid();
    try {
        const auto request = [](const AdvancedOrderRequest& value) {
            return Json::array({value.id, value.instrument_id, static_cast<unsigned>(value.side), static_cast<unsigned>(value.type),
                value.price, value.stop_price, value.quantity, value.account_id, value.participant_id, static_cast<unsigned>(value.stp_policy)});
        };
        Json resting = Json::array(), stops = Json::array();
        for (const auto& item : state.resting_orders) resting.push_back({request(item.request), item.remaining_quantity, item.sequence});
        for (const auto& item : state.stop_orders) stops.push_back({request(item.request), item.sequence});
        auto bytes = Json{{"schema_version", 1}, {"next_sequence", state.next_sequence}, {"next_trade_id", state.next_trade_id},
            {"logical_time", state.logical_time}, {"instruments", state.instruments},
            {"resting_orders", std::move(resting)}, {"stop_orders", std::move(stops)}}.dump();
        if (bytes.size() > 128U * 1024U * 1024U) return invalid();
        return Result::success(std::move(bytes));
    } catch (const std::exception&) { return invalid(); }
}

common::Result<MultiInstrumentState> parse_engine_state_json(std::string_view text) {
    using Result = common::Result<MultiInstrumentState>;
    const auto invalid = [] { return Result::failure({"ENGINE_IMAGE_INVALID", "Matching engine image is invalid or exceeds its bounds"}); };
    constexpr std::size_t max_items = 1'000'000;
    if (text.empty() || text.size() > 128U * 1024U * 1024U) return invalid();
    try {
        const auto document = parse_bounded_json(text);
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
        MultiInstrumentEngine validation;
        if (!validation.restore_state(state)) return invalid();
        return Result::success(std::move(state));
    } catch (const std::exception&) { return invalid(); }
}

common::Result<void> save_checkpoint(const WorldRuntime& world, const std::filesystem::path& path) {
    const auto journal = world.journal();
    if (journal.base)
        return common::Result<void>::failure({"WORLD_CHECKPOINT_UNSUPPORTED", "Snapshot-based runtime cannot be saved in the journal-only checkpoint format"});
    const auto& g = journal.genesis;
    if (g.allocations.size() > 10000)
        return common::Result<void>::failure({"WORLD_CHECKPOINT_SIZE", "Too many genesis allocations"});
    Json commands = Json::array();
    std::uint64_t sequence = 0;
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
    return persistence::CheckpointStore(path).save({sequence, format,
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
        if (schema != 1 && schema != 2 && schema != 3) throw std::invalid_argument("schema");
        const auto& j = document.at("genesis");
        auto g = parse_genesis(j);
        const auto& commands = document.at("commands");
        if (!commands.is_array() || commands.size() > WorldRuntime::max_journal_entries ||
            stored.value().event_sequence > WorldRuntime::max_commands) throw std::invalid_argument("invalid bounds");
        WorldJournal journal{std::move(g), {}};
        std::uint64_t expanded = 0;
        for (const auto& c : commands) {
            if (schema >= 2 && c.is_array() && c.size() == 2) {
                const auto count = u64(c[1]);
                if (u64(c[0]) != static_cast<std::uint64_t>(WorldCommandKind::Step) || count == 0 ||
                    count > WorldRuntime::max_commands - expanded) throw std::invalid_argument("step run");
                WorldCommand step{WorldCommandKind::Step};
                step.repeat = count;
                journal.commands.push_back(step);
                expanded += count;
                continue;
            }
            if (!c.is_array() || (c.size() != 6 && c.size() != 7) || expanded >= WorldRuntime::max_commands) throw std::invalid_argument("command");
            const auto kind = u64(c[0]), side = u64(c[3]);
            if (kind > (schema >= 3 ? 3U : 2U) || side > 1 || (c.size() == 7 && ((kind != 0 && kind != 3) || u64(c[6]) == 0)))
                throw std::invalid_argument("enum or instrument");
            journal.commands.push_back({static_cast<WorldCommandKind>(kind), u64(c[1]), u64(c[2]),
                static_cast<Side>(side), i64(c[4]), u64(c[5]), c.size() == 7 ? u64(c[6]) : 0});
            ++expanded;
        }
        if (stored.value().event_sequence != expanded) throw std::invalid_argument("sequence");
        return WorldRuntime::replay(journal);
    } catch (const std::exception&) {
        return Result::failure({"WORLD_CHECKPOINT_INVALID", "World checkpoint contents are invalid"});
    }
}
}
