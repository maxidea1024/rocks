#include <TestSupport/Test.h>
#include <NetSession/NetSessionStats.h>
#include <NetTestFixtures/NetSessionBed.h>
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
            CHECK(session->TryStartPlayer(player));
        }
    }

    void OnPlayerLeft(NetSessionPlayer& player) noexcept override {
        ++left;
        leftReason = player.Connection().CloseReason();
        CHECK(player.UserData() == userData);
    }

    bool OnMessage(NetSessionPlayer&, Span<const uint8> message) noexcept override {
        ++messages;
        return message[0] == GameMessageKind;
    }

    NetSessionServer* session = nullptr;
    void* userData = nullptr;
    StringView refusal;
    NetCloseReason leftReason = NetCloseReason::None;
    uint32 approvals = 0;
    uint32 ready = 0;
    uint32 left = 0;
    uint32 messages = 0;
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

    void OnPlayerStart() noexcept override {
        ++started;
    }

    void OnSessionClosed(const NetSessionEnd& end) noexcept override {
        ++closed;
        reason = end.reason;
        byServer = end.byServer;
        beforeJoin = end.beforeJoin;
        CHECK(text.TryAssign(end.text));
        CHECK(detail.TryAssign(end.detail));
    }

    bool OnMessage(NetConnection&, Span<const uint8>) noexcept override {
        ++messages;
        return true;
    }

    NetSessionClient* session = nullptr;
    String text{NetAllocator()};
    String detail{NetAllocator()};
    NetCloseReason reason = NetCloseReason::None;
    uint32 accepted = 0;
    uint32 started = 0;
    uint32 closed = 0;
    uint32 messages = 0;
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

// 서버 하나와 접속하는 쪽 최대 넷이다. 시험은 desc를 고치고 Start한다.
struct Table {
    Table() noexcept {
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
    NetSessionBed bed; // 위의 것들보다 먼저 없어진다
};

void SendByte(NetConnection& connection, uint8 kind) noexcept {
    CHECK(connection.TrySendMessage(Span<const uint8>(&kind, 1)));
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
    CHECK(table.bed.Server().TryStartPlayer(*player).Error() == ErrorCode::NotReady);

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
    CHECK(table.bed.Server().TryStartPlayer(*player).Error() == ErrorCode::NotReady);
    CHECK(client->TryReportWorldReady());
    table.bed.Run(30);
    CHECK(player->State() == NetPlayerState::Ready && table.game.ready == 1);
    CHECK(client->State() == NetSessionClientState::Syncing && table.clients[0].started == 0);
    CHECK(table.bed.Server().TryStartPlayer(*player));
    CHECK(table.RunUntilPlaying(0));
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
        CHECK(!described || detail == StringView("server ab00000000000000, client "
                                                 "0000000000000000"));
        CHECK(table.game.approvals == 0);
    }

