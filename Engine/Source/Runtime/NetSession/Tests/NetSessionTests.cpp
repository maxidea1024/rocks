#include <TestSupport/Test.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <NetSession/NetServerBrowser.h>
#include <NetSession/NetSessionStats.h>
#include <NetTestFixtures/NetSessionBed.h>
#include <NetTransport/NetFrameReader.h>
#include <NetTransport/NetMessageHead.h>
#include <NetTransport/NetTransportStats.h>

namespace rocks::net::test {
namespace net_session_tests_file {
namespace {

constexpr uint64 SessionSecond = 1'000'000'000;
constexpr uint32 SessionTicksPerSecond = 60;
constexpr uint8 GameMessageKind = NetFirstClientMessageKind;

struct ServerGame final : public NetSessionServerHandler {
    Result<void> ApproveJoin(NetSessionPlayer& player,
                             StringBuilderBase& reason) noexcept override {
        ++approvals;
        if (closeInApprove) {
            player.Connection().Close(NetCloseReason::Kicked);
        }

        if (refusal.IsEmpty()) {
            return Result<void>::Success();
        }

        CHECK(reason.TryAppend(refusal));
        return Result<void>::Failure(ErrorCode::PermissionDenied);
    }

    void OnPlayerReady(NetSessionPlayer& player) noexcept override {
        ++ready;
        if (startPlayers) {
            CHECK(session->TryStartPlayer(player, true));
        }
    }

    void OnPlayerLeft(NetSessionPlayer& player) noexcept override {
        ++left;
        leftReason = player.Connection().CloseReason();
        CHECK(player.UserData() == userData);
    }

    NetFrameOutcome OnFrame(NetSessionPlayer&, NetFrameKind kind,
                            NetBitReader& reader) noexcept override {
        ++frames;
        (void)reader.ReadBits(8);
        return kind == NetFrameKind::Datagram ? NetFrameOutcome::Accepted
                                              : NetFrameOutcome::Rejected;
    }

    void OnStabilityChanged(NetSessionPlayer&, bool unstable) noexcept override {
        (unstable ? unstableCount : stableCount) += 1;
    }

    void DescribeServer(NetServerStatus& status) noexcept override {
        ++described;
        status.name = name.IsEmpty() ? status.name : name;
        CHECK(status.attributes.TryAdd("mode", "ctf"));
    }

    NetFrameOutcome OnMessage(NetSessionPlayer&, Span<const uint8> message) noexcept override {
        ++messages;
        return message[0] == GameMessageKind ? NetFrameOutcome::Accepted
                                             : NetFrameOutcome::Rejected;
    }

    NetSessionServer* session = nullptr;
    void* userData = nullptr;
    StringView refusal;
    NetCloseReason leftReason = NetCloseReason::None;
    uint32 approvals = 0;
    uint32 ready = 0;
    uint32 left = 0;
    uint32 messages = 0;
    uint32 frames = 0;
    uint32 unstableCount = 0;
    uint32 stableCount = 0;
    uint32 described = 0;
    StringView name;
    bool startPlayers = true;
    bool closeInApprove = false;
};

struct ClientGame final : public NetSessionClientHandler {
    void OnJoinAccepted(const NetJoinAccepted& message) noexcept override {
        ++accepted;
        CHECK(session->Accepted() == &message);
        if (reportReady) {
            CHECK(session->TryReportWorldReady());
        }
    }

    void OnPlayerStart(const NetPlayerStart& start) noexcept override {
        ++started;
        hasPlayerState = start.hasPlayerState;
    }

    void OnSessionClosed(const NetSessionEnd& end) noexcept override {
        ++closed;
        reason = end.reason;
        byServer = end.byServer;
        beforeJoin = end.beforeJoin;
        CHECK(text.TryAssign(end.text));
        CHECK(detail.TryAssign(end.detail));
    }

    // 입력처럼 tick마다 frame 하나를 보낸다.
    bool WriteFrames(NetConnection&, NetPacketWriter& packet, uint32) noexcept override {
        if (sendFrames) {
            NetBitWriter& bits = packet.BeginFrame(NetFrameKind::Datagram);
            bits.WriteBits(1, 8);
            framesWritten += packet.EndFrame() ? 1 : 0;
        }

        return false;
    }

    NetFrameOutcome OnMessage(NetConnection&, Span<const uint8>) noexcept override {
        ++messages;
        return NetFrameOutcome::Accepted;
    }

    NetSessionClient* session = nullptr;
    String text{NetAllocator()};
    String detail{NetAllocator()};
    NetCloseReason reason = NetCloseReason::None;
    uint32 accepted = 0;
    uint32 started = 0;
    bool hasPlayerState = false;
    uint32 closed = 0;
    uint32 messages = 0;
    uint32 framesWritten = 0;
    bool sendFrames = false;
    bool reportReady = true;
    bool byServer = false;
    bool beforeJoin = false;
};

// 결과를 시험이 정한 때에 준다.
struct DelayedAuth final : public NetAuthProvider {
    void BeginVerify(uint64 number, Span<const uint8> token, const NetAuthContext& context,
                     NetAuthSink& target) noexcept override {
        ++begun;
        request = number;
        tokenBytes = token.Size();
        hasContext = context.handshakeHash.Size() != 0 && !context.playerName.IsEmpty();
        sink = &target;
    }

    void CancelVerify(uint64 number) noexcept override {
        ++cancelled;
        CHECK(number == request);
    }

    void Finish(StringView account, StringView displayName, uint32 flags) noexcept {
        NetAuthResult result;
        REQUIRE(result.account.TryAssign(account));
        REQUIRE(result.displayName.TryAssign(displayName));
        result.flags = flags;
        sink->OnVerified(request, Result<NetAuthResult>::Success(Move(result)));
    }

    NetAuthSink* sink = nullptr;
    uint64 request = 0;
    usize tokenBytes = 0;
    uint32 begun = 0;
    uint32 cancelled = 0;
    bool hasContext = false;
};

// 서버와 접속하는 쪽이 같이 쿠킹한 콘텐츠의 해시다.
NetSessionHash CookedContent() noexcept {
    NetSessionHash hash;
    hash.bytes[0] = 0xC0;
    return hash;
}

// 살아 있는 동안 세션이 남긴 경고를 센다.
class SessionWarnings final : public RuntimeLogSink {
public:
    SessionWarnings() noexcept {
        REQUIRE(logs_.AddSink(*this));
        REQUIRE(logs_.Start());
    }

    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.category == StringView("NetSession") && event.level == LogLevel::Warning) {
            ++count;
            CHECK(last.TryAssign(event.message));
        }

        return Result<void>::Success();
    }

    Result<void> Flush() noexcept override {
        return Result<void>::Success();
    }

    uint32 count = 0;
    String last{NetAllocator()};

private:
    static LogSystemConfig Immediate() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Sync;
        return config;
    }

    SystemAllocator allocator_;
    LogSystem logs_{allocator_, Immediate()};
    LogInstallScope installed_{logs_};
};

// 서버 하나와 접속하는 쪽 최대 넷이다. 시험은 desc를 고치고 Start한다.
struct Table {
    Table() noexcept {
        desc.server.contentHash = CookedContent();
        desc.server.auth = &openAuth;
        desc.server.worldName = "/Game/Maps/Arena";
        desc.server.worldOptions = "mode=ctf";
        desc.server.describeMismatch = true;
        desc.seed = rocks::test::CurrentSeed();
    }

    void Start() noexcept {
        REQUIRE(bed.TryInitialize(Move(desc), game));
        game.session = &bed.Server();
    }

    // 실패하면 시험이 실패하고 null이다.
    NetSessionClient* Join(uint32 index, NetSessionClientDesc client = {}) noexcept {
        if (client.request.playerName.IsEmpty()) {
            client.request.playerName = "Kim";
        }

        // 정하지 않으면 같은 콘텐츠다.
        if (sendsContentHash && client.request.contentHash == NetSessionHash{}) {
            client.request.contentHash = CookedContent();
        }

        auto joined = bed.TryJoin(Move(client), clients[index]);
        CHECK(joined);
        clients[index].session = joined ? joined.Value() : nullptr;
        return clients[index].session;
    }

    bool RunUntilPlaying(uint32 index, uint32 seconds = 2) noexcept {
        return bed.RunUntil([&]() noexcept { return clients[index].started == 1; },
                            seconds * SessionTicksPerSecond);
    }

    bool RunUntilClosed(uint32 index, uint32 seconds = 2) noexcept {
        return bed.RunUntil([&]() noexcept { return clients[index].closed == 1; },
                            seconds * SessionTicksPerSecond);
    }

    // 접속이 이 사유로 거절되고 서버에 아무것도 남지 않는다.
    void CheckRejected(uint32 index, NetCloseReason reason) noexcept {
        REQUIRE(RunUntilClosed(index));
        CHECK(clients[index].reason == reason && clients[index].accepted == 0);
        CHECK(clients[index].byServer && clients[index].beforeJoin);
        CHECK(HostTotal(NetSessionRejectedStat(reason)) == 1);
        bed.Run(3 * SessionTicksPerSecond);
        CHECK(PlayerCount() == 0 && game.left == 0);
    }

