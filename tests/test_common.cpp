#include "basalt/common/config.hpp"
#include "basalt/common/logger.hpp"
#include "basalt/common/types.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <limits>
#include <sstream>
#include <string>

namespace {

using namespace basalt::common;

TEST(CommonTypes, FixedPointScaleAndCheckedAddition) {
    EXPECT_EQ(PRICE_SCALE, 10'000);
    const auto sum = checked_add(10'000, 2'500);
    ASSERT_TRUE(sum);
    EXPECT_EQ(sum.value(), 12'500);

    const auto overflow = checked_add(std::numeric_limits<std::int64_t>::max(), 1);
    ASSERT_FALSE(overflow);
    EXPECT_EQ(overflow.error().code, "ARITHMETIC_OVERFLOW");
}

TEST(CommonTypes, CheckedMultiplicationHandlesSignsAndOverflow) {
    const auto product = checked_multiply(-12'500, 4);
    ASSERT_TRUE(product);
    EXPECT_EQ(product.value(), -50'000);

    const auto overflow = checked_multiply(std::numeric_limits<std::int64_t>::min(), -1);
    ASSERT_FALSE(overflow);
    EXPECT_EQ(overflow.error().code, "ARITHMETIC_OVERFLOW");
}

TEST(CommonTypes, CheckedSubtractionHandlesBoundariesAndBothOverflowDirections) {
    const auto minimum = checked_subtract(std::numeric_limits<std::int64_t>::min(), 0);
    ASSERT_TRUE(minimum);
    EXPECT_EQ(minimum.value(), std::numeric_limits<std::int64_t>::min());
    const auto maximum = checked_subtract(std::numeric_limits<std::int64_t>::max(), 0);
    ASSERT_TRUE(maximum);
    EXPECT_EQ(maximum.value(), std::numeric_limits<std::int64_t>::max());

    const auto underflow = checked_subtract(std::numeric_limits<std::int64_t>::min(), 1);
    ASSERT_FALSE(underflow);
    EXPECT_EQ(underflow.error().code, "ARITHMETIC_OVERFLOW");
    const auto overflow = checked_subtract(std::numeric_limits<std::int64_t>::max(), -1);
    ASSERT_FALSE(overflow);
    EXPECT_EQ(overflow.error().code, "ARITHMETIC_OVERFLOW");
    const auto magnitude_overflow = checked_subtract(0, std::numeric_limits<std::int64_t>::min());
    ASSERT_FALSE(magnitude_overflow);
    EXPECT_EQ(magnitude_overflow.error().code, "ARITHMETIC_OVERFLOW");
}

TEST(CommonTypes, ResultSupportsValueAndVoidErrors) {
    const auto result = Result<int>::success(42);
    ASSERT_TRUE(result);
    EXPECT_EQ(result.value(), 42);

    const auto failure = Result<void>::failure(Error{"BAD", "invalid"});
    ASSERT_FALSE(failure);
    EXPECT_EQ(failure.error().code, "BAD");
}

TEST(Config, DefaultsAreLoopbackAndValidated) {
    const auto config = ConfigLoader::parse({});
    ASSERT_TRUE(config);
    EXPECT_EQ(config.value().bind_address, "127.0.0.1");
    EXPECT_EQ(config.value().port, 8080U);
    EXPECT_EQ(config.value().event_queue_capacity, 65'536U);
}

TEST(Config, RejectsUnsafeOrOutOfRangeValues) {
    auto remote = ConfigLoader::parse({{"BASALT_BIND_ADDRESS", "0.0.0.0"}});
    ASSERT_FALSE(remote);
    EXPECT_EQ(remote.error().code, "REMOTE_BIND_DISABLED");

    auto bad_port = ConfigLoader::parse({{"BASALT_PORT", "65536"}});
    ASSERT_FALSE(bad_port);
    EXPECT_EQ(bad_port.error().code, "INVALID_PORT");

    auto bad_capacity = ConfigLoader::parse({{"BASALT_EVENT_QUEUE_CAPACITY", "0"}});
    ASSERT_FALSE(bad_capacity);
    EXPECT_EQ(bad_capacity.error().code, "INVALID_QUEUE_CAPACITY");

    auto explicitly_remote = ConfigLoader::parse({
        {"BASALT_BIND_ADDRESS", "192.0.2.10"}, {"BASALT_ALLOW_REMOTE_BIND", "true"}});
    ASSERT_FALSE(explicitly_remote);
    EXPECT_EQ(explicitly_remote.error().code, "REMOTE_BIND_DISABLED");

    const auto remote_opt_in_only = ConfigLoader::parse({{"BASALT_ALLOW_REMOTE_BIND", "true"}});
    ASSERT_FALSE(remote_opt_in_only);
    EXPECT_EQ(remote_opt_in_only.error().code, "REMOTE_BIND_DISABLED");

    const auto legacy_disabled = ConfigLoader::parse({{"BASALT_ALLOW_REMOTE_BIND", "false"}});
    ASSERT_TRUE(legacy_disabled);
    EXPECT_EQ(legacy_disabled.value().bind_address, "127.0.0.1");

    AppConfig direct_config;
    direct_config.bind_address = "::ffff:127.0.0.1";
    const auto direct_validation = ConfigLoader::validate(direct_config);
    ASSERT_FALSE(direct_validation);
    EXPECT_EQ(direct_validation.error().code, "REMOTE_BIND_DISABLED");
}

TEST(Config, ParsesAllowlistedSettingsAndRejectsUnknownEnum) {
    const auto config = ConfigLoader::parse({
        {"BASALT_PORT", "8081"}, {"BASALT_LOG_FORMAT", "console"},
        {"BASALT_UI_QUEUE_CAPACITY", "512"}, {"UNRELATED_SECRET", "must-not-be-read"}});
    ASSERT_TRUE(config);
    EXPECT_EQ(config.value().port, 8081U);
    EXPECT_EQ(config.value().log_output, LogOutput::Console);
    EXPECT_EQ(config.value().ui_queue_capacity, 512U);

    const auto invalid = ConfigLoader::parse({{"BASALT_LOG_FORMAT", "xml"}});
    ASSERT_FALSE(invalid);
    EXPECT_EQ(invalid.error().code, "INVALID_LOG_FORMAT");
}

TEST(Config, ParsesExactCorsOriginsAndRejectsWildcardsOrPaths) {
    const auto config = ConfigLoader::parse({
        {"BASALT_CORS_ALLOWED_ORIGINS", "http://localhost:5173, https://research.example.com"}});
    ASSERT_TRUE(config);
    ASSERT_EQ(config.value().cors_allowed_origins.size(), 2U);
    EXPECT_EQ(config.value().cors_allowed_origins[0], "http://localhost:5173");
    EXPECT_EQ(config.value().cors_allowed_origins[1], "https://research.example.com");

    for (const auto& invalid_origin : {"*", "http://localhost:5173/", "file://localhost",
                                       "http://user@localhost", "https://localhost:0"}) {
        const auto invalid = ConfigLoader::parse({{"BASALT_CORS_ALLOWED_ORIGINS", invalid_origin}});
        ASSERT_FALSE(invalid) << invalid_origin;
        EXPECT_EQ(invalid.error().code, "INVALID_CORS_ORIGIN");
    }
}

TEST(Logger, RedactsSensitiveFieldsAndEmbeddedAssignments) {
    std::ostringstream output;
    Logger logger(output, LogFormat::Json, LogLevel::Debug);
    logger.log(LogLevel::Info, "provider_connected", {
        {"provider", "offline"}, {"access_token", "top-secret-token"},
        {"message", "handshake api_key=hidden-key; state=ready"}});
    const std::string record = output.str();

    EXPECT_NE(record.find("provider_connected"), std::string::npos);
    EXPECT_NE(record.find("[REDACTED]"), std::string::npos);
    EXPECT_EQ(record.find("top-secret-token"), std::string::npos);
    EXPECT_EQ(record.find("hidden-key"), std::string::npos);
    EXPECT_NE(record.find("state=ready"), std::string::npos);
    EXPECT_EQ(record.back(), '\n');
}

TEST(Logger, ConsoleFormatRedactsAndHonorsMinimumLevel) {
    std::ostringstream output;
    Logger logger(output, LogFormat::Console, LogLevel::Warning);
    logger.log(LogLevel::Info, "filtered", {{"token", "not-written"}});
    logger.log(LogLevel::Warning, "auth", {{"password", "not-written-either"}});
    const std::string record = output.str();
    EXPECT_EQ(record.find("filtered"), std::string::npos);
    EXPECT_NE(record.find("[REDACTED]"), std::string::npos);
    EXPECT_EQ(record.find("not-written"), std::string::npos);
}

TEST(Logger, CaseInsensitiveSecretKeyRedactionPreservesNonSecrets) {
    std::ostringstream output;
    Logger logger(output, LogFormat::Json, LogLevel::Debug);
    logger.log(LogLevel::Info, "headers", {
        {"AUTHORIZATION", "Bearer xyz"},
        {"X-Api_Key", "key-123"},
        {"toke", "not-a-secret"}});
    const std::string record = output.str();
    EXPECT_EQ(record.find("Bearer xyz"), std::string::npos);
    EXPECT_EQ(record.find("key-123"), std::string::npos);
    EXPECT_NE(record.find("\"toke\":\"not-a-secret\""), std::string::npos);
}

} // namespace
