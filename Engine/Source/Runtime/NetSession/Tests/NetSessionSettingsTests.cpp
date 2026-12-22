#include <Base/Compiler.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <TestSupport/Test.h>
#include <NetSession/NetSessionSettings.h>
#include <NetTransport/NetTransportSettings.h>

namespace rocks::net::test {
namespace net_session_settings_tests_file {
namespace {

using rocks::test::config::ConfigFixture;
using rocks::test::config::DevelopmentRules;

bool SetSessionValue(config::ConfigContext& settings, StringView name, StringView value) noexcept {
    return static_cast<bool>(
        settings.AddAssignment(config::ConfigLayer::Session, "test", name, value));
}

} // namespace

TEST(NetSessionSettings_DefaultsMatchTheStructures) {
    ConfigFixture fixture(DevelopmentRules());
    config::ConfigContext& settings = fixture.Context();
    REQUIRE(RegisterNetTransportSettings(settings));
    REQUIRE(RegisterNetSessionSettings(settings));
    REQUIRE(RegisterNetSessionSettings(settings));
    REQUIRE(settings.Sync());
    NetSessionServerDesc desc;
    ApplyNetSessionSettings(desc);
    const NetSessionLimits limits;
    CHECK(desc.limits.maxPlayers == limits.maxPlayers);
    CHECK(desc.limits.maxPending == limits.maxPending);
    CHECK(desc.limits.joinTimeoutNs == limits.joinTimeoutNs);
    CHECK(desc.limits.authTimeoutNs == limits.authTimeoutNs);
    CHECK(desc.limits.loadTimeoutNs == limits.loadTimeoutNs);
    CHECK(desc.describeMismatch == (ROCKS_BUILD_RELEASE == 0));
}

TEST(NetSessionSettings_ValuesReachTheDescription) {
    ConfigFixture fixture(DevelopmentRules());
    config::ConfigContext& settings = fixture.Context();
    REQUIRE(RegisterNetTransportSettings(settings));
    REQUIRE(RegisterNetSessionSettings(settings));
    REQUIRE(SetSessionValue(settings, "net.session.max_players", "100"));
    REQUIRE(SetSessionValue(settings, "net.session.max_pending", "0"));
    REQUIRE(SetSessionValue(settings, "net.session.join_timeout", "2.5"));
    REQUIRE(SetSessionValue(settings, "net.session.auth_timeout", "8"));
    REQUIRE(SetSessionValue(settings, "net.conn.load_timeout", "120"));
    REQUIRE(settings.Sync());
    NetSessionServerDesc desc;
    ApplyNetSessionSettings(desc);
    CHECK(desc.limits.maxPlayers == 100);
    // 0이면 아무도 들어오지 못하므로 1로 올린다.
    CHECK(desc.limits.maxPending == 1);
    CHECK(desc.limits.joinTimeoutNs == 2'500'000'000);
    CHECK(desc.limits.authTimeoutNs == 8'000'000'000);
    CHECK(desc.limits.loadTimeoutNs == 120'000'000'000);
}

} // namespace net_session_settings_tests_file
} // namespace rocks::net::test