    uint64 HostTotal(const NetStat& stat) noexcept {
        return bed.Server().Endpoint().Stats().Host().Total(stat);
    }

    uint32 PlayerCount() noexcept {
        uint32 count = 0;
        bed.Server().ForEachPlayer([&](NetSessionPlayer&) noexcept { ++count; });
        return count;
    }

    // 없으면 null이다.
    NetSessionPlayer* OnlyPlayer() noexcept {
        NetSessionPlayer* found = nullptr;
        bed.Server().ForEachPlayer([&](NetSessionPlayer& player) noexcept {
            CHECK(found == nullptr);
            found = &player;
        });
        return found;
    }

    NetAuthNone openAuth;
    DelayedAuth delayedAuth;
    NetSessionBedDesc desc;
    ServerGame game;
    ClientGame clients[4];
    // 거짓이면 쿠킹하지 않은 클라이언트처럼 해시 없이 접속한다.
    bool sendsContentHash = true;
    NetSessionBed bed; // 위의 것들보다 먼저 없어진다
};

// 서버를 찾는 쪽이다. 마지막으로 찾은 것을 적어 둔다.
struct Search final : public NetServerBrowserHandler {
    bool Start(Table& table, uint16 port = NetDefaultGamePort, uint16 portCount = 1) noexcept {
        NetServerBrowserDesc desc;
        desc.memoryNetwork = &table.bed.Network();
        desc.lanPort = port;
        desc.lanPortCount = portCount;
        return static_cast<bool>(browser.TryInitialize(desc, *this));
    }

    void Run(Table& table, uint32 ticks) noexcept {
        for (uint32 tick = 0; tick < ticks; ++tick) {
            CHECK(browser.Update());
            table.bed.Step();
        }
    }

    bool RunUntilFinished(Table& table) noexcept {
        for (uint32 tick = 0; tick < 3 * SessionTicksPerSecond && finishedCount == 0; ++tick) {
            Run(table, 1);
        }

        return finishedCount == 1;
    }

    void OnServerFound(uint32, const NetFoundServer& server) noexcept override {
        ++found;
        status = server.status;
        address = server.address;
        rttNs = server.rttNs;
        CHECK(name.TryAssign(server.status.name));
        CHECK(world.TryAssign(server.status.worldName));
        CHECK(mode.TryAssign(server.status.attributes.Find("mode")));
    }

    void OnQueryFinished(uint32 query, uint32 serverCount) noexcept override {
        ++finishedCount;
        finishedQuery = query;
        finishedServers = serverCount;
    }

    NetServerStatus status; // 글은 콜백 뒤에 쓰지 않는다
    String name{NetAllocator()};
    String world{NetAllocator()};
    String mode{NetAllocator()};
    NetAddress address;
    uint64 rttNs = 0;
    uint32 found = 0;
    uint32 finishedCount = 0;
    uint32 finishedQuery = 0;
    uint32 finishedServers = 0;
    NetServerBrowser browser;
};

void SendByte(NetConnection& connection, uint8 kind) noexcept {
    CHECK(connection.TrySendMessage(Span<const uint8>(&kind, 1)));
}

// 없으면 비어 있고, 접속이 InvalidArgument나 AuthFailed로 드러난다.
SharedPtr<const NetSharedSecret> Share(NetSharedSecret secret) noexcept {
    auto made = SharedPtr<NetSharedSecret>::TryMake(NetAllocator(), Move(secret));
    return made ? SharedPtr<const NetSharedSecret>(made.Value()) : nullptr;
}

} // namespace

TEST(NetSession_JoinsAndStartsPlaying) {
    Table table;
    table.desc.server.limits.maxPlayers = 4;
    table.desc.server.tickRate = SessionTicksPerSecond;
    table.desc.server.sendInterval = 2;
    table.Start();
    NetSessionClientDesc desc;
    desc.request.buildId = "test-build";
    desc.request.platform = NetPlatform::Linux;
    REQUIRE(desc.request.options.TryAdd("team", "blue"));
    NetSessionClient* client = table.Join(0, Move(desc));
    REQUIRE(client != nullptr);
    CHECK(client->State() == NetSessionClientState::Connecting && client->Accepted() == nullptr);
    CHECK(client->TryReportWorldReady().Error() == ErrorCode::NotReady);
    REQUIRE(table.RunUntilPlaying(0));

    CHECK(client->State() == NetSessionClientState::Playing);
    REQUIRE(client->Accepted() != nullptr);
    const NetJoinAccepted& accepted = *client->Accepted();
    NetSessionPlayer* player = table.OnlyPlayer();
    REQUIRE(player != nullptr);
    CHECK(accepted.playerId == player->Id() && accepted.worldNumber == 1);
    CHECK(accepted.worldName == StringView("/Game/Maps/Arena"));
    CHECK(accepted.worldOptions == StringView("mode=ctf"));
    CHECK(accepted.tickRate == SessionTicksPerSecond && accepted.sendInterval == 2);
    CHECK(accepted.serverTick != 0 && accepted.resumeToken.Size() == NetResumeTokenBytes);
    CHECK(player->State() == NetPlayerState::Playing && player->HasJoined());
    CHECK(player->Name() == StringView("Kim") && player->Account().IsEmpty());
    CHECK(player->Request().options.Find("team") == StringView("blue"));
    CHECK(player->Request().buildId == StringView("test-build"));
    CHECK(table.bed.Server().FindPlayer(player->Id()) == player);
    CHECK(table.bed.Server().FindPlayer(player->Id() + 100) == nullptr);
    CHECK(table.bed.Server().SeatCount() == 1);
    CHECK(table.game.approvals == 1 && table.game.ready == 1);
    CHECK(table.HostTotal(StatSessionJoinAccepted) == 1);
    CHECK(client->TryReportWorldReady().Error() == ErrorCode::NotReady);
    CHECK(table.bed.Server().TryStartPlayer(*player, true).Error() == ErrorCode::NotReady);

    // 게임 메시지가 양쪽으로 간다.
    SendByte(*client->Connection(), GameMessageKind);
    SendByte(player->Connection(), GameMessageKind);
    table.bed.Run(10);
    CHECK(table.game.messages == 1 && table.clients[0].messages == 1);

    // 나가면 서버가 바로 안다.
    int marker = 0;
    table.game.userData = &marker;
    player->SetUserData(&marker);
    client->Disconnect();
    REQUIRE(table.RunUntilClosed(0));
    table.bed.Run(10);
    CHECK(table.clients[0].reason == NetCloseReason::Quit && !table.clients[0].byServer);
    CHECK(!table.clients[0].beforeJoin && client->Connection() == nullptr);
    CHECK(table.game.left == 1 && table.game.leftReason == NetCloseReason::Quit);
    CHECK(table.PlayerCount() == 0 && table.bed.Server().SeatCount() == 0);
    client->Disconnect();
}

TEST(NetSession_ServerWaitsBeforeStartingAPlayer) {
    Table table;
    table.Start();
    table.game.startPlayers = false;
    table.clients[0].reportReady = false;
    NetSessionClient* client = table.Join(0);
    REQUIRE(client != nullptr);
    REQUIRE(table.bed.RunUntil(
        [&]() noexcept { return client->State() == NetSessionClientState::Loading; }, 60));
    NetSessionPlayer* player = table.OnlyPlayer();
    REQUIRE(player != nullptr);
    CHECK(player->State() == NetPlayerState::Loading);
    CHECK(table.bed.Server().TryStartPlayer(*player, true).Error() == ErrorCode::NotReady);
    CHECK(client->TryReportWorldReady());
    table.bed.Run(30);
    CHECK(player->State() == NetPlayerState::Ready && table.game.ready == 1);
    CHECK(client->State() == NetSessionClientState::Syncing && table.clients[0].started == 0);
    CHECK(table.bed.Server().TryStartPlayer(*player, false));
    CHECK(table.RunUntilPlaying(0));
    CHECK(table.clients[0].started == 1 && !table.clients[0].hasPlayerState);
}

TEST(NetSession_RejectsDifferentBuildsWithAnExplanation) {
    for (uint32 round = 0; round < 2; ++round) {
        const bool described = round == 0;
        Table table;
        table.desc.server.describeMismatch = described;
        table.desc.server.schemaHash.bytes[0] = 0xAB;
        table.Start();
        table.Join(0);
        table.CheckRejected(0, NetCloseReason::SchemaMismatch);
        const StringView detail = table.clients[0].detail.View();
        CHECK(detail.IsEmpty() == !described);
        CHECK(!described || detail == StringView("server ab00000000000000, client none"));
        CHECK(table.game.approvals == 0);
    }
}

