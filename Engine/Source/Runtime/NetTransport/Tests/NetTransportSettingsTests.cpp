#include <Base/Compiler.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <TestSupport/Test.h>
#include <Crypto/KeyId.h>
#include <NetTransport/NetReliableChannel.h>
#include <NetTransport/NetTransportSettings.h>

namespace rocks::net::test {
namespace net_transport_settings_tests_file {
namespace {

using rocks::test::config::ConfigFixture;
using rocks::test::config::DevelopmentRules;

bool Set(config::ConfigContext& settings, StringView name, StringView value) noexcept {
    return static_cast<bool>(
        settings.AddAssignment(config::ConfigLayer::Session, "test", name, value));
}

} // namespace

// 설정 문맥의 기본값은 구조체의 기본값과 같다. 둘이 어긋나면 CVar 없이 만든 끝점과 엔진의 끝점이
// 다르게 움직인다.
TEST(NetTransportSettings_DefaultsMatchTheStructures) {
    ConfigFixture fixture(DevelopmentRules());
    config::ConfigContext& settings = fixture.Context();
    REQUIRE(RegisterNetTransportSettings(settings));
    REQUIRE(RegisterNetTransportSettings(settings));
    REQUIRE(settings.Sync());
    NetEndpointDesc desc;
    ApplyNetTransportSettings(desc);
    const NetConnectionSettings connection;
    CHECK(desc.connection.keepAliveMs == connection.keepAliveMs);
    CHECK(desc.connection.timeoutMs == connection.timeoutMs);
    CHECK(desc.connection.handshakeTimeoutMs == connection.handshakeTimeoutMs);
    CHECK(desc.connection.unstableAfterMs == connection.unstableAfterMs);
    CHECK(desc.connection.receiveQueueCapacity == connection.receiveQueueCapacity);
    CHECK(desc.connection.maxReceivePackets == connection.maxReceivePackets);
    CHECK(desc.connection.maxReceiveBytes == connection.maxReceiveBytes);
    CHECK(desc.connection.maxViolations == connection.maxViolations);
    CHECK(desc.connection.maxPacketsPerSend == connection.maxPacketsPerSend);
    CHECK(desc.connection.reliable.maxMessageBytes == connection.reliable.maxMessageBytes);
    CHECK(desc.connection.reliable.maxQueuedBytes == connection.reliable.maxQueuedBytes);
    CHECK(desc.connection.messageSharePercent == connection.messageSharePercent);
    CHECK(desc.connection.rate.maximum == connection.rate.maximum);
    CHECK(desc.connection.rate.minimum == connection.rate.minimum);
    CHECK(desc.connection.rate.intervalMs == connection.rate.intervalMs);
    CHECK(desc.connection.clientMaximumRate == connection.clientMaximumRate);
    const NetHandshakeLimits handshake;
    CHECK(desc.handshake.maxHalfOpen == handshake.maxHalfOpen);
    CHECK(desc.handshake.maxPerSecond == handshake.maxPerSecond);
    CHECK(desc.handshake.cookieHalfOpen == handshake.cookieHalfOpen);
    CHECK(desc.handshake.cookieHellosPerSecond == handshake.cookieHellosPerSecond);
    CHECK(desc.handshake.prefixPerSecond == handshake.prefixPerSecond);
    CHECK(desc.handshake.prefixBurst == handshake.prefixBurst);
    CHECK(desc.handshake.halfOpenMs == handshake.halfOpenMs);
    CHECK(desc.socket.receiveBufferBytes == NetClientSocketBufferBytes);
    CHECK(desc.stats.role == NetStatRole::Client);
    CHECK(desc.receiveMode == NetReceiveMode::Inline);
    CHECK(desc.receiveQueueCapacity == NetEndpointDesc().receiveQueueCapacity);
    CHECK(desc.stallLimitMs == NetEndpointDesc().stallLimitMs);
    CHECK(NetSimulationSetting() == NetSimulationConditions{});

    auto id = crypto::TryNewKeyId();
    REQUIRE(id);
    auto key = crypto::ChannelServerKey::TryGenerate(id.Value());
    REQUIRE(key);
    desc.serverKey = Move(key.Value());
    ApplyNetTransportSettings(desc);
    CHECK(desc.socket.receiveBufferBytes == NetServerSocketBufferBytes);
    CHECK(desc.stats.role == NetStatRole::Server);
    CHECK(desc.receiveMode == NetReceiveMode::Lane);

    // 같은 것에 다시 적용해도 지금의 값이 된다.
    REQUIRE(Set(settings, "net.recv.inline", "true"));
    REQUIRE(Set(settings, "net.recv.queue", "9"));
    REQUIRE(settings.Sync());
    ApplyNetTransportSettings(desc);
    CHECK((desc.receiveMode == NetReceiveMode::Inline && desc.receiveQueueCapacity == 256));
}

TEST(NetTransportSettings_ValuesReachTheDescription) {
    ConfigFixture fixture(DevelopmentRules());
    config::ConfigContext& settings = fixture.Context();
    REQUIRE(RegisterNetTransportSettings(settings));
    REQUIRE(Set(settings, "net.conn.keep_alive", "400"));
    REQUIRE(Set(settings, "net.conn.timeout", "0"));
    REQUIRE(Set(settings, "net.conn.handshake_timeout", "2.5"));
    REQUIRE(Set(settings, "net.conn.stall_limit", "7.5"));
    REQUIRE(Set(settings, "net.handshake.cookie_threshold", "7"));
    REQUIRE(Set(settings, "net.socket.recv_buffer", "64"));
    REQUIRE(Set(settings, "net.capture.ring_bytes", "8192"));
    REQUIRE(Set(settings, "net.capture.notes", "false"));
    REQUIRE(Set(settings, "net.stats.detail", "9"));
    REQUIRE(Set(settings, "net.log.mask_address", "true"));
    REQUIRE(settings.Sync());
    NetEndpointDesc desc;
    ApplyNetTransportSettings(desc);
    CHECK(desc.connection.keepAliveMs == 400 && desc.connection.timeoutMs == 0);
    CHECK(desc.connection.handshakeTimeoutMs == 2'500);
    CHECK(desc.stallLimitMs == 7'500);
    CHECK(desc.handshake.halfOpenMs == 2'500 && desc.handshake.cookieHalfOpen == 7);
    CHECK(desc.socket.receiveBufferBytes == 64 * 1024);
    CHECK(desc.connection.captureBytes == 8192 && NetCaptureRingBytesSetting() == 8192);
    CHECK((!desc.connection.captureNotes && !NetCaptureNotesSetting()));
    REQUIRE(Set(settings, "net.capture.notes", "true"));
    REQUIRE(settings.Sync());
    ApplyNetTransportSettings(desc);
    CHECK((desc.connection.captureNotes && NetCaptureNotesSetting()));
    CHECK(desc.stats.detail == 2 && desc.maskAddresses);
}

// 가장 큰 메시지도 언젠가는 보낼 수 있어야 한다.
TEST(NetTransportSettings_QueuesHoldTheLargestMessageTwice) {
    ConfigFixture fixture(DevelopmentRules());
    config::ConfigContext& settings = fixture.Context();
    REQUIRE(RegisterNetTransportSettings(settings));
    REQUIRE(Set(settings, "net.reliable.max_queued", "16"));
    REQUIRE(settings.Sync());
    NetEndpointDesc desc;
    ApplyNetTransportSettings(desc);
    NetReliableChannel channel;
    REQUIRE(channel.TryInitialize(desc.connection.reliable));
    CHECK(channel.Room().now == NetMaxReliableMessageBytes);
    CHECK(channel.Room().largest == NetMaxReliableMessageBytes);

    REQUIRE(Set(settings, "net.reliable.max_message", "8"));
    REQUIRE(Set(settings, "net.reliable.max_queued", "64"));
    REQUIRE(settings.Sync());
    ApplyNetTransportSettings(desc);
    CHECK(desc.connection.reliable.maxMessageBytes == 8 * 1024);
    CHECK(desc.connection.reliable.maxQueuedBytes == 64 * 1024);
}

#if !ROCKS_BUILD_RELEASE
TEST(NetTransportSettings_SimulationStartsFromThePreset) {
    ConfigFixture fixture(DevelopmentRules());
    config::ConfigContext& settings = fixture.Context();
    REQUIRE(RegisterNetTransportSettings(settings));
    REQUIRE(Set(settings, "net.sim.preset", "Poor"));
    REQUIRE(Set(settings, "net.sim.delay", "250"));
    REQUIRE(Set(settings, "net.sim.direction", "Out"));
    REQUIRE(Set(settings, "net.sim.seed", "42"));
    REQUIRE(settings.Sync());
    NetSimulationConditions expected = NetSimulationPresetConditions(NetSimulationPreset::Poor);
    CHECK(expected.lossPercent > 0.0F);
    expected.delayMs = 250.0F;
    expected.direction = NetSimulationDirection::Outgoing;
    CHECK(NetSimulationSetting() == expected);
    CHECK(NetSimulationSeedSetting() == 42);
}
#endif

} // namespace net_transport_settings_tests_file
} // namespace rocks::net::test