    Table table;
    table.desc.server.contentHash.bytes[0] = 1;
    table.Start();
    table.Join(0);
    table.CheckRejected(0, NetCloseReason::ContentMismatch);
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
    table.desc.server.limits.authTimeoutNs = SessionSecond;
    table.Start();
    table.Join(0);
    table.CheckRejected(0, NetCloseReason::AuthTimeout);
    CHECK(table.delayedAuth.cancelled == 1);
    // 늦은 답은 아무 일도 하지 않는다.
    table.delayedAuth.Finish("steam:1", "", 0);
    CHECK(table.game.approvals == 0);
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

TEST(NetSession_ClosingInsideTheApprovalWins) {
    Table table;
    table.Start();
    table.game.closeInApprove = true;
    table.Join(0);
    REQUIRE(table.RunUntilClosed(0));
    CHECK(table.clients[0].reason == NetCloseReason::Kicked && table.clients[0].accepted == 0);
    table.bed.Run(10);
    CHECK(table.game.left == 0 && table.PlayerCount() == 0);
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
    right.secret = Move(rightSecret.Value());
    right.request.playerName = "Park";
    table.Join(0, Move(right));
    REQUIRE(table.RunUntilPlaying(0));
    REQUIRE(table.OnlyPlayer() != nullptr);
    CHECK(table.OnlyPlayer()->Name() == StringView("Park"));

    NetSessionClientDesc wrong;
    wrong.secret = Move(wrongSecret.Value());
    table.Join(1, Move(wrong));
    table.Join(2);
    REQUIRE(table.RunUntilClosed(1) && table.RunUntilClosed(2));
    CHECK(table.clients[1].reason == NetCloseReason::AuthFailed);
    CHECK(table.clients[2].reason == NetCloseReason::AuthFailed);
}

// 열어만 두고 아무것도 요청하지 않는 연결은 기다려 주지 않는다.
TEST(NetSession_SilentConnectionsAreClosed) {
    Table table;
    table.desc.server.limits.maxPending = 2;
    table.desc.server.limits.joinTimeoutNs = SessionSecond;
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

TEST(NetSession_MessagesOutOfOrderAreViolations) {
    Table table;
    table.desc.server.auth = &table.delayedAuth;
    table.Start();
    table.clients[0].reportReady = false;
    NetSessionClient* client = table.Join(0);
    REQUIRE(client != nullptr);
    REQUIRE(table.bed.RunUntil([&]() noexcept { return table.delayedAuth.begun == 1; }, 60));
    NetSessionPlayer* player = table.OnlyPlayer();
    REQUIRE(player != nullptr);
    const auto violations = [&]() noexcept {
        return player->Connection().Stats().Total(StatConnViolations);
    };
    const auto send = [&](Span<const uint8> message) noexcept {
        CHECK(client->Connection()->TrySendMessage(message));
        table.bed.Run(10);
    };

    // 승인 전의 게임 메시지, 월드 준비, 두 번째 요청은 모두 받지 않는다.
    uint8 buffer[NetMaxSessionMessageBytes];
    buffer[0] = GameMessageKind;
    send(Span<const uint8>(buffer, 1));
    CHECK(violations() == 1 && table.game.messages == 0);
    auto ready = TryWriteWorldMessage(NetSessionMessageKind::WorldReady, 1, Span<uint8>(buffer));
    REQUIRE(ready);
    send(Span<const uint8>(buffer, ready.Value()));
    CHECK(violations() == 2 && player->State() == NetPlayerState::Verifying);
    auto request = TryWriteJoinRequest(NetJoinRequest{}, Span<uint8>(buffer));
    REQUIRE(request);
    send(Span<const uint8>(buffer, request.Value()));
    CHECK(violations() == 3 && table.delayedAuth.begun == 1);

    // 다른 월드를 로드했다는 말과 서버만 보내는 메시지도 받지 않는다.
    table.delayedAuth.Finish("", "", 0);
    table.bed.Run(10);
    CHECK(client->State() == NetSessionClientState::Loading);
    ready = TryWriteWorldMessage(NetSessionMessageKind::WorldReady, 2, Span<uint8>(buffer));
    REQUIRE(ready);
    send(Span<const uint8>(buffer, ready.Value()));
    CHECK(violations() == 4 && player->State() == NetPlayerState::Loading);
    auto start = TryWriteWorldMessage(NetSessionMessageKind::PlayerStart, 1, Span<uint8>(buffer));
    REQUIRE(start);
    send(Span<const uint8>(buffer, start.Value()));
    CHECK(violations() == 5);

    // 그래도 연결은 살아 있고 제대로 이어 갈 수 있다.
    CHECK(client->TryReportWorldReady());
    CHECK(table.RunUntilPlaying(0));
}

TEST(NetSession_LoadingPlayersGetMoreTime) {
    Table table;
    table.desc.server.endpoint.connection.timeoutNs = 2 * SessionSecond;
    table.desc.server.limits.loadTimeoutNs = 6 * SessionSecond;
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
}

TEST(NetSession_JoinsOverABadNetwork) {
    Table table;
    table.desc.conditions = NetSimulationPresetConditions(NetSimulationPreset::Poor);
    table.desc.conditions.duplicatePercent = 5.0F;
    table.desc.conditions.reorderPercent = 5.0F;
    table.Start();
    for (uint32 index = 0; index < 4; ++index) {
        table.Join(index);
    }

    for (uint32 index = 0; index < 4; ++index) {
        CHECK(table.RunUntilPlaying(index, 15));
        CHECK(table.clients[index].accepted == 1 && table.clients[index].closed == 0);
    }

    CHECK(table.game.ready == 4 && table.bed.Server().SeatCount() == 4);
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
    CHECK(server.TrySetWorld("/Game/Maps/Other", ""));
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
    both.secret = Move(secret.Value());
    both.request.token = Span<const uint8>(&token, 1);
    CHECK(table.bed.TryJoin(Move(both), client).Error() == ErrorCode::InvalidArgument);
    NetSessionClient* joined = table.Join(0);
    REQUIRE(joined != nullptr);
    CHECK(joined->TryConnect({}, client).Error() == ErrorCode::AlreadyExists);
    CHECK(client.closed == 0);
}

} // namespace net_session_tests_file
} // namespace rocks::net::test