// 콘텐츠가 다르면 레벨에 놓인 객체의 값이 어긋난다. 어느 쪽이든 값이 없으면 견줄 수 없으므로 같이
// 없어도 들이지 않는다.
TEST(NetSession_RejectsContentItCannotMatch) {
    struct Case {
        bool serverCooked;
        bool clientCooked;
        const char* detail;
    };
    const Case cases[] = {{true, false, "server c000000000000000, client none"},
                          {false, true, "server none, client c000000000000000"},
                          {false, false, "server none, client none"}};
    for (const Case& each : cases) {
        Table table;
        table.desc.server.contentHash = each.serverCooked ? CookedContent() : NetSessionHash{};
        table.sendsContentHash = each.clientCooked;
        table.Start();
        table.Join(0);
        table.CheckRejected(0, NetCloseReason::ContentMismatch);
        CHECK(table.clients[0].detail.View() == StringView(each.detail));
        CHECK(table.game.approvals == 0);
    }

    // 마지막 byte만 다르다.
    Table table;
    table.Start();
    NetSessionClientDesc desc;
    desc.request.contentHash = CookedContent();
    desc.request.contentHash.bytes[NetSessionHashBytes - 1] = 1;
    table.Join(0, Move(desc));
    table.CheckRejected(0, NetCloseReason::ContentMismatch);
}

// 두 쪽이 요약을 실었으면 한쪽만 덜 쿠킹한 것과 내용이 다른 것을 가린다. 모르면 추측하지 않는다.
TEST(NetSession_SaysHowTheContentDiffers) {
    struct Case {
        NetContentSummary client;
        const char* detail;
    };
    const Case cases[] = {
        {{12, 7},
         "server c000000000000000 of 12 assets, client d000000000000000 of 12 assets; the "
         "assets are the same but the data of some differs"},
        {{11, 7},
         "server c000000000000000 of 12 assets, client d000000000000000 of 11 assets; the "
         "two sides did not cook the same assets"},
        {{12, 8},
         "server c000000000000000 of 12 assets, client d000000000000000 of 12 assets; the "
         "two sides did not cook the same assets"},
        {{}, "server c000000000000000 of 12 assets, client d000000000000000"}};
    for (const Case& each : cases) {
        Table table;
        table.desc.server.content = {12, 7};
        table.Start();
        NetSessionClientDesc desc;
        desc.request.contentHash.bytes[0] = 0xD0;
        desc.request.content = each.client;
        table.Join(0, Move(desc));
        table.CheckRejected(0, NetCloseReason::ContentMismatch);
        CHECK(table.clients[0].detail.View() == StringView(each.detail));
    }
}

// 검사를 끈 서버는 모두 받되, 다른 상대마다 경고를 남긴다. 타입의 검사는 끄지 않는다.
TEST(NetSession_LetsOtherContentInWhenAsked) {
    Table table;
    table.desc.server.skipContentCheck = true;
    table.Start();
    SessionWarnings warnings;
    table.Join(0);
    REQUIRE(table.RunUntilPlaying(0));
    CHECK(warnings.count == 0);

    table.sendsContentHash = false;
    table.Join(1);
    REQUIRE(table.RunUntilPlaying(1));
    CHECK(warnings.count == 1);
    CHECK(warnings.last.View().Contains("server c000000000000000, client none"));

    NetSessionClientDesc desc;
    desc.request.schemaHash.bytes[0] = 1;
    table.Join(2, Move(desc));
    REQUIRE(table.RunUntilClosed(2));
    CHECK(table.clients[2].reason == NetCloseReason::SchemaMismatch);
    CHECK(warnings.count == 1 && table.PlayerCount() == 2);
}

// 쿠킹하지 않은 편집기에서 서버와 클라이언트를 함께 돌릴 때다. 다르다는 증거가 없으므로 경고하지
// 않는다.
TEST(NetSession_UncookedSidesPlayWithoutTheCheck) {
    Table table;
    table.desc.server.contentHash = {};
    table.desc.server.skipContentCheck = true;
    table.sendsContentHash = false;
    table.Start();
    SessionWarnings warnings;
    table.Join(0);
    REQUIRE(table.RunUntilPlaying(0));
    CHECK(warnings.count == 0);
}

TEST(NetSession_FullServerTurnsPlayersAway) {
    Table table;
    table.desc.server.limits.maxPlayers = 1;
    table.Start();
    NetSessionClient* first = table.Join(0);
    REQUIRE(first != nullptr);
    REQUIRE(table.RunUntilPlaying(0));
    table.Join(1);
    REQUIRE(table.RunUntilClosed(1));
    CHECK(table.clients[1].reason == NetCloseReason::ServerFull);
    CHECK(table.clients[0].closed == 0 && table.bed.Server().SeatCount() == 1);

    // 자리가 나면 들어온다.
    first->Disconnect();
    REQUIRE(table.RunUntilClosed(0));
    table.bed.Run(10);
    table.Join(2);
    CHECK(table.RunUntilPlaying(2));
}

// 승인을 기다리는 접속도 자리를 차지한다. 그렇지 않으면 승인이 한꺼번에 끝날 때 정원을 넘는다.
TEST(NetSession_PlayersBeingVerifiedHoldASeat) {
    Table table;
    table.desc.server.auth = &table.delayedAuth;
    table.desc.server.limits.maxPlayers = 1;
    table.Start();
    table.Join(0);
    REQUIRE(table.bed.RunUntil([&]() noexcept { return table.delayedAuth.begun == 1; }, 60));
    CHECK(table.bed.Server().SeatCount() == 1);
    table.Join(1);
    REQUIRE(table.RunUntilClosed(1));
    CHECK(table.clients[1].reason == NetCloseReason::ServerFull);
    CHECK(table.delayedAuth.begun == 1);
    table.delayedAuth.Finish("steam:1", "", 0);
    CHECK(table.RunUntilPlaying(0));
}

TEST(NetSession_VerifiedIdentityReplacesTheRequestedName) {
    Table table;
    table.desc.server.auth = &table.delayedAuth;
    table.Start();
    const uint8 token[] = {1, 2, 3};
    NetSessionClientDesc desc;
    desc.request.token = Span<const uint8>(token);
    table.Join(0, Move(desc));
    REQUIRE(table.bed.RunUntil([&]() noexcept { return table.delayedAuth.begun == 1; }, 60));
    CHECK(table.delayedAuth.tokenBytes == 3 && table.delayedAuth.hasContext);
    REQUIRE(table.OnlyPlayer() != nullptr);
    CHECK(table.OnlyPlayer()->State() == NetPlayerState::Verifying);
    table.bed.Run(30);
    CHECK(table.clients[0].accepted == 0);
    table.delayedAuth.Finish("steam:76561", "Lee", NetAuthAdmin);
    // 같은 요청의 두 번째 결과는 버린다.
    table.delayedAuth.Finish("steam:0", "Nobody", 0);
    REQUIRE(table.RunUntilPlaying(0));
    NetSessionPlayer* player = table.OnlyPlayer();
    REQUIRE(player != nullptr);
    CHECK(player->Name() == StringView("Lee") && player->Account() == StringView("steam:76561"));
    CHECK(player->AuthFlags() == NetAuthAdmin && player->Request().token.IsEmpty());
    CHECK(player->Request().playerName == StringView("Kim"));
    CHECK(table.game.approvals == 1 && table.delayedAuth.cancelled == 0);
}

TEST(NetSession_FailedVerificationsAreRejected) {
    for (uint32 round = 0; round < 2; ++round) {
        Table table;
        table.desc.server.auth = &table.delayedAuth;
        table.Start();
        table.Join(0);
        REQUIRE(table.bed.RunUntil([&]() noexcept { return table.delayedAuth.begun == 1; }, 60));
        if (round == 0) {
            table.delayedAuth.sink->OnVerified(
                table.delayedAuth.request,
                Result<NetAuthResult>::Failure(ErrorCode::PermissionDenied));
        } else {
            // 서비스가 준 이름도 그대로 믿지 않는다.
            table.delayedAuth.Finish("steam:1", "bad\nname", 0);
        }

        table.CheckRejected(0, NetCloseReason::AuthFailed);
        CHECK(table.game.approvals == 0 && table.delayedAuth.cancelled == 0);
    }
}

TEST(NetSession_VerificationHasADeadline) {
    Table table;
    table.desc.server.auth = &table.delayedAuth;
    table.desc.server.limits.authTimeoutMs = 1'000;
    table.Start();
    table.Join(0);
    table.CheckRejected(0, NetCloseReason::AuthTimeout);
    CHECK(table.delayedAuth.cancelled == 1);
    // 늦은 답은 아무 일도 하지 않는다.
    table.delayedAuth.Finish("steam:1", "", 0);
    CHECK(table.game.approvals == 0);
}

