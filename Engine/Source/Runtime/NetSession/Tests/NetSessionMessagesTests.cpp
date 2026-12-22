#include <TestSupport/Test.h>
#include <Core/Text/String.h>
#include <NetBase/NetMemory.h>
#include <NetSession/NetAuthProvider.h>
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

TEST(NetSessionMessages_JoinRequestRoundTrip) {
    const uint8 token[] = {1, 2, 3, 4, 5};
    uint8 resume[NetResumeTokenBytes] = {};
    resume[31] = 9;
    NetJoinRequest request;
    request.buildId = "2026.12.22-main";
    request.playerName = "가나다";
    request.schemaHash = HashOf(7);
    request.contentHash = HashOf(8);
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
    const String value = Repeated('v', NetMaxJoinOptionValueBytes);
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

    NetJoinOptions options;
    CHECK(options.TryAdd("", "x").Error() == ErrorCode::InvalidArgument);
    CHECK(options.TryAdd("a\t", "x").Error() == ErrorCode::InvalidArgument);
    CHECK(options.TryAdd("a", "x\n").Error() == ErrorCode::InvalidArgument);
    char keys[NetMaxJoinOptions + 1] = {};
    for (uint32 index = 0; index < NetMaxJoinOptions; ++index) {
        keys[index] = static_cast<char>('a' + index);
        REQUIRE(options.TryAdd(StringView(&keys[index], 1), "1"));
    }

    CHECK(options.TryAdd("a", "2").Error() == ErrorCode::InvalidArgument);
    CHECK(options.TryAdd("z", "2").Error() == ErrorCode::CapacityExceeded);
    CHECK(options.View().Size() == NetMaxJoinOptions);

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
    CHECK(readRejected.detail == rejected.detail);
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
    CHECK(read.worldName == accepted.worldName && read.worldOptions == accepted.worldOptions);
    CHECK(SameBytes(read.resumeToken, accepted.resumeToken) && read.resumed);
    buffer[written.Value() - 1] = 2;
    CHECK(!ReadJoinAccepted(Span<const uint8>(buffer, written.Value()), read));
    accepted.tickRate = 0;
    CHECK(!TryWriteJoinAccepted(accepted, Span<uint8>(buffer)));
}

TEST(NetSessionMessages_WorldMessagesKeepTheirKind) {
    uint8 buffer[16];
    auto written =
        TryWriteWorldMessage(NetSessionMessageKind::WorldReady, 0x12345678, Span<uint8>(buffer));
    REQUIRE(written && written.Value() == 5);
    uint32 number = 0;
    const Span<const uint8> message(buffer, 5);
    CHECK(ReadWorldMessage(NetSessionMessageKind::WorldReady, message, number));
    CHECK(number == 0x12345678);
    CHECK(!ReadWorldMessage(NetSessionMessageKind::PlayerStart, message, number));
    CHECK(
        !ReadWorldMessage(NetSessionMessageKind::WorldReady, Span<const uint8>(buffer, 4), number));
    CHECK(!TryWriteWorldMessage(NetSessionMessageKind::JoinRequest, 1, Span<uint8>(buffer)));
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
