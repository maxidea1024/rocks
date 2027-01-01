#include "NetGameTestSupport.h"

#include <Core/Math/MathUtility.h>
#include <NetReplication/NetServerReplication.h>
#include <NetSocket/NetSocketStats.h>

// GameInstance와 세션을 잇는 NetHost의 시험이다(Docs/Design/GameNetworking 5.11절).
using namespace rocks;
using namespace rocks::net;
using namespace rocks::net::test::net_game;

namespace net_game_tests_file {

// 서버는 첫 World에서 듣기 시작하고, 월드를 로드한 사람을 로그인시켜 시작시킨다.
TEST(NetGame_ServerLogsPlayersInAndOut) {
    Table table(NetMode::DedicatedServer);
    table.state.host.serverName = "Test Arena";
    REQUIRE(table.Start());
    NetHost& host = table.Host();
    CHECK(host.State() == NetHostState::Listening && host.PlayerCount() == 0);
    CHECK(host.ClientSession() == nullptr);
    CHECK(host.TryConnect({}).Error() == ErrorCode::InvalidArgument);
    CHECK(host.TryConfigure({}).Error() == ErrorCode::Busy);
    CHECK(host.PlayerAt(0).IsNull());

    NetSessionClientDesc desc;
    REQUIRE(desc.request.options.TryAdd("team", "blue"));
    REQUIRE(desc.request.options.TryAdd("skin", "a=b"));
    PeerClient& peer = table.Join(0, Move(desc));
    REQUIRE(table.RunUntil([&]() noexcept { return peer.started == 1; }));
    CHECK(peer.worldName.View() == StringView("Arena") && peer.worldNumber == 1);
    CHECK(table.log.count == 1 && table.log.states[0] == NetHostState::Listening);
    CHECK(table.state.options.View() == StringView("?team=blue?skin=a=b"));
    REQUIRE(host.PlayerCount() == 1);
    CHECK(table.state.logins == 1 && table.ControllerCount() == 1);
    ObjectHandle controller;
    table.WithNetPlayer(0, [&](NetPlayer& player) noexcept {
        CHECK(player.IsConnected() && !player.IsLocal());
        CHECK(host.ServerSession()->FindPlayer(player.ConnectionId()) != nullptr);
        CHECK(player.JoinInfo().displayName == StringView("Kim"));
        CHECK(player.JoinInfo().options == StringView("?team=blue?skin=a=b"));
        controller = player.PlayerControllerHandle();
    });
    CHECK(table.Current()->HasActor(controller));

    // 정상으로 나간다.
    peer.session.Disconnect();
    REQUIRE(table.RunUntil([&]() noexcept { return host.PlayerCount() == 0; }));
    CHECK(table.state.logouts == 1);
    table.Run(2);
    CHECK(!table.Current()->HasActor(controller) && table.ControllerCount() == 0);

    // 응답이 사라진 사람은 시한 뒤에 나간다.
    PeerClient& lost = table.Join(1);
    REQUIRE(table.RunUntil([&]() noexcept { return lost.started == 1; }));
    lost.stalled = true;
    REQUIRE(table.RunUntil([&]() noexcept { return host.PlayerCount() == 0; }, 60 * Second));
    CHECK(table.state.logouts == 2);
}

// 확인된 계정은 게임에 전해지고, 다시 온 사람은 제 PlayerState를 잇는다.
TEST(NetGame_VerifiedAccountResumesItsPlayerState) {
    AccountAuth auth;
    Table table(NetMode::DedicatedServer);
    table.state.host.auth = &auth;
    REQUIRE(table.Start());
    ObjectHandle first;
    for (uint32 round = 0; round < 2; ++round) {
        PeerClient& peer = table.Join(round);
        REQUIRE(table.RunUntil([&]() noexcept { return peer.started == 1; }));
        ObjectHandle controller;
        table.WithNetPlayer(0, [&](NetPlayer& player) noexcept {
            CHECK(player.JoinInfo().accountId == StringView("acct-7"));
            CHECK(player.JoinInfo().displayName == StringView("Verified Kim"));
            CHECK(player.JoinInfo().admin && !player.JoinInfo().developer);
            controller = player.PlayerControllerHandle();
        });
        auto state = table.Current()->With<PlayerController>(
            controller, [](PlayerController& value) noexcept { return value.PlayerStateHandle(); });
        REQUIRE(state);
        first = round == 0 ? state.Value() : first;
        CHECK(state.Value() == first);
        peer.session.Disconnect();
        REQUIRE(table.RunUntil([&]() noexcept { return table.Host().PlayerCount() == 0; }));
    }
}

// 상태 질의에 이름과 게임의 속성으로 답한다.
TEST(NetGame_ServerAnswersStatusQueries) {
    SettingsTable settings;
    settings.Set("net.server.name", "Night Arena");
    Table table(NetMode::DedicatedServer);
    table.config.settings = &settings.fixture.Context();
    REQUIRE(table.Start());
    ServerQuery query;
    NetServerBrowserDesc desc;
    desc.memoryNetwork = &table.network;
    REQUIRE(query.browser.TryInitialize(desc, query));
    REQUIRE(query.browser.TryQuery(table.Host().ServerSession()->Endpoint().LocalAddress()));
    REQUIRE(table.RunUntil([&]() noexcept {
        CHECK(query.browser.Update());
        return query.found == 1;
    }));
    CHECK(query.name.View() == StringView("Night Arena"));
    CHECK(query.world.View() == StringView("Arena") && query.mode.View() == StringView("ctf"));
    // 설정이 수신 lane을 켜도 메모리 망에서는 받는 단계에서 바로 읽는다.
    const NetEndpoint& endpoint = table.Host().ServerSession()->Endpoint();
    CHECK(endpoint.LaneStats().Total(StatSocketRecvDatagrams) != 0);
}

// 들어오지 못하는 사람은 까닭을 받고, 서버에는 아무것도 남지 않는다.
TEST(NetGame_ServerRefusalsReachThePlayer) {
    Table table(NetMode::DedicatedServer);
    REQUIRE(table.Start());
    table.state.refusal = "The match has already started";
    PeerClient& late = table.Join(0);
    REQUIRE(table.RunUntil([&]() noexcept { return late.closed == 1; }));
    CHECK(late.reason == NetCloseReason::Rejected && late.accepted == 0);
    CHECK(late.text.View() == table.state.refusal);
    table.state.refusal = {};

    // 값에 다른 옵션을 끼워 넣으면 게임에 묻지 않고 거절한다.
    CHECK(table.state.options.TryAssign("untouched"));
    NetSessionClientDesc desc;
    REQUIRE(desc.request.options.TryAdd("team", "blue?admin=1"));
    PeerClient& forged = table.Join(1, Move(desc));
    REQUIRE(table.RunUntil([&]() noexcept { return forged.closed == 1; }));
    CHECK(forged.reason == NetCloseReason::Rejected && forged.accepted == 0);
    CHECK(table.state.options.View() == StringView("untouched"));

    // 로그인이 실패하면 받아들인 뒤라도 닫는다.
    table.state.failLogin = true;
    PeerClient& failed = table.Join(2);
    REQUIRE(table.RunUntil([&]() noexcept { return failed.closed == 1; }));
    CHECK(failed.reason == NetCloseReason::InternalError && failed.started == 0);
    table.Run(Second);
    CHECK(table.Host().PlayerCount() == 0 && table.ControllerCount() == 0);
    CHECK(table.state.logins == 0 && table.state.logouts == 0);
}

// 게임이 로그인 hook에서 내보내면 추방이다.
TEST(NetGame_PlayerRemovedDuringLoginIsKicked) {
    Table table(NetMode::DedicatedServer);
    REQUIRE(table.Start());
    table.state.kickInPostLogin = true;
    PeerClient& peer = table.Join(0);
    REQUIRE(table.RunUntil([&]() noexcept { return peer.closed == 1; }));
    CHECK(peer.reason == NetCloseReason::Kicked && peer.started == 0);
    table.Run(2);
    CHECK(table.Host().PlayerCount() == 0 && table.ControllerCount() == 0);
    CHECK(table.state.logouts == 1);
}

// 월드를 바꾸면 접속자는 Travel로 나가고, 새로 온 사람은 새 월드를 받는다. 엔진이 끝나면
// ServerShutdown이다.
TEST(NetGame_ServerTravelAndExitTellThePlayers) {
    Table table(NetMode::DedicatedServer);
    REQUIRE(table.Start());
    PeerClient& first = table.Join(0);
    REQUIRE(table.RunUntil([&]() noexcept { return first.started == 1; }));
    REQUIRE(table.Open("Harbor"));
    CHECK(table.Host().PlayerCount() == 0 && table.Host().State() == NetHostState::Listening);
    REQUIRE(table.RunUntil([&]() noexcept { return first.closed == 1; }));
    CHECK(first.reason == NetCloseReason::Travel && table.state.logouts == 1);

    PeerClient& second = table.Join(1);
    REQUIRE(table.RunUntil([&]() noexcept { return second.started == 1; }));
    CHECK(second.worldName.View() == StringView("Harbor") && second.worldNumber == 2);
    // tick 번호는 World를 넘어 이어진다.
    CHECK(second.serverTick > first.serverTick);

    // World가 없는 동안에는 까닭과 함께 거절한다.
    REQUIRE(table.engine->DestroyWorld(table.Current(), EndPlayReason::Quit));
    REQUIRE(table.RunUntil([&]() noexcept { return second.closed == 1; }));
    PeerClient& waiting = table.Join(2);
    REQUIRE(table.RunUntil([&]() noexcept { return waiting.closed == 1; }));
    CHECK(waiting.reason == NetCloseReason::Rejected && !waiting.text.IsEmpty());
}

TEST(NetGame_ServerExitClosesWithShutdown) {
    Table table(NetMode::DedicatedServer);
    REQUIRE(table.Start());
    PeerClient& peer = table.Join(0);
    REQUIRE(table.RunUntil([&]() noexcept { return peer.started == 1; }));
    table.Stop();
    for (uint32 frame = 0; frame < Second && peer.closed == 0; ++frame) {
        table.StepPeers();
    }

    CHECK(peer.closed == 1 && peer.reason == NetCloseReason::ServerShutdown);
}

// 소켓을 잃은 서버는 아무도 받을 수 없으므로 끝난다.
TEST(NetGame_ServerExitsWhenItsSocketFails) {
    Table table(NetMode::DedicatedServer);
    REQUIRE(table.Start());
    PeerClient& peer = table.Join(0);
    REQUIRE(table.RunUntil([&]() noexcept { return peer.started == 1; }));
    CHECK(!table.engine->IsExitRequested());
    REQUIRE(table.network.BreakSocket(table.Host().ServerSession()->Endpoint().LocalAddress()));
    table.Step();
    CHECK(table.engine->IsExitRequested());
    CHECK(table.Host().State() != NetHostState::Listening);
}

// pause한 서버도 사람을 받고 연결을 지킨다. tick 번호는 서 있다.
TEST(NetGame_PausedServerKeepsServing) {
    Table table(NetMode::DedicatedServer);
    REQUIRE(table.Start());
    table.Run(10);
    table.Current()->SetPaused(true);
    PeerClient& first = table.Join(0);
    REQUIRE(table.RunUntil([&]() noexcept { return first.started == 1; }));
    table.Run(40 * Second);
    CHECK(first.closed == 0);
    PeerClient& second = table.Join(1);
    REQUIRE(table.RunUntil([&]() noexcept { return second.started == 1; }));
    CHECK(second.serverTick == first.serverTick);
    CHECK(table.Host().PlayerCount() == 2);
}

// 서버가 서지 못하는 경우다. 반쯤 뜬 서버를 남기지 않는다.
TEST(NetGame_ServerStartFailures) {
    {
        Table table(NetMode::DedicatedServer);
        table.Serve("Arena"); // port를 먼저 차지한다
        CHECK(!table.Start());
    }

    {
        Table table(NetMode::DedicatedServer);
        table.game.timeStep.fixedStepSeconds = 1.0 / 59.5;
        CHECK(table.Start().Error() == ErrorCode::InvalidArgument);
    }

    {
        Table table(NetMode::DedicatedServer);
        table.state.host.port = 65'536;
        CHECK(!table.Start());
        CHECK(table.state.configured == ErrorCode::InvalidArgument);
    }

    // 확인하지 않는 서버를 금지한 설정이다.
    SettingsTable settings;
    settings.Set("net.server.allow_unverified_players", "false");
    {
        Table table(NetMode::DedicatedServer);
        table.config.settings = &settings.fixture.Context();
        table.state.host.auth = nullptr;
        CHECK(table.Start().Error() == ErrorCode::PermissionDenied);
    }

    settings.Set("net.server.allow_unverified_players", "true");
    settings.Set("net.session.max_players", "1");
    Table table(NetMode::DedicatedServer);
    table.config.settings = &settings.fixture.Context();
    REQUIRE(table.Start());
    CHECK(table.Host().ServerSession()->Limits().maxPlayers == 1);
}

// 접속하면 서버의 월드를 서버의 tick rate로 열고, 서버가 시작시키면 시작한다.
TEST(NetGame_ClientOpensTheWorldOfTheServer) {
    Table table(NetMode::Standalone);
    REQUIRE(table.Start());
    table.Serve("Arena", 30);
    table.server.startPlayers = false;
    REQUIRE(table.connect.options.TryAdd("team", "red"));
    NetHost& host = table.Host();
    CHECK(host.State() == NetHostState::Offline);
    REQUIRE(host.TryConnect(table.connect));
    CHECK(host.TryConnect(table.connect).Error() == ErrorCode::Busy);
    CHECK(host.TryConfigure({}).Error() == ErrorCode::Busy);
    REQUIRE(table.RunUntil([&]() noexcept { return table.server.ready == 1; }));

    // 서버가 시작시키기 전에는 World가 멈춰 있다.
    CHECK(host.State() == NetHostState::Syncing && table.Mode() == NetMode::Client);
    World* world = table.Current();
    REQUIRE(world != nullptr);
    CHECK(world->Name() == StringView("Arena") && world->State() == WorldState::Initialized);
    CHECK(world->Clock().Policy().fixedStepSeconds == 1.0 / 30.0);
    CHECK(world->Clock().Policy().maxFrameDeltaSeconds == 0.25);
    CHECK(table.server.playerName.View() == StringView("Mina"));
    CHECK(table.server.team.View() == StringView("red"));
    table.Run(10);
    CHECK(world->State() == WorldState::Initialized);
    table.server.session.ForEachPlayer([&](NetSessionPlayer& player) noexcept {
        CHECK(table.server.session.TryStartPlayer(player, true));
    });
    REQUIRE(table.RunUntilState(NetHostState::Playing));
    table.Run(2);
    // World는 서버의 GameState가 와야 시작하고, 플레이어는 그 뒤에 시작한다.
    CHECK(table.Current() == world && world->State() == WorldState::Initialized);
    CHECK(table.log.Saw(NetHostState::Syncing));
    CHECK(table.log.states[table.log.count - 1] == NetHostState::Playing);

    // 나가면 서버가 알고, 기본 맵으로 돌아온다.
    host.Disconnect();
    CHECK(host.State() == NetHostState::Closing);
    REQUIRE(table.RunUntilState(NetHostState::Offline));
    CHECK(table.server.left == 1 && table.server.leftReason == NetCloseReason::Quit);
    CHECK(host.LastEnd().reason == NetCloseReason::Quit && !host.LastEnd().byServer);
    CHECK(host.LastEnd().error == ErrorCode::None && !host.LastEnd().beforeJoin);
    CHECK(table.Current()->Name() == StringView("Menu") && table.Mode() == NetMode::Standalone);
    CHECK(table.Current()->State() == WorldState::Playing);
    CHECK(table.log.states[table.log.count - 1] == NetHostState::Offline);
}

// 월드를 열기 전에 끝나면 메뉴 World는 그대로다.
TEST(NetGame_ClientKeepsTheMenuWhenItCannotJoin) {
    SettingsTable settings;
    Table table(NetMode::Standalone);
    table.config.settings = &settings.fixture.Context();
    REQUIRE(table.Start());
    table.Serve("Unknown");
    World* menu = table.Current();
    NetHost& host = table.Host();
    table.server.refusal = "Members only";
    REQUIRE(host.TryConnect(table.connect));
    REQUIRE(table.RunUntilState(NetHostState::Offline));
    CHECK(host.LastEnd().reason == NetCloseReason::Rejected && host.LastEnd().byServer);
    CHECK(host.LastEnd().beforeJoin && host.LastEnd().text.View() == StringView("Members only"));
    CHECK(table.Current() == menu && table.Mode() == NetMode::Standalone);

    // 이 게임에 없는 월드다.
    table.server.refusal = {};
    REQUIRE(host.TryConnect(table.connect));
    REQUIRE(table.RunUntilState(NetHostState::Offline));
    CHECK(host.LastEnd().reason == NetCloseReason::InternalError && !host.LastEnd().byServer);
    CHECK(!host.LastEnd().beforeJoin && !host.LastEnd().text.IsEmpty());
    CHECK(table.server.leftReason == NetCloseReason::InternalError);
    CHECK(table.Current() == menu && table.Mode() == NetMode::Standalone);

    // 아무도 없는 주소다. 키를 알면 응답 시한, 모르면 묻다가 끝난다.
    table.server.running = false;
    REQUIRE(host.TryConnect(table.connect));
    REQUIRE(table.RunUntilState(NetHostState::Offline, 30 * Second));
    CHECK(host.LastEnd().reason == NetCloseReason::Timeout && host.LastEnd().beforeJoin);
    table.connect.serverKey = {};
    REQUIRE(host.TryConnect(table.connect));
    REQUIRE(table.RunUntilState(NetHostState::Offline, 30 * Second));
    CHECK(host.LastEnd().error == ErrorCode::IoError && !host.LastEnd().text.IsEmpty());
    CHECK(host.LastEnd().reason == NetCloseReason::None);
    CHECK(table.Current() == menu);
}

// 서버가 끊으면 기본 맵으로 돌아온다. 알림 안에서 다시 접속해도 된다.
TEST(NetGame_ClientReturnsToTheMenuAndReconnects) {
    SettingsTable settings;
    Table table(NetMode::Standalone);
    table.config.settings = &settings.fixture.Context();
    REQUIRE(table.Start());
    table.Serve("Arena");
    NetHost& host = table.Host();
    // 키를 모르면 서버에 묻는다.
    table.connect.serverKey = {};
    REQUIRE(host.TryConnect(table.connect));
    CHECK(host.State() == NetHostState::Preparing);
    REQUIRE(table.RunUntilState(NetHostState::Playing));
    CHECK(table.log.Saw(NetHostState::Preparing));
    table.log.reconnect = &table.connect;
    table.server.session.CloseAll(NetCloseReason::Kicked, "Too slow");
    REQUIRE(table.RunUntil([&]() noexcept { return table.log.reconnect == nullptr; }));
    CHECK(host.LastEnd().reason == NetCloseReason::Kicked && host.LastEnd().byServer);
    CHECK(host.LastEnd().text.View() == StringView("Too slow"));
    CHECK(table.Current()->Name() == StringView("Menu"));
    REQUIRE(table.RunUntilState(NetHostState::Playing));
    CHECK(table.Current()->Name() == StringView("Arena") && table.server.ready == 2);
}

// 소켓을 잃은 클라이언트는 그 오류와 함께 기본 맵으로 돌아오고, 다시 접속할 수 있다.
TEST(NetGame_ClientReportsALostSocket) {
    Table table(NetMode::Standalone);
    REQUIRE(table.Start());
    table.Serve("Arena");
    NetHost& host = table.Host();
    REQUIRE(host.TryConnect(table.connect));
    REQUIRE(table.RunUntilState(NetHostState::Playing));
    const NetSessionPlayer* seen = nullptr;
    table.server.session.ForEachPlayer([&](NetSessionPlayer& player) noexcept { seen = &player; });
    REQUIRE(seen != nullptr);
    REQUIRE(table.network.BreakSocket(seen->Connection().RemoteAddress()));
    REQUIRE(table.RunUntilState(NetHostState::Offline));
    CHECK((host.LastEnd().error == ErrorCode::IoError && !host.LastEnd().byServer));
    CHECK((!host.LastEnd().beforeJoin && !host.LastEnd().text.IsEmpty()));
    CHECK(table.Current()->Name() == StringView("Menu"));
    REQUIRE(host.TryConnect(table.connect));
    REQUIRE(table.RunUntilState(NetHostState::Playing));
}

// 세션 중에 게임이 다른 World를 열면 떠난 것이다.
TEST(NetGame_OpeningAnotherWorldLeavesTheSession) {
    Table table(NetMode::Standalone);
    REQUIRE(table.Start());
    table.Serve("Arena");
    NetHost& host = table.Host();
    REQUIRE(host.TryConnect(table.connect));
    REQUIRE(table.RunUntilState(NetHostState::Playing));
    REQUIRE(table.Open("Harbor"));
    CHECK(table.Mode() == NetMode::Standalone);
    CHECK(table.Current()->State() == WorldState::Playing);
    REQUIRE(table.RunUntilState(NetHostState::Offline));
    CHECK(table.Current()->Name() == StringView("Harbor"));
    CHECK(host.LastEnd().reason == NetCloseReason::Quit);
    CHECK(table.server.leftReason == NetCloseReason::Quit);

    // World를 직접 없애도 같다. 게임이 정한 대로 World 없이 있는다.
    REQUIRE(host.TryConnect(table.connect));
    REQUIRE(table.RunUntilState(NetHostState::Playing));
    REQUIRE(table.engine->DestroyWorld(table.Current(), EndPlayReason::Quit));
    REQUIRE(table.RunUntilState(NetHostState::Offline));
    CHECK(table.Current() == nullptr && table.server.left == 2);
}

// 서버의 월드를 열다 실패하면 메뉴로 돌아온다. 닫는 동안 게임이 연 World는 혼자 도는 World다.
TEST(NetGame_FailedSessionWorldReturnsToAPlayableWorld) {
    Table table(NetMode::Standalone);
    REQUIRE(table.Start());
    table.Serve("Broken");
    NetHost& host = table.Host();
    REQUIRE(host.TryConnect(table.connect));
    REQUIRE(table.RunUntil([&]() noexcept { return table.server.left == 1; }));
    REQUIRE(table.RunUntilState(NetHostState::Offline));
    CHECK(host.LastEnd().reason == NetCloseReason::InternalError);
    CHECK(table.Mode() == NetMode::Standalone);
    REQUIRE(table.Current() != nullptr);
    CHECK(table.Current()->Name() == StringView("Menu"));
    CHECK(table.Current()->State() == WorldState::Playing);

    table.log.openOnClosing = "Harbor";
    REQUIRE(host.TryConnect(table.connect));
    REQUIRE(table.RunUntil([&]() noexcept { return table.server.left == 2; }));
    REQUIRE(table.RunUntilState(NetHostState::Offline));
    CHECK(table.log.openOnClosing == nullptr);
    CHECK(table.Current()->Name() == StringView("Harbor"));
    CHECK(table.Current()->State() == WorldState::Playing);
    CHECK(!table.Current()->GetSubsystem<GameplayWorldSubsystem>()->Director().IsNull());
}

// 서버가 게임 World가 아닌 것을 알리면 열지 않는다.
TEST(NetGame_SessionWorldMustBeAGameWorld) {
    Table table(NetMode::Standalone);
    REQUIRE(table.Start());
    World* menu = table.Current();
    table.Serve("Editing");
    REQUIRE(table.Host().TryConnect(table.connect));
    REQUIRE(table.RunUntil([&]() noexcept { return table.server.left == 1; }));
    REQUIRE(table.RunUntilState(NetHostState::Offline));
    CHECK(table.Current() == menu && table.Mode() == NetMode::Standalone);
}

// 끝난 세션의 World가 닫혀도 그사이 시작한 새 접속은 그대로다.
TEST(NetGame_ReconnectSurvivesTheOldWorldClosing) {
    Table table(NetMode::Standalone);
    REQUIRE(table.Start());
    table.Serve("Arena");
    NetHost& host = table.Host();
    REQUIRE(host.TryConnect(table.connect));
    REQUIRE(table.RunUntilState(NetHostState::Playing));
    table.log.reconnect = &table.connect;
    // 상대의 닫기가 닿는 frame에 게임도 다른 World를 청한다(frame 안이라 다음 frame에 열린다).
    table.server.session.CloseAll(NetCloseReason::Kicked);
    OpenOnReceive hook{table.client.Get(), &host};
    REQUIRE(
        table.Current()->SetEngineStage(EngineStage::ScriptFrameEnd, &OpenOnReceive::Run, &hook));
    REQUIRE(table.RunUntil([&]() noexcept { return table.log.reconnect == nullptr; }));
    CHECK(hook.asked);
    REQUIRE(table.RunUntilState(NetHostState::Playing));
    CHECK(table.server.ready == 2 && table.Current()->Name() == StringView("Arena"));
    // 새 접속도 끝나면 기본 맵으로 돌아온다.
    host.Disconnect();
    REQUIRE(table.RunUntilState(NetHostState::Offline));
    CHECK(table.Current()->Name() == StringView("Menu"));
}

// 엔진이 끝나면 접속도 서버에 알리고 끝난다.
TEST(NetGame_ClientExitTellsTheServer) {
    Table table(NetMode::Standalone);
    REQUIRE(table.Start());
    table.Serve("Arena");
    REQUIRE(table.Host().TryConnect(table.connect));
    REQUIRE(table.RunUntilState(NetHostState::Playing));
    table.Stop();
    for (uint32 frame = 0; frame < Second && table.server.left == 0; ++frame) {
        table.StepPeers();
    }

    CHECK(table.server.left == 1 && table.server.leftReason == NetCloseReason::Quit);
}

// 잘못된 접속 요청과 준비 중의 취소다.
TEST(NetGame_ConnectValidatesAndCancels) {
    SettingsTable settings;
    Table table(NetMode::Standalone);
    table.config.settings = &settings.fixture.Context();
    REQUIRE(table.Start());
    table.Serve("Arena");
    NetHost& host = table.Host();
    host.Disconnect(); // 접속이 없으면 아무 일도 없다
    CHECK(host.TryConnect({}).Error() == ErrorCode::InvalidArgument);
    NetConnectDesc both = table.connect;
    const uint8 token[] = {1, 2, 3};
    both.token = token;
    both.password = "secret";
    CHECK(host.TryConnect(both).Error() == ErrorCode::InvalidArgument);
    NetConnectDesc forged = table.connect;
    REQUIRE(forged.options.TryAdd("team", "a?b"));
    CHECK(host.TryConnect(forged).Error() == ErrorCode::InvalidArgument);
    NetConnectDesc unnamed = table.connect;
    unnamed.playerName = "a\nb";
    CHECK(host.TryConnect(unnamed).Error() == ErrorCode::InvalidArgument);
    NetConnectDesc port = table.connect;
    port.address = {};
    port.host = "localhost:99999";
    CHECK(host.TryConnect(port).Error() == ErrorCode::InvalidArgument);
    // 메모리 망에서는 IP 주소에 키를 물을 수 없다. 바로 아는 실패는 여기서 끝난다.
    port.host = "203.0.113.7";
    port.serverKey = {};
    CHECK(!host.TryConnect(port));
    CHECK(host.State() == NetHostState::Offline);

    // 키를 묻는 중에 그만둔다.
    NetConnectDesc asking = table.connect;
    asking.serverKey = {};
    REQUIRE(host.TryConnect(asking));
    host.Disconnect();
    CHECK(host.State() == NetHostState::Closing);
    table.Run(1);
    CHECK(host.State() == NetHostState::Offline);
    CHECK(host.LastEnd().reason == NetCloseReason::Quit && host.LastEnd().beforeJoin);
    // 상태가 눈에 띄게 바뀌지 않았어도 끝난 것은 알린다.
    CHECK(table.log.count == 1 && table.log.states[0] == NetHostState::Offline);

    // 이름을 푸는 중과 비밀번호 키를 만드는 중에 그만둔다. 일은 끝난 뒤 정리된다.
    for (uint32 round = 0; round < 2; ++round) {
        NetConnectDesc named = table.connect;
        named.host = "localhost";
        named.address = round == 0 ? NetAddress{} : table.connect.address;
        named.password = round == 0 ? StringView() : StringView("secret");
        REQUIRE(host.TryConnect(named));
        CHECK(host.State() == NetHostState::Preparing);
        host.Disconnect();
        table.Run(1);
        CHECK(host.State() == NetHostState::Offline);
    }

    CHECK(table.server.ready == 0);
}

// 서버에 키를 물을 수 없는 설정이면 접속하지 않는다.
TEST(NetGame_AskingForTheKeyNeedsPermission) {
    SettingsTable settings;
    settings.Set("net.dev.trust_any_key", "false");
    Table table(NetMode::Standalone);
    table.config.settings = &settings.fixture.Context();
    REQUIRE(table.Start());
    table.Serve("Arena");
    NetConnectDesc asking = table.connect;
    asking.serverKey = {};
    CHECK(table.Host().TryConnect(asking).Error() == ErrorCode::PermissionDenied);
    REQUIRE(table.Host().TryConnect(table.connect));
    CHECK(table.RunUntilState(NetHostState::Playing));
}

// 콘솔 명령과 net.connect다.
TEST(NetGame_CommandsAndConnectSetting) {
    SettingsTable settings;
    config::ConfigContext& context = settings.fixture.Context();
    settings.Set("net.server.name", "Night Arena");
    auto made = SharedPtr<ConsoleText>::TryMake(NetAllocator());
    REQUIRE(made);
    SharedPtr<ConsoleText> console = Move(made.Value());
    auto run = [&](StringView line) noexcept {
        console->text.Clear();
        CHECK(context.ExecuteConsoleLine(line, console));
        CHECK(context.Sync());
        return console->text.View();
    };
    {
        Table table(NetMode::DedicatedServer);
        table.config.settings = &context;
        REQUIRE(table.Start());
        PeerClient& peer = table.Join(0);
        REQUIRE(table.RunUntil([&]() noexcept { return peer.started == 1; }));
        CHECK(run("net.status").Contains("players 1 of"));
        CHECK(run("net.schema").Contains("usage"));
        CHECK(run("net.schema NoSuchType").Contains("no type is named NoSuchType"));
        CHECK(run("net.schema NetPlayer").Contains(": 0 fields"));
        CHECK(run("net.schema Vec3Binding").Contains("only a class can be replicated"));
        CHECK(run("net.kick").Contains("usage"));
        CHECK(run("net.kick 99").Contains("no such player"));
        StringBuilder<64> kick(NetAllocator());
        uint32 id = 0;
        table.WithNetPlayer(0, [&](NetPlayer& player) noexcept { id = player.ConnectionId(); });
        REQUIRE(kick.TryAppendFormat("net.kick {} Too slow", id));
        CHECK(run(kick.View()).IsEmpty());
        REQUIRE(table.RunUntil([&]() noexcept { return peer.closed == 1; }));
        CHECK(peer.reason == NetCloseReason::Kicked && peer.text.View() == StringView("Too slow"));
        CHECK(table.Host().TryKick(id).Error() == ErrorCode::NotFound);
        // 전용 서버는 접속하지 않는다.
        CHECK(run("net.open 127.0.0.1").Contains("cannot connect"));
    }

    // 게임이 끝나면 명령의 대상이 없다.
    CHECK(run("net.status").Contains("no game is running"));
    {
        Table table(NetMode::Standalone);
        table.config.settings = &context;
        // 명령은 IP 주소로 접속하므로 OS 소켓을 쓴다. 답을 기다리지는 않는다.
        table.state.host.memoryNetwork = nullptr;
        REQUIRE(table.Start());
        CHECK(run("net.status").Contains("offline"));
        CHECK(run("net.open").Contains("usage"));
        CHECK(run("net.open 127.0.0.1").Contains("connecting"));
        CHECK(run("net.open 127.0.0.1").Contains("already connected"));
        CHECK(run("net.disconnect").IsEmpty());
        table.Run(1);
        CHECK(run("net.status").Contains("last session"));
    }

    settings.Set("net.connect", "not an address:");
    {
        // 접속하지 못해도 게임은 돈다.
        Table table(NetMode::Standalone);
        table.config.settings = &context;
        REQUIRE(table.Start());
        table.Run(2);
        CHECK(table.Current() != nullptr);
    }

    settings.Set("net.connect", "127.0.0.1");
    Table table(NetMode::Standalone);
    table.config.settings = &context;
    table.state.host.memoryNetwork = nullptr;
    REQUIRE(table.Start());
    CHECK(table.Host().State() == NetHostState::Offline);
    table.Run(1);
    CHECK(table.Host().State() != NetHostState::Offline);
}

// 서버 루프의 값이 호스트 통계로 나간다.
TEST(NetGame_PublishesTickStats) {
    Table table(NetMode::DedicatedServer);
    REQUIRE(table.Start());
    NetTickStats stats{
        .droppedTicks = 5, .overrunTicks = 2, .lastTickNs = 3'000'000, .measuredHz = 59.5};
    table.Host().SetTickStatsSource(
        [](void* context) noexcept { return *static_cast<const NetTickStats*>(context); }, &stats);
    table.Run(1);
    stats.droppedTicks = 7;
    table.Run(1);
    const NetStatBlock& host = table.Host().ServerSession()->Endpoint().Stats().Host();
    CHECK(host.Total(StatTickDropped) == 7 && host.Total(StatTickOverrun) == 2);
    CHECK(host.Value(StatTickMeasuredHz) == 59.5);
    CHECK(host.Distribution(StatTickDurationMs).Count() == 2);
    table.Host().SetTickStatsSource(nullptr, nullptr);
}

// 단계의 시간은 tick마다 한 번씩 나가고 합이 전체와 같다. 자세한 통계를 끄면 전체만 남는다.
TEST(NetGame_PublishesStageTimes) {
    Table table(NetMode::DedicatedServer);
    REQUIRE(table.Start());
    NetEndpoint& endpoint = table.Host().ServerSession()->Endpoint();
    const NetStatBlock& host = endpoint.Stats().Host();
    const uint64 before = host.Distribution(StatTickNetworkMs).Count();
    table.Run(5);
    const NetHistogram whole = host.Distribution(StatTickNetworkMs);
    CHECK(whole.Count() == before + 5);
    double sum = 0.0;
    for (const NetStat& stage : StatTickStageMs) {
        const NetHistogram part = host.Distribution(stage);
        CHECK(part.Count() == whole.Count());
        sum += part.sum;
    }

    // 실수로 더한 것이라 끝자리만 다를 수 있다.
    CHECK(whole.sum > 0.0 && math::Abs(sum - whole.sum) <= whole.sum * 1e-9);
    CHECK(!endpoint.Stages().IsRunning() && endpoint.Stages().Current().TotalNs() == 0);
    CHECK(endpoint.Stages().Last().TotalNs() > 0);

    endpoint.Stats().SetDetail(NetStatAlways);
    table.Run(1);
    CHECK(host.Distribution(StatTickNetworkMs).Count() == whole.Count() + 1);
    CHECK(host.Distribution(StatTickStageMs[0]).Count() == whole.Count());
}

// 단계의 이름이 제 일에 붙어 있다. 합은 이름이 틀려도 맞으므로 차례를 따로 본다.
TEST(NetGame_StagesFollowTheTick) {
    Table table(NetMode::DedicatedServer);
    REQUIRE(table.Start());
    PeerClient& peer = table.Join(0);
    REQUIRE(table.RunUntil([&]() noexcept { return peer.started == 1; }));
    NetStageClock& stages = table.Host().ServerSession()->Endpoint().Stages();
    Array<NetStage> trace(NetAllocator());
    stages.SetTrace(&trace);
    table.Run(1);
    stages.SetTrace(nullptr);
    // 받은 뒤에는 접속의 답을 모아 소켓에 쓴다.
    constexpr NetStage Expected[] = {
        NetStage::ReceiveProcess, NetStage::ReceiveSocket,  NetStage::ReceiveProcess,
        NetStage::SendFlush,      NetStage::ReceiveProcess, NetStage::SendPrepare,
        NetStage::SendCapture,    NetStage::SendApply,      NetStage::SendJudge,
        NetStage::SendApply,      NetStage::SendWrite,      NetStage::SendFlush,
        NetStage::SendFinish,
    };
    REQUIRE(trace.Size() == sizeof(Expected) / sizeof(Expected[0]));
    for (usize index = 0; index < trace.Size(); ++index) {
        CHECK(trace[index] == Expected[index]);
    }
}

// World를 닫으며 되풀이해 보내는 것은 tick으로 세지 않는다.
TEST(NetGame_ClosingAWorldIsNotATick) {
    Table table(NetMode::DedicatedServer);
    REQUIRE(table.Start());
    PeerClient& peer = table.Join(0);
    REQUIRE(table.RunUntil([&]() noexcept { return peer.started == 1; }));
    NetEndpoint& endpoint = table.Host().ServerSession()->Endpoint();
    const NetStatBlock& host = endpoint.Stats().Host();
    const uint64 ticks = host.Distribution(StatTickNetworkMs).Count();
    REQUIRE(table.Open("Arena"));
    table.Run(3);
    CHECK(host.Distribution(StatTickNetworkMs).Count() == ticks + 3);
    CHECK(!endpoint.Stages().IsRunning());
}

// 접속자가 들어오는 tick에는 할당이 있고, 연결의 표는 접속자마다 같은 크기만큼 늘어난다. 진단
// 단계를 낮추면 세지 않는다.
TEST(NetGame_PublishesMemoryAndAllocations) {
    Table table(NetMode::DedicatedServer);
    REQUIRE(table.Start());
    NetEndpoint& endpoint = table.Host().ServerSession()->Endpoint();
    const NetStatBlock& host = endpoint.Stats().Host();
    table.Run(2);
    CHECK(host.Value(StatMemConnectionBytes) == 0.0);
    CHECK(host.Value(StatMemTotalBytes) > 0.0);
    double afterJoin[2] = {};
    for (uint32 index = 0; index < 2; ++index) {
        const double before = host.Distribution(StatMemTickAllocs).sum;
        PeerClient& peer = table.Join(index);
        REQUIRE(table.RunUntil([&]() noexcept { return peer.started == 1; }));
        CHECK(host.Distribution(StatMemTickAllocs).sum > before);
        afterJoin[index] = host.Value(StatMemConnectionBytes);
    }

    CHECK(afterJoin[0] > 0.0 && afterJoin[1] >= 2.0 * afterJoin[0]);
    CHECK(host.Value(StatMemStoreBytes) > 0.0);
    const NetReplicationMemory memory = table.Host().ServerReplication()->Memory();
    CHECK(static_cast<double>(memory.connectionBytes) == afterJoin[1]);

    endpoint.Stats().SetDetail(NetStatAlways);
    const uint64 ticks = host.Distribution(StatMemTickAllocs).Count();
    table.Run(1);
    CHECK(host.Distribution(StatMemTickAllocs).Count() == ticks);
    CHECK(endpoint.Stages().Last().allocations == 0);
}

// OS 소켓에서 이름과 비밀번호로 접속한다. localhost가 여러 주소로 풀려도 서버가 듣는 곳을 찾는다.
// 실제 시간이 흐르므로 결과만 보고 걸린 시간은 보지 않는다.
TEST(NetGame_ConnectsByNameWithAPassword) {
    SettingsTable settings;
    settings.Set("net.conn.handshake_timeout", "0.5");
    for (uint32 round = 0; round < 2; ++round) {
        Table table(NetMode::Standalone);
        table.config.settings = &settings.fixture.Context();
        table.state.host.memoryNetwork = nullptr;
        REQUIRE(table.Start());
        NetSessionServerDesc desc;
        desc.endpoint.serverKey = MakeServerKey();
        desc.endpoint.socket.bindAddress = NetAddress::Ipv4Loopback(0);
        desc.endpoint.stats.role = NetStatRole::Server;
        desc.worldName = "Arena";
        desc.contentHash = CookedContent();
        auto secret = NetSharedSecret::TryDerive("open sesame", desc.endpoint.serverKey.Id());
        REQUIRE(secret);
        NetAuthSharedSecret auth(Move(secret.Value()));
        desc.auth = &auth;
        PeerServer server;
        REQUIRE(server.session.TryInitialize(Move(desc), server));
        table.ShareSchema(server.session);
        StringBuilder<64> address(NetAllocator());
        REQUIRE(address.TryAppendFormat("localhost:{}",
                                        server.session.Endpoint().LocalAddress().Port()));
        NetConnectDesc connect;
        connect.host = address.View();
        connect.playerName = "Mina";
        connect.password = "open sesame";
        if (round == 1) {
            connect.serverKey = server.session.Endpoint().PublicKey();
        }

        NetHost& host = table.Host();
        REQUIRE(host.TryConnect(connect));
        NetTick tick{1};
        while (host.State() != NetHostState::Playing && host.State() != NetHostState::Offline) {
            REQUIRE(table.engine->RunFrame().IsOk());
            ++tick;
            REQUIRE(server.session.Receive(tick));
            CHECK(server.session.Send(tick));
            platform::YieldThread();
        }

        CHECK(host.State() == NetHostState::Playing && server.ready == 1);
    }
}

} // namespace net_game_tests_file