// 멈춘 시간은 신원 확인의 시한에 들지 않는다.
TEST(NetSession_VerificationWaitsThroughAStall) {
    for (const bool answers : {true, false}) {
        Table table;
        table.desc.server.auth = &table.delayedAuth;
        table.desc.server.limits.authTimeoutMs = 1'000;
        table.Start();
        table.Join(0);
        REQUIRE(table.bed.RunUntil([&]() noexcept { return table.delayedAuth.begun == 1; }, 60));
        table.bed.Run(SessionTicksPerSecond / 2);
        CHECK(table.bed.Server().Receive(table.bed.Tick()));
        table.bed.StallServer(5 * SessionTicksPerSecond);
        CHECK(table.bed.Server().Send(table.bed.Tick()));
        table.bed.Run(2);
        CHECK((table.delayedAuth.cancelled == 0 && table.clients[0].closed == 0));
        if (answers) {
            table.delayedAuth.Finish("steam:1", "", 0);
            CHECK(table.RunUntilPlaying(0));
        } else {
            CHECK(table.RunUntilClosed(0, 1));
            CHECK(table.clients[0].reason == NetCloseReason::AuthTimeout);
        }
    }
}

TEST(NetSession_LeavingWhileBeingVerifiedCancelsIt) {
    Table table;
    table.desc.server.auth = &table.delayedAuth;
    table.Start();
    NetSessionClient* client = table.Join(0);
    REQUIRE(client != nullptr);
    REQUIRE(table.bed.RunUntil([&]() noexcept { return table.delayedAuth.begun == 1; }, 60));
    client->Disconnect();
    table.bed.Run(20);
    CHECK(table.delayedAuth.cancelled == 1 && table.PlayerCount() == 0);
    CHECK(table.bed.Server().SeatCount() == 0 && table.game.left == 0);
    table.delayedAuth.Finish("steam:1", "", 0);
    CHECK(table.game.approvals == 0);
}

TEST(NetSession_DestroyingTheServerCancelsVerifications) {
    DelayedAuth auth;
    {
        Table table;
        table.desc.server.auth = &auth;
        table.Start();
        table.Join(0);
        REQUIRE(table.bed.RunUntil([&]() noexcept { return auth.begun == 1; }, 60));
    }

    CHECK(auth.cancelled == 1);
}

TEST(NetSession_GameRulesRefuseWithAReason) {
    Table table;
    table.Start();
    table.game.refusal = "이 방은 닫혔습니다";
    table.Join(0);
    table.CheckRejected(0, NetCloseReason::Rejected);
    CHECK(table.clients[0].text.View() == StringView("이 방은 닫혔습니다"));
    CHECK(table.game.approvals == 1);
}

// 신원을 확인하는 사이 서버가 다음 World를 열며 타입이 늘었다. 앞의 해시로 들인 접속자는 새 표의
// 레코드를 읽지 못한다.
TEST(NetSession_BuildIsCheckedAgainAfterTheVerification) {
    Table table;
    table.desc.server.auth = &table.delayedAuth;
    table.Start();
    table.Join(0);
    REQUIRE(table.bed.RunUntil([&]() noexcept { return table.delayedAuth.begun == 1; }, 60));
    NetSessionServer& server = table.bed.Server();
    REQUIRE(server.TrySetWorld("/Game/Maps/Next", ""));
    NetSessionHash grown = server.SchemaHash();
    grown.bytes[0] ^= 1;
    server.SetSchemaHash(grown);
    table.delayedAuth.Finish("steam:1", "", 0);
    table.CheckRejected(0, NetCloseReason::SchemaMismatch);
    CHECK(table.game.approvals == 0 && table.delayedAuth.cancelled == 0);
}

// 결과를 준 요청은 다시 취소하지 않는다. provider는 결과를 주면서 요청을 지울 수 있다.
TEST(NetSession_ClosingInsideTheApprovalWins) {
    Table table;
    table.desc.server.auth = &table.delayedAuth;
    table.Start();
    table.game.closeInApprove = true;
    table.Join(0);
    REQUIRE(table.bed.RunUntil([&]() noexcept { return table.delayedAuth.begun == 1; }, 60));
    table.delayedAuth.Finish("steam:1", "", 0);
    REQUIRE(table.RunUntilClosed(0));
    CHECK(table.clients[0].reason == NetCloseReason::Kicked && table.clients[0].accepted == 0);
    table.bed.Run(10);
    CHECK(table.game.approvals == 1 && table.game.left == 0 && table.PlayerCount() == 0);
    CHECK(table.delayedAuth.cancelled == 0);
}

// 거절을 듣지 않는 상대가 자리를 차지하고 남지 못한다.
TEST(NetSession_RejectedConnectionsDoNotPileUp) {
    Table table;
    table.desc.server.limits.maxPending = 2;
    table.Start();
    for (uint32 index = 0; index < 3; ++index) {
        NetSessionClientDesc desc;
        desc.request.schemaHash.bytes[0] = 1;
        NetSessionClient* client = table.Join(index, Move(desc));
        REQUIRE(client != nullptr);
        const uint64 before =
            table.HostTotal(NetSessionRejectedStat(NetCloseReason::SchemaMismatch));
        REQUIRE(table.bed.RunUntil(
            [&]() noexcept {
                return table.HostTotal(NetSessionRejectedStat(NetCloseReason::SchemaMismatch)) >
                       before;
            },
            60));
        // 거절을 받은 그 자리에서 사라진다.
        table.bed.SetStalled(*client, true);
    }

    // 1초 안이라 CloseAfterMessages의 시한(2초)은 아직 오지 않았다.
    uint32 waiting = 0;
    table.bed.Server().ForEachPlayer([&](NetSessionPlayer& player) noexcept {
        waiting += player.Connection().State() == NetConnectionState::Open ? 1 : 0;
    });
    CHECK(waiting <= 2);
    table.Join(3);
    CHECK(table.RunUntilPlaying(3));
}

// 한꺼번에 몰려온 정상 접속은 기다리는 연결의 한도에 걸리지 않는다. 요청이 이미 와 있다.
TEST(NetSession_BurstOfJoinsIsNotEvicted) {
    Table table;
    table.desc.server.limits.maxPending = 1;
    table.Start();
    for (uint32 index = 0; index < 4; ++index) {
        table.Join(index);
    }

    for (uint32 index = 0; index < 4; ++index) {
        CHECK(table.RunUntilPlaying(index));
    }

    CHECK(table.HostTotal(StatSessionJoinPendingTimeout) == 0);
}

TEST(NetSession_ClientCannotForgeTheCloseReason) {
    Table table;
    table.Start();
    NetSessionClient* client = table.Join(0);
    REQUIRE(client != nullptr);
    REQUIRE(table.RunUntilPlaying(0));
    client->Disconnect(NetCloseReason::Banned);
    table.bed.Run(10);
    CHECK(table.game.left == 1);
    CHECK(table.HostTotal(StatSessionClosedByPeer) == 1);
    CHECK(table.HostTotal(NetSessionClosedStat(NetCloseReason::Banned)) == 0);
}

TEST(NetSession_RequestedRateIsApplied) {
    Table table;
    table.Start();
    NetSessionClientDesc desc;
    desc.request.rate = 12'000;
    NetSessionClient* client = table.Join(0, Move(desc));
    REQUIRE(client != nullptr);
    REQUIRE(table.RunUntilPlaying(0));
    NetSessionPlayer* player = table.OnlyPlayer();
    REQUIRE(player != nullptr);
    CHECK(client->Accepted()->rate == 12'000 && player->Connection().MaxSendRate() == 12'000);
}

TEST(NetSession_PasswordAdmitsOnlyThoseWhoKnowIt) {
    auto keyId = crypto::TryNewKeyId();
    REQUIRE(keyId);
    auto serverSecret = NetSharedSecret::TryDerive("open sesame", keyId.Value());
    auto rightSecret = NetSharedSecret::TryDerive("open sesame", keyId.Value());
    auto wrongSecret = NetSharedSecret::TryDerive("let me in", keyId.Value());
    REQUIRE(serverSecret && rightSecret && wrongSecret);
    NetAuthSharedSecret auth(Move(serverSecret.Value()));
    Table table;
    table.desc.server.auth = &auth;
    table.Start();
    NetSessionClientDesc right;
    right.secret = Share(Move(rightSecret.Value()));
    right.request.playerName = "Park";
    table.Join(0, Move(right));
    REQUIRE(table.RunUntilPlaying(0));
    REQUIRE(table.OnlyPlayer() != nullptr);
    CHECK(table.OnlyPlayer()->Name() == StringView("Park"));

    NetSessionClientDesc wrong;
    wrong.secret = Share(Move(wrongSecret.Value()));
    table.Join(1, Move(wrong));
    table.Join(2);
    REQUIRE(table.RunUntilClosed(1) && table.RunUntilClosed(2));
    CHECK(table.clients[1].reason == NetCloseReason::AuthFailed);
    CHECK(table.clients[2].reason == NetCloseReason::AuthFailed);
}

