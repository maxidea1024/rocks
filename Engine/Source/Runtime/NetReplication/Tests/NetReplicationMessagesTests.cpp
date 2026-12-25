#include <Base/InitializerList.h>
#include <NetReplication/NetReplicationMessages.h>
#include <TestSupport/Test.h>

// 복제가 제어 흐름으로 보내는 작은 메시지의 형식이다(Docs/Design/GameNetworking 6.39절).
namespace rocks::net::test::net_replication_messages_tests_file {

namespace {

// 숫자 그대로의 번호다.
NetObjectId Raw(uint32 value) noexcept {
    NetObjectId id;
    id.value = value;
    return id;
}

} // namespace

TEST(NetReplicationMessages_StateRequestsRoundTrip) {
    for (const uint32 object : {0u, 1u, 0x12345678u, 0xffffffffu}) {
        for (uint32 epoch = 0; epoch < 40; ++epoch) {
            uint8 message[NetStateRequestBytes]{};
            WriteStateRequest({.worldEpoch = static_cast<uint8>(epoch), .object = Raw(object)},
                              Span<uint8>(message));
            NetStateRequest read;
            REQUIRE(ReadStateRequest(Span<const uint8>(message), read));
            // 월드 번호는 하위 4 bit만 간다.
            CHECK(read.worldEpoch == (epoch & NetWorldEpochMask));
            CHECK(read.object.value == object);
        }
    }

    // 기계와 무관한 byte 순서다.
    uint8 message[NetStateRequestBytes]{};
    WriteStateRequest({.worldEpoch = 3, .object = Raw(0x04030201u)}, Span<uint8>(message));
    const uint8 expected[NetStateRequestBytes] = {NetStateRequestMessageKind, 3, 1, 2, 3, 4};
    for (usize index = 0; index < NetStateRequestBytes; ++index) {
        CHECK(message[index] == expected[index]);
    }
}

// 틀린 메시지는 읽지 않고, 받을 자리도 그대로 둔다.
TEST(NetReplicationMessages_MalformedStateRequestsAreRefused) {
    uint8 message[NetStateRequestBytes + 1]{};
    WriteStateRequest({.worldEpoch = 5, .object = Raw(77)},
                      Span<uint8>(message, NetStateRequestBytes));
    NetStateRequest read{.worldEpoch = 9, .object = Raw(123)};
    for (usize size = 0; size <= NetStateRequestBytes + 1; ++size) {
        if (size != NetStateRequestBytes) {
            CHECK(!ReadStateRequest(Span<const uint8>(message, size), read));
        }
    }

    const Span<const uint8> whole(message, NetStateRequestBytes);
    for (uint32 kind = 0; kind < 256; ++kind) {
        message[0] = static_cast<uint8>(kind);
        NetStateRequest other;
        CHECK(ReadStateRequest(whole, other) == (kind == NetStateRequestMessageKind));
    }

    message[0] = NetStateRequestMessageKind;
    for (uint32 epoch = 0; epoch < 256; ++epoch) {
        message[1] = static_cast<uint8>(epoch);
        NetStateRequest other;
        CHECK(ReadStateRequest(whole, other) == (epoch <= NetWorldEpochMask));
    }

    CHECK(!ReadStateRequest(whole, read));
    CHECK((read.worldEpoch == 9 && read.object.value == 123));
}

} // namespace rocks::net::test::net_replication_messages_tests_file
