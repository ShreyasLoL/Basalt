#include "basalt/chronos/protocol.hpp"
#include <gtest/gtest.h>

namespace basalt::chronos::protocol {

TEST(ChronosProtocol, RequireExactUnitsAndRejectAmbiguousOrExpensiveInput) {
    for (auto raw : {R"({"version":1,"version":1})", R"({"version":2})",
        R"({"version":1,"latency":0})", R"({"version":1,"autonomous":1})",
        R"({"version":1,"defaults":{"market":0}})", R"({"version":1,"defaults":{"ack":[]}})",
        R"({"version":1,"defaults":{"report":{"min":"5","max":"1"}}})",
        R"({"version":1,"commands":[{"actor":1,"order":1,"action":"cancel","send_ns":1}]})",
        R"({"version":1,"profiles":[{"actor":1,"paths":{}},{"actor":1,"paths":{}}]})"}) {
        SCOPED_TRACE(raw);
        EXPECT_ANY_THROW((void)configuration(decode(raw)));
    }
    EXPECT_THROW((void)decode(std::string(50, '[')), std::invalid_argument);
    EXPECT_THROW((void)decode(std::string(input_limit+1, ' ')), std::invalid_argument);
    EXPECT_THROW((void)decode(std::string("{}\0", 3)), std::invalid_argument);
}

TEST(ChronosProtocol, OverrideOnePathWithoutResettingTheRest) {
    const auto c = configuration(decode(R"({"version":1,"defaults":{"market":"13","ack":"6"},
        "profiles":[{"actor":2,"paths":{"ack":["7","8"]}}]})"));
    EXPECT_EQ(c.profiles.at(2).sample(Path::Market, 1, 2, 3), Delay(13));
    EXPECT_GE(c.profiles.at(2).sample(Path::Ack, 1, 2, 3), Delay(7));
    EXPECT_EQ(c.defaults.sample(Path::Ack, 1, 2, 3), Delay(6));
}

} // namespace basalt::chronos::protocol