// 한도를 넘겨 바로 닫는 연결도 까닭과 문구를 듣는다.
TEST(NetSession_ManyRejectionsAtOnceKeepTheirReasons) {
    Table table;
    table.desc.server.limits.maxPending = 1;
    table.Start();
    table.game.refusal = "banned";
    for (uint32 index = 0; index < 4; ++index) {
        table.Join(index);
    }

    for (uint32 index = 0; index < 4; ++index) {
        REQUIRE(table.RunUntilClosed(index));
        CHECK(table.clients[index].reason == NetCloseReason::Rejected);
        CHECK(table.clients[index].text.View() == StringView("banned"));
        CHECK(table.clients[index].byServer);
    }
}

// 열어만 두고 아무것도 요청하지 않는 연결은 기다려 주지 않는다.
TEST(NetSession_SilentConnectionsAreClosed) {
    Table table;
    table.desc.server.limits.maxPending = 2;
    table.desc.server.limits.joinTimeoutMs = 1'000;
    table.Start();
    struct Silent final : public NetConnectionClient {
        void OnStateChanged(NetConnection& connection, NetConnectionState state) noexcept override {
            opened += state == NetConnectionState::Open ? 1 : 0;
            closed += state == NetConnectionState::Closed ? 1 : 0;
            reason = connection.CloseReason();
        }

        uint32 opened = 0;
        uint32 closed = 0;
        NetCloseReason reason = NetCloseReason::None;
    };
    Silent silent[3];
    NetEndpoint endpoints[3];
    const auto step = [&]() noexcept {
        for (NetEndpoint& endpoint : endpoints) {
            (void)endpoint.Receive(table.bed.Tick());
            (void)endpoint.Send(table.bed.Tick());
        }

        table.bed.Step();
    };
    for (uint32 index = 0; index < 3; ++index) {
        NetEndpointDesc desc;
        desc.socket.memoryNetwork = &table.bed.Network();
        REQUIRE(endpoints[index].TryInitialize(Move(desc), silent[index]));
    }

    NetEndpoint& server = table.bed.Server().Endpoint();
    for (uint32 index = 0; index < 3; ++index) {
        REQUIRE(endpoints[index].TryConnect(server.LocalAddress(), server.PublicKey()));
        for (uint32 count = 0; count < 10; ++count) {
            step();
        }
    }

    // 셋째가 열리면서 첫째를 밀어냈다.
    CHECK(silent[0].opened == 1 && silent[1].opened == 1 && silent[2].opened == 1);
    CHECK(silent[0].closed == 1 && silent[0].reason == NetCloseReason::JoinTimeout);
    CHECK(silent[1].closed == 0 && silent[2].closed == 0);
    CHECK(table.HostTotal(StatSessionJoinPendingTimeout) == 1);
    CHECK(table.bed.Server().SeatCount() == 0);
    for (uint32 count = 0; count < 90; ++count) {
        step();
    }

    CHECK(silent[1].closed == 1 && silent[1].reason == NetCloseReason::JoinTimeout);
    CHECK(silent[2].closed == 1 && silent[2].reason == NetCloseReason::JoinTimeout);
    CHECK(table.HostTotal(StatSessionJoinPendingTimeout) == 3 && table.PlayerCount() == 0);
}

// 접속 요청이 와 있는데 받기와 보내기 사이에서 멈췄다. 시한이 아니라 요청으로 답한다.
TEST(NetSession_JoinRequestsWaitThroughAStall) {
    struct Asker final : public NetConnectionClient {
        void OnStateChanged(NetConnection& connection, NetConnectionState state) noexcept override {
            closed += state == NetConnectionState::Closed ? 1 : 0;
            reason = connection.CloseReason();
        }

        NetFrameOutcome OnMessage(NetConnection&, Span<const uint8>) noexcept override {
            return NetFrameOutcome::Accepted;
        }

        uint32 closed = 0;
        NetCloseReason reason = NetCloseReason::None;
    };
    for (const bool asks : {true, false}) {
        Table table;
        table.desc.server.limits.joinTimeoutMs = 1'000;
        table.Start();
        NetSessionServer& server = table.bed.Server();
        Asker asker;
        NetEndpoint endpoint;
        NetEndpointDesc desc;
        desc.socket.memoryNetwork = &table.bed.Network();
        REQUIRE(endpoint.TryInitialize(Move(desc), asker));
        REQUIRE(
            endpoint.TryConnect(server.Endpoint().LocalAddress(), server.Endpoint().PublicKey()));
        const auto run = [&](uint32 ticks, bool isServerStalled) noexcept {
            for (uint32 tick = 0; tick < ticks; ++tick) {
                (void)endpoint.Receive(table.bed.Tick());
                (void)endpoint.Send(table.bed.Tick());
                if (isServerStalled) {
                    table.bed.StallServer(1);
                } else {
                    table.bed.Step();
                }
            }
        };
        run(10, false);
        REQUIRE(table.PlayerCount() == 1);
        CHECK(server.Receive(table.bed.Tick()));
        if (asks) {
            // 다른 빌드의 요청이다. 거절이 곧 읽었다는 증거다.
            NetJoinRequest request;
            request.playerName = "Kim";
            request.buildId = "another";
            uint8 buffer[NetMaxSessionMessageBytes];
            auto written = TryWriteJoinRequest(request, Span<uint8>(buffer));
            REQUIRE(written);
            endpoint.ForEachConnection([&](NetConnection& connection) noexcept {
                CHECK(connection.TrySendMessage(Span<const uint8>(buffer, written.Value()),
                                                {.isSecret = true}));
            });
        }

        run(5 * SessionTicksPerSecond, true);
        CHECK(server.Send(table.bed.Tick()));
        CHECK((asker.closed == 0 && table.HostTotal(StatSessionJoinPendingTimeout) == 0));
        run(SessionTicksPerSecond, false);
        CHECK(asker.closed == 1);
        CHECK((asker.reason == NetCloseReason::JoinTimeout) == !asks);
        CHECK(table.HostTotal(StatSessionJoinPendingTimeout) == (asks ? 0 : 1));
    }
}

// 이 상태의 서버에 메시지를 보내면 위반으로 닫히는지 본다.
void CheckForbidden(bool loading, Span<const uint8> message) noexcept {
    Table table;
    table.desc.server.auth = &table.delayedAuth;
    table.Start();
    table.clients[0].reportReady = false;
    NetSessionClient* client = table.Join(0);
    REQUIRE(client != nullptr);
    REQUIRE(table.bed.RunUntil([&]() noexcept { return table.delayedAuth.begun == 1; }, 60));
    if (loading) {
        table.delayedAuth.Finish("", "", 0);
        table.bed.Run(10);
        CHECK(client->State() == NetSessionClientState::Loading);
    }

    // 표시는 맞다. 거절하는 까닭은 상태다.
    CHECK(client->Connection()->TrySendMessage(message,
                                               {.isSecret = IsNetSecretMessageKind(message[0])}));
    table.bed.Run(SessionTicksPerSecond);
    CHECK(table.HostTotal(NetSessionClosedStat(NetCloseReason::ProtocolViolation)) == 1);
    CHECK(table.clients[0].closed == 1 && table.bed.Server().SeatCount() == 0);
    CHECK(table.game.messages == 0 && table.game.ready == 0 && table.delayedAuth.begun == 1);
}

TEST(NetSession_MessagesOutOfOrderAreViolations) {
    // 승인 전의 게임 메시지, 월드 준비, 두 번째 요청은 모두 받지 않는다.
    uint8 buffer[NetMaxSessionMessageBytes];
    buffer[0] = GameMessageKind;
    CheckForbidden(false, Span<const uint8>(buffer, 1));
    auto ready = TryWriteWorldReady(1, Span<uint8>(buffer));
    REQUIRE(ready);
    CheckForbidden(false, Span<const uint8>(buffer, ready.Value()));
    auto request = TryWriteJoinRequest(NetJoinRequest{}, Span<uint8>(buffer));
    REQUIRE(request);
    CheckForbidden(false, Span<const uint8>(buffer, request.Value()));
    // 거절당하지 않은 접속자의 타입 목록이다.
    auto list = TryWriteSchemaListPart({}, 0, Span<uint8>(buffer));
    REQUIRE(list);
    CheckForbidden(false, Span<const uint8>(buffer, list.Value()));
    CheckForbidden(true, Span<const uint8>(buffer, list.Value()));

    // 다른 월드를 로드했다는 말과 서버만 보내는 메시지도 받지 않는다.
    ready = TryWriteWorldReady(2, Span<uint8>(buffer));
    REQUIRE(ready);
    CheckForbidden(true, Span<const uint8>(buffer, ready.Value()));
    auto start =
        TryWritePlayerStart({.worldNumber = 1, .hasPlayerState = true}, Span<uint8>(buffer));
    REQUIRE(start);
    CheckForbidden(true, Span<const uint8>(buffer, start.Value()));
}

