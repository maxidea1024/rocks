#include <TestSupport/Test.h>
#include <Base/InitializerList.h>
#include <Core/Text/String.h>
#include <NetBase/NetMemory.h>
#include <NetSession/NetAuthProvider.h>
#include <NetSession/NetServerStatus.h>
#include <NetSession/NetSessionMessages.h>

namespace rocks::net::test {
namespace net_session_messages_tests_file {
namespace {

// 같은 byte를 되풀이한 글이다.
String Repeated(char character, usize count) noexcept {
    String text(NetAllocator());
    for (usize index = 0; index < count; ++index) {
        CHECK(text.TryAppend(StringView(&character, 1)));
    }

    return text;
}

NetSessionHash HashOf(uint8 value) noexcept {
    NetSessionHash hash;
    for (uint8& byte : hash.bytes) {
        byte = value;
    }

    return hash;
}

bool SameBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    bool same = left.Size() == right.Size();
    for (usize index = 0; same && index < left.Size(); ++index) {
        same = left[index] == right[index];
    }

    return same;
}

// 어디서 잘라도, 뒤에 무엇을 붙여도, 종류가 달라도 읽지 않는다.
template <class Reader>
void CheckOnlyWholeMessagesAreRead(Span<uint8> buffer, usize byteCount, Reader&& read) noexcept {
    REQUIRE(byteCount < buffer.Size());
    CHECK(read(Span<const uint8>(buffer.Data(), byteCount)));
    for (usize count = 0; count < byteCount; ++count) {
        CHECK(!read(Span<const uint8>(buffer.Data(), count)));
    }

    buffer[byteCount] = 0;
    CHECK(!read(Span<const uint8>(buffer.Data(), byteCount + 1)));
    const uint8 kind = buffer[0];
    buffer[0] = NetFirstClientMessageKind;
    CHECK(!read(Span<const uint8>(buffer.Data(), byteCount)));
    buffer[0] = kind;
}

} // namespace

TEST(NetSessionMessages_OnlyKindsWithTokensAreSecret) {
    for (uint32 kind = 0; kind < 256; ++kind) {
        const bool isSecret = kind == static_cast<uint8>(NetSessionMessageKind::JoinRequest) ||
                              kind == static_cast<uint8>(NetSessionMessageKind::JoinAccepted);
        CHECK(IsNetSecretMessageKind(static_cast<uint8>(kind)) == isSecret);
    }
}

TEST(NetSessionMessages_JoinRequestRoundTrip) {
    const uint8 token[] = {1, 2, 3, 4, 5};
    uint8 resume[NetResumeTokenBytes] = {};
    resume[31] = 9;
    NetJoinRequest request;
    request.buildId = "2026.12.22-main";
    request.playerName = "가나다";
    request.schemaHash = HashOf(7);
    request.contentHash = HashOf(8);
    request.content = {.assetCount = 0x01020304, .assetsHash = 0x1122334455667788};
    request.token = Span<const uint8>(token);
    request.resumeToken = Span<const uint8>(resume);
    REQUIRE(request.options.TryAdd("team", "blue"));
    REQUIRE(request.options.TryAdd("character", ""));
    request.rate = 48'000;
    request.platform = NetPlatform::Linux;

    uint8 buffer[NetMaxSessionMessageBytes];
    auto written = TryWriteJoinRequest(request, Span<uint8>(buffer));
    REQUIRE(written);
    NetJoinRequest read;
    CheckOnlyWholeMessagesAreRead(
        Span<uint8>(buffer), written.Value(),
        [&](Span<const uint8> bytes) noexcept { return ReadJoinRequest(bytes, read); });
    REQUIRE(ReadJoinRequest(Span<const uint8>(buffer, written.Value()), read));
    CHECK(read.buildId == request.buildId && read.playerName == request.playerName);
    CHECK(read.schemaHash == request.schemaHash && read.contentHash == request.contentHash);
    CHECK(read.content.assetCount == 0x01020304 && read.content.assetsHash == 0x1122334455667788);
    CHECK(SameBytes(read.token, request.token));
    CHECK(SameBytes(read.resumeToken, request.resumeToken));
    CHECK(read.options.View().Size() == 2 && read.options.Find("team") == StringView("blue"));
    CHECK(read.options.View()[1].key == StringView("character"));
    CHECK(read.options.Find("Team").IsEmpty());
    CHECK(read.rate == 48'000 && read.platform == NetPlatform::Linux);

    // 모자란 buffer는 넘치지 않고 실패한다.
    CHECK(TryWriteJoinRequest(request, Span<uint8>(buffer, written.Value() - 1)).Error() ==
          ErrorCode::CapacityExceeded);
}

TEST(NetSessionMessages_LargestJoinRequestFits) {
    const String build = Repeated('b', NetMaxBuildIdBytes);
    const String name = Repeated('n', NetMaxPlayerNameBytes);
    const String value = Repeated('v', NetMaxSessionOptionValueBytes);
    uint8 token[NetMaxJoinTokenBytes + 1] = {};
    const uint8 resume[NetResumeTokenBytes] = {};
    NetJoinRequest request;
    request.buildId = build.View();
    request.playerName = name.View();
    request.token = Span<const uint8>(token, NetMaxJoinTokenBytes);
    request.resumeToken = Span<const uint8>(resume);
    const char* keys[] = {"a", "b", "c", "d", "e"};
    for (const char* key : keys) {
        REQUIRE(request.options.TryAdd(key, value.View()));
    }

    // 다섯 개로 1,285 byte다. 남은 251 byte를 채운다.
    REQUIRE(request.options.TryAdd("f", StringView(value.Data(), 250)));
    CHECK(request.options.TryAdd("g", "").Error() == ErrorCode::CapacityExceeded);
    uint8 buffer[NetMaxSessionMessageBytes];
    auto written = TryWriteJoinRequest(request, Span<uint8>(buffer));
    REQUIRE(written);
    NetJoinRequest read;
    CHECK(ReadJoinRequest(Span<const uint8>(buffer, written.Value()), read));

    request.token = Span<const uint8>(token);
    CHECK(TryWriteJoinRequest(request, Span<uint8>(buffer)).Error() == ErrorCode::InvalidArgument);
}

TEST(NetSessionMessages_TextAndOptionsAreChecked) {
    CHECK(IsNetSessionText("", 0) && IsNetSessionText("abc", 3) && !IsNetSessionText("abcd", 3));
    CHECK(!IsNetSessionText("a\nb", 8) && !IsNetSessionText("a\x7F", 8));
    CHECK(!IsNetSessionText("\xC3", 8));

    NetSessionOptions options;
    CHECK(options.TryAdd("", "x").Error() == ErrorCode::InvalidArgument);
    CHECK(options.TryAdd("a\t", "x").Error() == ErrorCode::InvalidArgument);
    CHECK(options.TryAdd("a", "x\n").Error() == ErrorCode::InvalidArgument);
    char keys[NetMaxSessionOptions + 1] = {};
    for (uint32 index = 0; index < NetMaxSessionOptions; ++index) {
        keys[index] = static_cast<char>('a' + index);
        REQUIRE(options.TryAdd(StringView(&keys[index], 1), "1"));
    }

    CHECK(options.TryAdd("a", "2").Error() == ErrorCode::InvalidArgument);
    CHECK(options.TryAdd("z", "2").Error() == ErrorCode::CapacityExceeded);
    CHECK(options.View().Size() == NetMaxSessionOptions);

    NetJoinRequest request;
    request.playerName = "a\nb";
    uint8 buffer[NetMaxSessionMessageBytes];
    CHECK(TryWriteJoinRequest(request, Span<uint8>(buffer)).Error() == ErrorCode::InvalidArgument);
    request.playerName = {};
    request.resumeToken = Span<const uint8>(buffer, 5);
    CHECK(TryWriteJoinRequest(request, Span<uint8>(buffer)).Error() == ErrorCode::InvalidArgument);
}

TEST(NetSessionMessages_RepliesRoundTrip) {
    uint8 buffer[NetMaxSessionMessageBytes];
    NetJoinRejected rejected;
    rejected.reason = NetCloseReason::SchemaMismatch;
    rejected.text = "Update the game";
    rejected.detail = "server 01, client 02";
    auto written = TryWriteJoinRejected(rejected, Span<uint8>(buffer));
    REQUIRE(written);
    NetJoinRejected readRejected;
    CheckOnlyWholeMessagesAreRead(
        Span<uint8>(buffer), written.Value(),
        [&](Span<const uint8> bytes) noexcept { return ReadJoinRejected(bytes, readRejected); });
    REQUIRE(ReadJoinRejected(Span<const uint8>(buffer, written.Value()), readRejected));
    CHECK(readRejected.reason == rejected.reason && readRejected.text == rejected.text);
    CHECK(readRejected.detail == rejected.detail && !readRejected.asksForTypes);
    // 마지막 byte가 목록을 청하는 표시다. 타입이 다를 때만 쓴다.
    buffer[written.Value() - 1] = 2;
    CHECK(!ReadJoinRejected(Span<const uint8>(buffer, written.Value()), readRejected));
    buffer[written.Value() - 1] = 1;
    CHECK(ReadJoinRejected(Span<const uint8>(buffer, written.Value()), readRejected) &&
          readRejected.asksForTypes);
    buffer[1] = static_cast<uint8>(NetCloseReason::ContentMismatch);
    CHECK(!ReadJoinRejected(Span<const uint8>(buffer, written.Value()), readRejected));
    rejected.asksForTypes = true;
    uint8 other[NetMaxSessionMessageBytes];
    CHECK(TryWriteJoinRejected(rejected, Span<uint8>(other)));
    rejected.reason = NetCloseReason::ContentMismatch;
    CHECK(TryWriteJoinRejected(rejected, Span<uint8>(other)).Error() == ErrorCode::InvalidArgument);
    buffer[1] = 0;
    CHECK(!ReadJoinRejected(Span<const uint8>(buffer, written.Value()), readRejected));
    buffer[1] = NetCloseReasonCount;
    CHECK(!ReadJoinRejected(Span<const uint8>(buffer, written.Value()), readRejected));
    CHECK(!TryWriteJoinRejected(NetJoinRejected{}, Span<uint8>(buffer)));

    uint8 resume[NetResumeTokenBytes] = {};
    resume[0] = 3;
    NetJoinAccepted accepted;
    accepted.playerId = 4;
    accepted.tickRate = 60;
    accepted.serverTick = 123'456;
    accepted.sendInterval = 2;
    accepted.stateChecks = NetCheckStateSums;
    accepted.rate = 64'000;
    accepted.worldNumber = 5;
    accepted.worldName = "/Game/Maps/Arena";
    accepted.worldOptions = "mode=ctf";
    accepted.resumeToken = Span<const uint8>(resume);
    accepted.resumed = true;
    written = TryWriteJoinAccepted(accepted, Span<uint8>(buffer));
    REQUIRE(written);
    NetJoinAccepted read;
    CheckOnlyWholeMessagesAreRead(
        Span<uint8>(buffer), written.Value(),
        [&](Span<const uint8> bytes) noexcept { return ReadJoinAccepted(bytes, read); });
    REQUIRE(ReadJoinAccepted(Span<const uint8>(buffer, written.Value()), read));
    CHECK(read.playerId == 4 && read.tickRate == 60 && read.serverTick == 123'456);
    CHECK(read.sendInterval == 2 && read.rate == 64'000 && read.worldNumber == 5);
    CHECK(read.stateChecks == NetCheckStateSums);
    CHECK(read.worldName == accepted.worldName && read.worldOptions == accepted.worldOptions);
    CHECK(SameBytes(read.resumeToken, accepted.resumeToken) && read.resumed);
    buffer[written.Value() - 1] = 2;
    CHECK(!ReadJoinAccepted(Span<const uint8>(buffer, written.Value()), read));
    // 종류, 번호, tick rate, tick, 간격 다음의 byte다. 모르는 검증을 켠 서버의 레코드는 읽을 수
    // 없다.
    constexpr usize ChecksOffset = 1 + 4 + 2 + 4 + 1;
    buffer[written.Value() - 1] = 1;
    REQUIRE(buffer[ChecksOffset] == NetCheckStateSums);
    buffer[ChecksOffset] = NetStateCheckMask;
    CHECK(ReadJoinAccepted(Span<const uint8>(buffer, written.Value()), read));
    CHECK(read.stateChecks == NetStateCheckMask);
    buffer[ChecksOffset] = NetStateCheckMask + 1;
    CHECK(!ReadJoinAccepted(Span<const uint8>(buffer, written.Value()), read));
    accepted.stateChecks = NetStateCheckMask + 1;
    CHECK(!TryWriteJoinAccepted(accepted, Span<uint8>(buffer)));
    accepted.stateChecks = 0;
    accepted.tickRate = 0;
    CHECK(!TryWriteJoinAccepted(accepted, Span<uint8>(buffer)));
}

TEST(NetSessionMessages_WorldMessagesKeepTheirKind) {
    uint8 buffer[16];
    auto written = TryWriteWorldReady(0x12345678, Span<uint8>(buffer));
    REQUIRE(written && written.Value() == 5);
    uint32 number = 0;
    NetPlayerStart start;
    CHECK(ReadWorldReady(Span<const uint8>(buffer, 5), number) && number == 0x12345678);
    CHECK(!ReadPlayerStart(Span<const uint8>(buffer, 5), start));
    CHECK(!ReadWorldReady(Span<const uint8>(buffer, 4), number));
    CHECK(!ReadWorldReady(Span<const uint8>(buffer, 6), number));
    CHECK(!TryWriteWorldReady(1, Span<uint8>(buffer, 4)));

    // 종류만 바꾼 WorldReady는 PlayerStart가 아니다. 한 byte가 모자란다.
    buffer[0] = static_cast<uint8>(NetSessionMessageKind::PlayerStart);
    CHECK(!ReadPlayerStart(Span<const uint8>(buffer, 5), start));
}

TEST(NetSessionMessages_PlayerStartSaysWhetherThereIsAPlayerState) {
    uint8 buffer[16];
    for (const bool hasPlayerState : {false, true}) {
        auto written = TryWritePlayerStart(
            {.worldNumber = 0x12345678, .hasPlayerState = hasPlayerState}, Span<uint8>(buffer));
        REQUIRE(written && written.Value() == 6);
        NetPlayerStart start;
        CHECK(ReadPlayerStart(Span<const uint8>(buffer, 6), start));
        CHECK(start.worldNumber == 0x12345678 && start.hasPlayerState == hasPlayerState);
        uint32 number = 0;
        CHECK(!ReadWorldReady(Span<const uint8>(buffer, 6), number));
        CHECK(!ReadPlayerStart(Span<const uint8>(buffer, 5), start));
        CHECK(!ReadPlayerStart(Span<const uint8>(buffer, 7), start));
    }

    NetPlayerStart start;
    buffer[5] = 2;
    CHECK(!ReadPlayerStart(Span<const uint8>(buffer, 6), start));
    CHECK(!TryWritePlayerStart({}, Span<uint8>(buffer, 5)));
}

TEST(NetServerStatus_RoundTripAndLimits) {
    uint8 query[NetStatusQueryBytes + 1];
    auto written = TryWriteStatusQuery(0x1122334455667788, Span<uint8>(query));
    REQUIRE(written && written.Value() == NetStatusQueryBytes);
    uint64 nonce = 0;
    CHECK(ReadStatusQuery(Span<const uint8>(query, NetStatusQueryBytes), nonce));
    CHECK(nonce == 0x1122334455667788);
    CHECK(!ReadStatusQuery(Span<const uint8>(query, NetStatusQueryBytes - 1), nonce));
    query[NetStatusQueryBytes] = 0;
    CHECK(!ReadStatusQuery(Span<const uint8>(query), nonce));
    query[1] = NetStatusFormatVersion + 1;
    CHECK(!ReadStatusQuery(Span<const uint8>(query, NetStatusQueryBytes), nonce));
    CHECK(TryWriteStatusQuery(1, Span<uint8>(query, 100)).Error() == ErrorCode::CapacityExceeded);

    // 가장 긴 상태다.
    const String name = Repeated('n', NetMaxServerNameBytes);
    const String world = Repeated('w', NetMaxWorldNameBytes);
    const String build = Repeated('b', NetMaxBuildIdBytes);
    const String value = Repeated('v', NetMaxSessionOptionValueBytes);
    NetServerStatus status;
    status.instance = 5;
    status.schemaHash = HashOf(1);
    status.contentHash = HashOf(2);
    status.publicKey.id.value.high = 3;
    status.publicKey.bytes[31] = 4;
    status.tickRate = 60;
    status.players = 7;
    status.maxPlayers = 100;
    status.requiresPassword = true;
    status.name = name.View();
    status.worldName = world.View();
    status.buildId = build.View();
    char keys[NetMaxSessionOptions] = {};
    for (uint32 index = 0; index + 1 < NetMaxSessionOptions; ++index) {
        keys[index] = static_cast<char>('a' + index);
        REQUIRE(status.attributes.TryAdd(StringView(&keys[index], 1), "12345678901234567890"));
    }

    // 15개로 315 byte다. 나머지 197 byte를 하나로 채운다.
    REQUIRE(status.attributes.TryAdd("z", StringView(value.Data(), 196)));
    uint8 buffer[NetMaxDatagramBytes];
    written = TryWriteStatusReply(9, status, Span<uint8>(buffer));
    REQUIRE(written && written.Value() < NetMaxDatagramBytes);
    NetServerStatus read;
    const auto reads = [&](Span<const uint8> bytes) noexcept {
        return ReadStatusReply(bytes, nonce, read);
    };
    CheckOnlyWholeMessagesAreRead(Span<uint8>(buffer), written.Value(), reads);
    REQUIRE(reads(Span<const uint8>(buffer, written.Value())));
    CHECK(nonce == 9 && read.instance == 5 && read.publicKey == status.publicKey);
    CHECK(read.schemaHash == status.schemaHash && read.contentHash == status.contentHash);
    CHECK(read.tickRate == 60 && read.players == 7 && read.maxPlayers == 100);
    CHECK(read.requiresPassword && read.name == status.name && read.buildId == status.buildId);
    CHECK(read.worldName == status.worldName && read.attributes.View().Size() == 16);

    NetServerStatus tooMany;
    REQUIRE(tooMany.attributes.TryAdd("a", value.View()));
    REQUIRE(tooMany.attributes.TryAdd("b", value.View()));
    CHECK(TryWriteStatusReply(1, tooMany, Span<uint8>(buffer)).Error() ==
          ErrorCode::InvalidArgument);
}

// 상대가 고른 byte로는 거절만 난다. 받아들인 것은 다시 써도 같은 내용이다.
TEST(NetSessionMessages_DamagedRequestsNeverBreakTheReader) {
    NetJoinRequest request;
    request.buildId = "build";
    request.playerName = "player";
    REQUIRE(request.options.TryAdd("team", "blue"));
    uint8 original[NetMaxSessionMessageBytes];
    auto written = TryWriteJoinRequest(request, Span<uint8>(original));
    REQUIRE(written);
    for (usize bit = 0; bit < written.Value() * 8; ++bit) {
        uint8 damaged[NetMaxSessionMessageBytes];
        for (usize index = 0; index < written.Value(); ++index) {
            damaged[index] = original[index];
        }

        damaged[bit / 8] = static_cast<uint8>(damaged[bit / 8] ^ (1U << (bit % 8)));
        const Span<const uint8> message(damaged, written.Value());
        NetJoinRequest read;
        if (!ReadJoinRequest(message, read)) {
            continue;
        }

        uint8 again[NetMaxSessionMessageBytes];
        auto rewritten = TryWriteJoinRequest(read, Span<uint8>(again));
        REQUIRE(rewritten);
        CHECK(SameBytes(Span<const uint8>(again, rewritten.Value()), message));
    }
}

TEST(NetSharedSecret_ProvesThePasswordForOneConnection) {
    auto serverKey = crypto::TryNewKeyId();
    REQUIRE(serverKey);
    auto server = NetSharedSecret::TryDerive("open sesame", serverKey.Value());
    auto client = NetSharedSecret::TryDerive("open sesame", serverKey.Value());
    auto wrong = NetSharedSecret::TryDerive("open sesamE", serverKey.Value());
    REQUIRE(server && client && wrong);
    uint8 hash[32] = {};
    uint8 proof[NetSharedSecretProofBytes];
    REQUIRE(client.Value().TryProve(Span<const uint8>(hash), Span<uint8>(proof)));
    CHECK(server.Value().Verify(Span<const uint8>(hash), Span<const uint8>(proof)));
    CHECK(!wrong.Value().Verify(Span<const uint8>(hash), Span<const uint8>(proof)));
    CHECK(!server.Value().Verify(Span<const uint8>(hash), Span<const uint8>(proof, 31)));
    CHECK(!server.Value().Verify(Span<const uint8>(hash), {}));
    // 다른 연결에서 다시 쓸 수 없다.
    hash[0] = 1;
    CHECK(!server.Value().Verify(Span<const uint8>(hash), Span<const uint8>(proof)));

    CHECK(NetSharedSecret::TryDerive("", serverKey.Value()).Error() == ErrorCode::InvalidArgument);
    CHECK(NetSharedSecret::TryDerive("x", crypto::KeyId{}).Error() == ErrorCode::InvalidArgument);
    const NetSharedSecret empty;
    CHECK(empty.TryProve(Span<const uint8>(hash), Span<uint8>(proof)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(!empty.Verify(Span<const uint8>(hash), Span<const uint8>(proof)));
}

} // namespace net_session_messages_tests_file
} // namespace rocks::net::test
