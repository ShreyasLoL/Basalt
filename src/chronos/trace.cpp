#include "basalt/chronos/protocol.hpp"

namespace basalt::chronos::protocol {
namespace {
constexpr std::array<const char*,13> phases{"close","publish","market","statement","report","ack",
    "wake","observe","decide","send","arrival","service","settle"};

std::string ns(Instant t) { return std::to_string(t.count()); }
Json price(std::optional<Price> p) { return p ? Json(*p) : Json(nullptr); }
Json quote(const Quote& q) {
    return {{"market",q.market},{"seq",q.sequence.value},{"published_ns",ns(q.published)},
        {"bid",price(q.bid)},{"ask",price(q.ask)},{"last",price(q.last)},{"previous",price(q.previous)}};
}
Json balance(const Balance& b) {
    return {{"owner",b.owner},{"revision",b.revision.value},{"as_of_ns",ns(b.as_of)},
        {"cash",b.cash},{"reserved_cash",b.reserved_cash},{"assets",b.assets},{"reserved_assets",b.reserved_assets},
        {"pending_buys",b.pending_buys},{"automatic_orders",b.automatic_orders}};
}
Json news(const Bulletin& b) {
    const auto& s = b.statement;
    return {{"market",b.market},{"closed_ns",ns(b.closed)},{"published_ns",ns(b.published)},
        {"profits",b.profits},{"period",s.period},{"company",s.company_id},{"capacity",s.capacity},
        {"demand",s.demand},{"produced",s.produced},{"final_units",s.final_units},{"sales",s.sales},
        {"input_sales",s.input_sales},{"costs",s.costs},{"wages",s.wages},{"overhead",s.overhead},
        {"profit",s.profit},{"dividends",s.dividends},{"cash",s.cash},{"payable",s.payable},
        {"writeoff",s.writeoff},{"missed",s.missed},{"failed",s.failed}};
}
} // namespace

Json view_record(const View& v) {
    return {{"quote",quote(*v.quote)},{"balance",balance(*v.wallet)},
        {"news",v.earnings ? news(*v.earnings) : Json(nullptr)},{"market_received_ns",ns(v.market_received)},
        {"news_received_ns",ns(v.news_received)},{"account_received_ns",ns(v.account_received)},
        {"gaps",v.gaps},{"stale",v.stale}};
}

Json event_record(const Agenda::Item& e) {
    Json row{{"event",e.key.id.value},{"parent",e.parent.value},{"time_ns",ns(e.key.time)},
        {"created_ns",ns(e.created)},{"round",e.key.round},{"rank",std::to_string(e.key.rank)},
        {"entity",e.entity},{"phase",phases.at(static_cast<std::size_t>(e.key.phase))}};
    if (const auto* m = std::get_if<Instruction>(&e.data)) {
        const auto& c = m->command;
        row["instruction"] = {{"action",c.cancel ? "cancel" : c.side == Side::Buy ? "buy" : "sell"},
            {"actor",c.actor},{"order",std::to_string(c.order)},{"price",c.price},{"quantity",c.quantity},
            {"ordinal",std::to_string(m->ordinal)},{"decision",m->decision.value},
            {"transmission",e.key.phase == Phase::Send ? e.key.id.value : m->transmission.value},
            {"send_ns",ns(c.send)}};
        if (m->slot.ticket) row["slot"] = {{"ticket",m->slot.ticket},{"arrival_ns",ns(m->slot.arrival)},
            {"start_ns",ns(m->slot.start)},{"finish_ns",ns(m->slot.finish)}};
    } else if (const auto* n = std::get_if<Snapshot<Notification>>(&e.data)) {
        const auto& r = **n;
        row["response"] = {{"transmission",r.transmission.value},{"decision",r.decision.value},
            {"order",std::to_string(r.order)},{"error",r.error}};
        if (r.balance) row["balance"] = balance(*r.balance);
        for (const auto& change : r.changes)
            row["changes"].push_back({{"order",std::to_string(change.order)},
                {"status",to_string(change.status)},{"cumulative",change.filled}});
    } else if (const auto* q = std::get_if<Snapshot<Quote>>(&e.data)) row["quote"] = quote(**q);
    else if (const auto* b = std::get_if<Snapshot<Bulletin>>(&e.data)) row["news"] = news(**b);
    else if (const auto* o = std::get_if<Snapshot<Observation>>(&e.data)) {
        row["observation"] = view_record((*o)->view);
        row["observed_ns"] = ns((*o)->started);
        row["decision"] = (*o)->decision.value;
        row["wake"] = (*o)->slot;
    }
    return row;
}

} // namespace basalt::chronos::protocol