#if ROCKS_WITH_NET_CAPTURE
// 비밀의 여덟 byte 조각이 하나라도 본문에 있는지다.
bool HoldsPart(Span<const uint8> body, Span<const uint8> secret) noexcept {
    constexpr usize Part = 8;
    for (usize from = 0; from + Part <= secret.Size(); from += Part) {
        for (usize at = 0; at + Part <= body.Size(); ++at) {
            usize same = 0;
            while (same < Part && body[at + same] == secret[from + same]) {
                ++same;
            }

            if (same == Part) {
                return true;
            }
        }
    }

    return false;
}

// 연결의 캡처를 tick마다 훑는다. 연결이 닫히며 사라지는 것도 놓치지 않는다.
struct SecretWatch {
    void Look(NetConnection& connection) noexcept {
        const NetCaptureRing& ring = connection.Capture();
        NetCaptureWriter writer;
        writer.Begin({});
        for (uint32 index = 0; index < ring.Count(); ++index) {
            const NetCapturedPacket packet = ring.At(index);
            writer.AddPacket(packet);
            leaks += HoldsPart(packet.body, token) || HoldsPart(packet.body, resumeToken) ? 1 : 0;
            readable += HoldsPart(packet.body, plain) ? 1 : 0;
            NetFrameReader frames(packet.body);
            NetFrameView frame;
            while (frames.Next(frame)) {
                NetBitReader content(frame.content);
                NetMessageHead head;
                messages += frame.kind == NetFrameKind::Message ? 1 : 0;
                secrets +=
                    frame.kind == NetFrameKind::Message && head.Read(content) && head.isSecret ? 1
                                                                                               : 0;
            }
        }

        // 자동 dump와 연속 캡처가 쓰는 파일이다.
        auto file = writer.TryFinish();
        REQUIRE(file);
        leaks += HoldsPart(file.Value(), token) || HoldsPart(file.Value(), resumeToken) ? 1 : 0;
    }

    Span<const uint8> token;
    Span<const uint8> resumeToken;
    Span<const uint8> plain;
    uint32 leaks = 0;
    uint32 readable = 0;
    uint32 messages = 0;
    uint32 secrets = 0;
};

// 두 조각으로 나뉘는 요청이 되게 하는 가장 긴 토큰이다.
struct LongToken {
    LongToken() noexcept {
        for (usize index = 0; index < sizeof(bytes); ++index) {
            bytes[index] = static_cast<uint8>(index * 7 + index / 256 + 1);
        }
    }

    uint8 bytes[NetMaxJoinTokenBytes];
};

TEST(NetSession_CapturesNeverHoldTokens) {
    const LongToken token;
    Table table;
    table.desc.server.endpoint.connection.captureBytes = 256 << 10;
    table.Start();
    NetSessionClientDesc desc;
    desc.endpoint.connection.captureBytes = 256 << 10;
    desc.request.token = Span<const uint8>(token.bytes);
    NetSessionClient* client = table.Join(0, Move(desc));
    REQUIRE(client != nullptr);
    // 들인 뒤의 게임 메시지는 그대로 남는다.
    const uint8 plain[] = {GameMessageKind, 11, 22, 33, 44, 55, 66, 77};
    SecretWatch onServer;
    SecretWatch onClient;
    onServer.token = onClient.token = Span<const uint8>(token.bytes);
    onServer.plain = onClient.plain = Span<const uint8>(plain);
    // 서버가 멈춰 확인이 오지 않는 동안 클라이언트가 요청의 조각을 다시 보낸다.
    REQUIRE(table.bed.RunUntil(
        [&]() noexcept { return client->State() == NetSessionClientState::Joining; },
        SessionTicksPerSecond));
    table.bed.StallServer(SessionTicksPerSecond);
    REQUIRE(client->State() == NetSessionClientState::Joining);
    bool hasSent = false;
    for (uint32 tick = 0; tick < 3 * SessionTicksPerSecond; ++tick) {
        table.bed.Step();
        if (client->Accepted() != nullptr) {
            onServer.resumeToken = onClient.resumeToken = client->Accepted()->resumeToken;
        }

        NetSessionPlayer* player = table.OnlyPlayer();
        if (!hasSent && player != nullptr && table.clients[0].started == 1) {
            hasSent = true;
            CHECK(client->Connection()->TrySendMessage(Span<const uint8>(plain)));
            CHECK(player->Connection().TrySendMessage(Span<const uint8>(plain)));
        }
    }

    REQUIRE(hasSent && table.game.messages == 1 && table.clients[0].messages == 1);
    REQUIRE(onServer.resumeToken.Size() == NetResumeTokenBytes);
    onClient.Look(*client->Connection());
    onServer.Look(table.OnlyPlayer()->Connection());
    for (const SecretWatch* watch : {&onServer, &onClient}) {
        // 요청의 조각 둘, 다시 간 조각, 답이다.
        CHECK(watch->leaks == 0 && watch->secrets > 3);
        // 보낸 것과 받은 것이다.
        CHECK(watch->readable >= 2);
    }

    // 들인 뒤에 다시 온 접속 요청은 위반이지만 캡처에는 지워져 남는다.
    NetJoinRequest again;
    again.playerName = "Kim";
    again.token = onServer.token;
    uint8 buffer[NetMaxSessionMessageBytes];
    auto written = TryWriteJoinRequest(again, Span<uint8>(buffer));
    REQUIRE(written);
    CHECK(client->Connection()->TrySendMessage(Span<const uint8>(buffer, written.Value()),
                                               {.isSecret = true}));
    const uint32 before = onServer.secrets;
    for (uint32 tick = 0; tick < 10 * SessionTicksPerSecond && table.clients[0].closed == 0;
         ++tick) {
        table.bed.Step();
        table.bed.Server().Endpoint().ForEachConnection([&](NetConnection& connection) noexcept {
            onServer.secrets = 0;
            onServer.Look(connection);
        });
    }

    CHECK(table.clients[0].reason == NetCloseReason::ProtocolViolation);
    CHECK(onServer.leaks == 0 && onServer.secrets > before);
}

TEST(NetSession_WrongSecretMarksAreViolations) {
    struct Asker final : public NetConnectionClient {
        void OnStateChanged(NetConnection& connection, NetConnectionState state) noexcept override {
            closed += state == NetConnectionState::Closed ? 1 : 0;
            reason = connection.CloseReason();
        }

        NetFrameOutcome OnMessage(NetConnection&, Span<const uint8>) noexcept override {
            return NetFrameOutcome::Accepted;
        }

        uint32 closed = 0;
        NetCloseReason reason = NetCloseReason::None;
    };
    // 토큰에 표시를 하지 않는 다른 구현이다. 거절한 연결의 캡처에도 토큰이 없다.
    const LongToken token;
    for (const bool isMarked : {false, true}) {
        Table table;
        table.desc.server.endpoint.connection.captureBytes = 256 << 10;
        table.desc.server.skipContentCheck = true;
        table.Start();
        NetSessionServer& server = table.bed.Server();
        Asker asker;
        NetEndpoint endpoint;
        NetEndpointDesc desc;
        desc.socket.memoryNetwork = &table.bed.Network();
        REQUIRE(endpoint.TryInitialize(Move(desc), asker));
        REQUIRE(
            endpoint.TryConnect(server.Endpoint().LocalAddress(), server.Endpoint().PublicKey()));
        SecretWatch watch;
        watch.token = Span<const uint8>(token.bytes);
        const auto run = [&](uint32 ticks) noexcept {
            for (uint32 tick = 0; tick < ticks; ++tick) {
                (void)endpoint.Receive(table.bed.Tick());
                (void)endpoint.Send(table.bed.Tick());
                table.bed.Step();
                server.Endpoint().ForEachConnection(
                    [&](NetConnection& connection) noexcept { watch.Look(connection); });
            }
        };
        run(10);
        NetJoinRequest request;
        request.playerName = "Kim";
        request.token = watch.token;
        uint8 buffer[NetMaxSessionMessageBytes];
        auto written = TryWriteJoinRequest(request, Span<uint8>(buffer));
        REQUIRE(written);
        // 찾는 법이 맞는지 보낼 글에서 먼저 확인한다.
        REQUIRE(HoldsPart(Span<const uint8>(buffer, written.Value()), watch.token));
        endpoint.ForEachConnection([&](NetConnection& connection) noexcept {
            CHECK(connection.TrySendMessage(Span<const uint8>(buffer, written.Value()),
                                            {.isSecret = isMarked}));
        });
        run(30);
        CHECK(watch.messages != 0 && watch.leaks == 0);
        CHECK(asker.closed == (isMarked ? 0 : 1) && table.game.approvals == (isMarked ? 1 : 0));
        CHECK(isMarked || asker.reason == NetCloseReason::ProtocolViolation);
    }

    // 비밀이 아닌 것에 표시해 상대의 캡처에서 숨지 못한다. 양쪽이 모두 본다.
    for (const bool fromServer : {false, true}) {
        Table table;
        table.Start();
        NetSessionClient* client = table.Join(0);
        REQUIRE(client != nullptr && table.RunUntilPlaying(0));
        NetConnection& sender =
            fromServer ? table.OnlyPlayer()->Connection() : *client->Connection();
        const uint8 message[] = {GameMessageKind};
        CHECK(sender.TrySendMessage(Span<const uint8>(message), {.isSecret = true}));
        REQUIRE(table.RunUntilClosed(0));
        CHECK(table.clients[0].reason == NetCloseReason::ProtocolViolation);
        CHECK(table.game.messages == 0 && table.clients[0].messages == 0);
    }
}
#endif

