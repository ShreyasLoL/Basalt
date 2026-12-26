#pragma once

#include "basalt/chronos/protocol.hpp"

namespace basalt::chronos::protocol {

// Explicit offline export only. The retained market tape is intentionally
// bounded. Receipts contain every execution recorded on the incoming order.
inline Json archive(const Simulation& simulation) {
    const auto image = simulation.exchange().capture_state();
    Json orders = Json::array(), executions = Json::array();
    for (const auto& [id,r] : image.receipts) {
        orders.push_back({{"id",std::to_string(id)},{"owner",r.participant},{"market",r.instrument_id},
            {"side",r.side == Side::Buy ? "buy" : "sell"},{"price",r.price},{"quantity",r.quantity},
            {"filled",r.cumulative_filled},{"fees",r.cumulative_buyer_fee_minor},{"revision",r.accepted_revision},
            {"status",static_cast<unsigned>(r.current_status)},{"autonomous",r.autonomous}});
        for (const auto& execution : r.result.trades) {
            const auto& t = execution.trade;
            executions.push_back({{"id",t.trade_id},{"market",r.instrument_id},{"incoming",std::to_string(id)},
                {"buyer_order",std::to_string(t.buy_order_id)},{"seller_order",std::to_string(t.sell_order_id)},
                {"price",t.price},{"quantity",t.quantity},{"time_ns",std::to_string(t.timestamp_ns)}});
        }
    }
    return {{"version",1},{"orders",std::move(orders)},{"executions",std::move(executions)}};
}

} // namespace basalt::chronos::protocol