TEST(NetSession_LoadingPlayersGetMoreTime) {
    Table table;
    table.desc.server.endpoint.connection.timeoutMs = 2'000;
    table.desc.server.limits.loadTimeoutMs = 6'000;
    table.Start();
    table.clients[0].reportReady = false;
    NetSessionClient* client = table.Join(0);
    REQUIRE(client != nullptr);
    REQUIRE(table.bed.RunUntil(
        [&]() noexcept { return client->State() == NetSessionClientState::Loading; }, 60));

    // 로드하느라 4초 동안 아무것도 하지 못해도 남아 있다.
    table.bed.SetStalled(*client, true);
    table.bed.Run(4 * SessionTicksPerSecond);
    CHECK(table.game.left == 0);
    table.bed.SetStalled(*client, false);
    CHECK(client->TryReportWorldReady());
    REQUIRE(table.RunUntilPlaying(0));

    // 게임을 시작한 뒤에는 보통 timeout이다.
    table.bed.SetStalled(*client, true);
    table.bed.Run(3 * SessionTicksPerSecond);
    CHECK(table.game.left == 1 && table.game.leftReason == NetCloseReason::Timeout);
    CHECK(table.game.unstableCount == 1 && table.game.stableCount == 0);
}

TEST(NetSession_JoinsOverABadNetwork) {
    Table table;
    table.desc.conditions = NetSimulationPresetConditions(NetSimulationPreset::Poor);
    table.desc.conditions.duplicatePercent = 5.0F;
    table.desc.conditions.reorderPercent = 5.0F;
    table.Start();
    for (uint32 index = 0; index < 4; ++index) {
        // WorldReady보다 먼저 닿은 frame이 위반이 되지 않는지 함께 본다.
        table.clients[index].sendFrames = true;
        table.Join(index);
    }

    for (uint32 index = 0; index < 4; ++index) {
        CHECK(table.RunUntilPlaying(index, 15));
        CHECK(table.clients[index].accepted == 1 && table.clients[index].closed == 0);
    }

    table.bed.Run(2 * SessionTicksPerSecond);
    CHECK(table.game.ready == 4 && table.bed.Server().SeatCount() == 4);
    CHECK(table.game.frames > 100 && table.clients[0].framesWritten > 60);
    table.bed.Server().ForEachPlayer([](NetSessionPlayer& player) noexcept {
        CHECK(player.Connection().Stats().Total(StatConnViolations) == 0);
    });
}

TEST(NetSession_WorldChangesOnlyWhileEmpty) {
    Table table;
    table.Start();
    NetSessionServer& server = table.bed.Server();
    CHECK(server.WorldNumber() == 1);
    CHECK(server.TrySetWorld("bad\nname", "").Error() == ErrorCode::InvalidArgument);
    CHECK(server.TrySetWorld("/Game/Maps/Next", "") && server.WorldNumber() == 2);
    NetSessionClient* client = table.Join(0);
    REQUIRE(client != nullptr);
    REQUIRE(table.RunUntilPlaying(0));
    CHECK(client->Accepted()->worldName == StringView("/Game/Maps/Next"));
    CHECK(client->Accepted()->worldNumber == 2);
    CHECK(server.TrySetWorld("/Game/Maps/Other", "").Error() == ErrorCode::Busy);
    CHECK(server.WorldNumber() == 2);

    server.CloseAll(NetCloseReason::ServerShutdown, "bye");
    REQUIRE(table.RunUntilClosed(0));
    CHECK(table.clients[0].reason == NetCloseReason::ServerShutdown && table.clients[0].byServer);
    CHECK(table.clients[0].text.View() == StringView("bye") && !table.clients[0].beforeJoin);
    // 서버는 Close를 세 번 보낸 뒤에 연결을 놓는다.
    table.bed.Run(3);
    CHECK(server.TrySetWorld("/Game/Maps/Other", ""));
}

TEST(NetServerBrowser_AsksOneServer) {
    auto keyId = crypto::TryNewKeyId();
    REQUIRE(keyId);
    auto secret = NetSharedSecret::TryDerive("open sesame", keyId.Value());
    REQUIRE(secret);
    NetAuthSharedSecret auth(Move(secret.Value()));
    Table table;
    table.desc.server.auth = &auth;
    table.desc.server.serverName = "Friday";
    table.desc.server.buildId = "test-build";
    table.desc.server.schemaHash.bytes[0] = 7;
    table.desc.server.limits.maxPlayers = 4;
    table.Start();
    Search search;
    REQUIRE(search.Start(table));
    auto query = search.browser.TryQuery(table.bed.Server().Endpoint().LocalAddress());
    REQUIRE(query && query.Value() != 0);
    REQUIRE(search.RunUntilFinished(table));
    CHECK(search.found == 1 && search.finishedCount == 1 && search.finishedQuery == query.Value());
    CHECK(search.name.View() == StringView("Friday"));
    CHECK(search.world.View() == StringView("/Game/Maps/Arena"));
    CHECK(search.mode.View() == StringView("ctf"));
    CHECK(search.status.publicKey == table.bed.Server().Endpoint().PublicKey());
    CHECK(search.status.schemaHash.bytes[0] == 7 && search.status.requiresPassword);
    CHECK(search.status.players == 0 && search.status.maxPlayers == 4);
    CHECK(search.status.tickRate == 60 && search.status.protocolVersion == NetProtocolVersion);
    CHECK(search.address == table.bed.Server().Endpoint().LocalAddress());
    CHECK(search.rttNs < SessionSecond / 10);
    CHECK(search.browser.PendingCount() == 0);
    CHECK(table.HostTotal(StatQueryRecv) == 1 && table.HostTotal(StatQueryAnswered) == 1);
}

TEST(NetServerBrowser_FindsEveryServerOnce) {
    Table first;
    first.Start();
    ServerGame otherGame;
    NetAuthNone otherAuth;
    NetSessionServer other;
    auto keyId = crypto::TryNewKeyId();
    REQUIRE(keyId);
    auto key = crypto::ChannelServerKey::TryGenerate(keyId.Value());
    REQUIRE(key);
    NetSessionServerDesc desc;
    desc.endpoint.serverKey = Move(key.Value());
    desc.endpoint.socket.memoryNetwork = &first.bed.Network();
    desc.auth = &otherAuth;
    REQUIRE(other.TryInitialize(Move(desc), otherGame));

    Search search;
    REQUIRE(search.Start(first, 1, 8));
    REQUIRE(search.browser.TrySearchLan());
    for (uint32 tick = 0; tick < 3 * SessionTicksPerSecond; ++tick) {
        (void)search.browser.Update();
        (void)other.Receive(first.bed.Tick());
        (void)other.Send(first.bed.Tick());
        first.bed.Step();
    }

    // 네 번 물었지만 서버마다 한 번만 알린다.
    CHECK(search.found == 2 && search.finishedCount == 1 && search.finishedServers == 2);
    CHECK(first.HostTotal(StatQueryRecv) == 4);
}

TEST(NetServerBrowser_GivesUpAndCancels) {
    Table table;
    table.desc.server.answersStatusQueries = false;
    table.Start();
    Search search;
    REQUIRE(search.Start(table));
    const NetAddress address = table.bed.Server().Endpoint().LocalAddress();
    REQUIRE(search.browser.TryQuery(address));
    REQUIRE(search.RunUntilFinished(table));
    CHECK(search.found == 0 && search.finishedServers == 0);
    CHECK(table.HostTotal(StatQueryRecv) == 0 && table.game.described == 0);

    auto cancelled = search.browser.TryQuery(address);
    REQUIRE(cancelled);
    search.browser.Cancel(cancelled.Value());
    search.browser.Cancel(cancelled.Value() + 100);
    CHECK(search.browser.PendingCount() == 0);
    search.Run(table, 3 * SessionTicksPerSecond);
    CHECK(search.finishedCount == 1);
}

// 물은 뒤에 멈춰도 네 번을 다 묻는다.
TEST(NetServerBrowser_StallsAreNotTheTimeout) {
    Table table;
    table.Start();
    Search search;
    REQUIRE(search.Start(table));
    search.Run(table, 10);
    REQUIRE(search.browser.TryQuery(table.bed.Server().Endpoint().LocalAddress()));
    table.bed.Run(10 * SessionTicksPerSecond);
    REQUIRE(search.RunUntilFinished(table));
    CHECK((search.found == 1 && search.rttNs < SessionSecond / 10));
}

// 멈췄다 읽은 답에는 멈춘 시간이 섞인다. 다시 물은 답이 오면 그것을 알리고, 오지 않으면 시한에 그
// 답이라도 알린다.
TEST(NetServerBrowser_RepliesReadLateAreAskedAgain) {
    for (const bool searchesLan : {false, true}) {
        for (const bool isLastWord : {false, true}) {
            Table table;
            table.desc.server.serverName = "Friday";
            table.Start();
            Search search;
            REQUIRE(search.Start(table, 1, 8)); // 메모리 망은 1부터 준다
            search.Run(table, 10);
            const NetAddress address = table.bed.Server().Endpoint().LocalAddress();
            REQUIRE(searchesLan ? search.browser.TrySearchLan() : search.browser.TryQuery(address));
            CHECK(search.browser.Update()); // 묻는다
            table.bed.Run(SessionTicksPerSecond);
            CHECK(table.HostTotal(StatQueryAnswered) == 1);
            if (isLastWord) {
                REQUIRE(table.bed.Network().BreakSocket(address));
            }

            CHECK(search.browser.Update()); // 늦게 읽었다
            CHECK((search.found == 0 && search.finishedCount == 0));
            search.Run(table, 30);
            CHECK(search.found == (isLastWord ? 0 : 1));
            REQUIRE(search.RunUntilFinished(table));
            CHECK((search.found == 1 && search.finishedServers == 1));
            CHECK(search.name.View() == StringView("Friday"));
            CHECK((search.rttNs < SessionSecond / 10) == !isLastWord);
            CHECK((search.address == address && search.browser.PendingCount() == 0));
        }
    }
}

// 더 물을 차례가 남지 않았으면 들고 있지 않는다.
TEST(NetServerBrowser_TheLastReplyIsNotHeld) {
    Table table;
    table.desc.server.answersStatusQueries = true;
    table.Start();
    Search search;
    REQUIRE(search.Start(table));
    REQUIRE(search.browser.TryQuery(table.bed.Server().Endpoint().LocalAddress()));
    // 서버가 멈춘 동안 네 번을 모두 묻는다.
    for (uint32 tick = 0; tick < SessionTicksPerSecond + 10; ++tick) {
        CHECK(search.browser.Update());
        table.bed.StallServer(1);
    }

    table.bed.Run(30);
    CHECK((table.HostTotal(StatQueryAnswered) != 0 && search.found == 0));
    CHECK(search.browser.Update());
    CHECK((search.found == 1 && search.finishedCount == 1));
}

TEST(NetServerBrowser_ChecksItsArguments) {
    Table table; // 소켓보다 오래 산다
    Search search;
    CHECK(search.browser.TryQuery(NetAddress::Memory(1)).Error() == ErrorCode::InvalidArgument);
    CHECK(search.browser.TrySearchLan().Error() == ErrorCode::InvalidArgument);
    CHECK(search.browser.Update().Error() == ErrorCode::InvalidArgument);
    NetServerBrowserDesc desc;
    desc.lanPort = 65'530;
    CHECK(search.browser.TryInitialize(desc, search).Error() == ErrorCode::InvalidArgument);
    desc.lanPort = 0;
    CHECK(search.browser.TryInitialize(desc, search).Error() == ErrorCode::InvalidArgument);
    table.Start();
    REQUIRE(search.Start(table));
    CHECK(search.browser.TryQuery(NetAddress()).Error() == ErrorCode::InvalidArgument);
    CHECK(search.browser.TryQuery(NetAddress::Ipv4Loopback(1)).Error() == ErrorCode::Unsupported);
}

// 질의가 몰려도 정한 만큼만 답하고, 질의보다 긴 답은 없다.
TEST(NetSession_StatusQueriesAreLimited) {
    Table table;
    table.desc.server.queryLimits = {.prefixPerSecond = 5, .prefixBurst = 10, .perSecond = 12};
    table.Start();
    NetStatBlock stats;
    REQUIRE(stats.TryInitialize(NetStatScope::Lane));
    NetSocketDesc socketDesc;
    socketDesc.memoryNetwork = &table.bed.Network();
    auto one = NetSocket::TryOpen(socketDesc);
    auto two = NetSocket::TryOpen(socketDesc);
    auto three = NetSocket::TryOpen(socketDesc);
    auto four = NetSocket::TryOpen(socketDesc);
    REQUIRE(one && two && three && four);
    uint8 query[NetStatusQueryBytes];
    REQUIRE(TryWriteStatusQuery(77, Span<uint8>(query)));
    const NetAddress server = table.bed.Server().Endpoint().LocalAddress();
    const auto send = [&](NetSocket& socket, uint32 count, usize bytes) noexcept {
        const NetSendDatagram datagram{server, Span<const uint8>(query, bytes)};
        for (uint32 index = 0; index < count; ++index) {
            REQUIRE(socket.TrySend(Span<const NetSendDatagram>(&datagram, 1), stats));
        }
    };
    send(one.Value(), 15, NetStatusQueryBytes);
    // 주소가 한도의 자리를 나눠 쓸 수 있어(드묾) 여럿이 보낸다. 전체 한도가 나머지를 막는다.
    send(two.Value(), 5, NetStatusQueryBytes);
    send(three.Value(), 5, NetStatusQueryBytes);
    send(four.Value(), 5, NetStatusQueryBytes);
    // 짧은 질의는 질의가 아니다.
    send(two.Value(), 3, NetStatusQueryBytes - 1);
    table.bed.Step();
    CHECK(table.HostTotal(StatQueryRecv) == 30);
    CHECK(table.HostTotal(StatQueryAnswered) == 12 && table.HostTotal(StatQueryLimited) == 18);

    uint8 buffer[NetMaxDatagramBytes];
    NetReceiveSlot slot;
    slot.buffer = Span<uint8>(buffer);
    auto received = one.Value().TryReceive(Span<NetReceiveSlot>(&slot, 1), stats);
    REQUIRE(received && received.Value().count == 1);
    CHECK(slot.byteCount < NetStatusQueryBytes);
    uint64 nonce = 0;
    NetServerStatus status;
    CHECK(ReadStatusReply(Span<const uint8>(slot.buffer.Data(), slot.byteCount), nonce, status));
    CHECK(nonce == 77);

    // 시간이 지나면 다시 답한다. 게임이 규칙에 어긋난 이름을 넣으면 답하지 않는다.
    table.bed.Run(2 * SessionTicksPerSecond);
    send(two.Value(), 1, NetStatusQueryBytes);
    table.bed.Step();
    CHECK(table.HostTotal(StatQueryAnswered) == 13);
    table.game.name = "bad\nname";
    send(two.Value(), 1, NetStatusQueryBytes);
    table.bed.Step();
    CHECK(table.game.described == 14 && table.HostTotal(StatQueryAnswered) == 13);
}

TEST(NetSession_ChecksItsArguments) {
    ServerGame game;
    NetAuthNone auth;
    NetSessionBed noAuth;
    CHECK(noAuth.TryInitialize({}, game).Error() == ErrorCode::InvalidArgument);
    NetSessionBedDesc badWorld;
    badWorld.server.auth = &auth;
    badWorld.server.worldOptions = "a\nb";
    NetSessionBed noWorld;
    CHECK(noWorld.TryInitialize(Move(badWorld), game).Error() == ErrorCode::InvalidArgument);
    NetSessionBedDesc noSeats;
    noSeats.server.auth = &auth;
    noSeats.server.limits.maxPlayers = 0;
    NetSessionBed noPlayers;
    CHECK(noPlayers.TryInitialize(Move(noSeats), game).Error() == ErrorCode::InvalidArgument);

    Table table;
    table.Start();
    ClientGame client;
    NetSessionClientDesc badName;
    badName.request.playerName = "a\nb";
    CHECK(table.bed.TryJoin(Move(badName), client).Error() == ErrorCode::InvalidArgument);
    auto keyId = crypto::TryNewKeyId();
    REQUIRE(keyId);
    auto secret = NetSharedSecret::TryDerive("x", keyId.Value());
    REQUIRE(secret);
    const uint8 token = 1;
    NetSessionClientDesc both;
    both.secret = Share(Move(secret.Value()));
    both.request.token = Span<const uint8>(&token, 1);
    CHECK(table.bed.TryJoin(Move(both), client).Error() == ErrorCode::InvalidArgument);
    NetSessionClientDesc noKey;
    noKey.secret = Share({});
    CHECK(table.bed.TryJoin(Move(noKey), client).Error() == ErrorCode::InvalidArgument);
    NetSessionClient* joined = table.Join(0);
    REQUIRE(joined != nullptr);
    CHECK(joined->TryConnect({}, client).Error() == ErrorCode::AlreadyExists);
    CHECK(client.closed == 0);
}

} // namespace net_session_tests_file
} // namespace rocks::net::test
