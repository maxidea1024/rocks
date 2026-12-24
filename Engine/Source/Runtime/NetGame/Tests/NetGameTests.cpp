#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Crypto/KeyId.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/GameDirector.generated.h>
#include <Gameplay/GameDirector.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/GameState.generated.h>
#include <Gameplay/GameState.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <Gameplay/LocalPlayer.generated.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Player.generated.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <Input/InputSettings.h>
#include <NetDiagnostics/NetDiagnostics.h>
#include <NetGame/NetGameSettings.h>
#include <NetGame/NetGameStats.h>
#include <NetGame/NetInstanceSubsystem.h>
#include <NetGame/NetPlayer.generated.h>
#include <NetGame/NetPlayer.h>
#include <NetSession/NetServerBrowser.h>
#include <NetSession/NetSessionClient.h>
#include <NetSession/NetSessionServer.h>
#include <NetSession/NetSessionSettings.h>
#include <NetSession/NetSessionStats.h>
#include <NetSocket/NetMemoryNetwork.h>
#include <NetSocket/NetSocket.h>
#include <NetTransport/NetTransportSettings.h>
#include <NetTransport/NetTransportStats.h>
#include <Platform/Thread.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>

// 시험 실행기(Programs/FoundationTests/Private/Main.cpp)가 정의한다.
namespace rocks::test {
ModuleLoader& ProcessModules() noexcept;
} // namespace rocks::test

// GameInstance와 세션을 잇는 NetHost의 시험이다(Docs/Design/GameNetworking 5.11절). 엔진 하나와
// 엔진 없는 상대 세션을 메모리 망으로 잇는다. 시각은 Step으로만 흐른다.
using namespace rocks;
using namespace rocks::net;
using rocks::test::config::ConfigFixture;
using rocks::test::config::DevelopmentRules;

namespace net_game_tests_file {
namespace {

constexpr uint64 FrameNs = 1'000'000'000 / 60;
constexpr uint32 Second = 60;
constexpr uint16 GamePort = 7777;

// 시험이 게임 규칙에 시키는 일이다. Table이 만들 때 처음으로 돌린다.
struct Rules {
    StringView refusal;
    bool failLogin = false;
    bool kickInPostLogin = false;
    uint32 logins = 0;
    uint32 logouts = 0;
    String options{NetAllocator()};
    GameInstanceClient* client = nullptr;
    // OnPostInit에서 NetHost에 준다.
    NetHostDesc host;
    ErrorCode configured = ErrorCode::None;
};

Rules* rules = nullptr;

class NetTestDirector final : public GameDirector {
    ROCKS_NATIVE_TYPE(NetTestDirector, GameDirector, 0x35c1f8a07be4926dull, 0xd20e49b7613fa85cull)

public:
    explicit NetTestDirector(Allocator& allocator) noexcept : GameDirector(allocator) {
    }

    Result<void> ApproveJoin(const PlayerJoinInfo& info,
                             StringBuilderBase& reason) noexcept override {
        CHECK(rules->options.TryAssign(info.options));
        CHECK(!info.address.IsEmpty());
        if (rules->refusal.IsEmpty()) {
            return Result<void>::Success();
        }

        CHECK(reason.TryAppend(rules->refusal));
        return Result<void>::Failure(ErrorCode::PermissionDenied);
    }

    Result<void> InitNewPlayer(ObjectHandle controller) noexcept override {
        return rules->failLogin ? Result<void>::Failure(ErrorCode::DependencyFailed)
                                : GameDirector::InitNewPlayer(controller);
    }

    void PostLogin(ObjectHandle controller) noexcept override {
        ++rules->logins;
        GameDirector::PostLogin(controller);
        if (!rules->kickInPostLogin) {
            return;
        }

        auto player = GetWorld().With<PlayerController>(
            controller, [](PlayerController& value) noexcept { return value.PlayerHandle(); });
        auto left = rules->client->WithInstance([&](GameInstance& game) noexcept {
            return game.LogoutPlayer(player ? player.Value() : ObjectHandle{});
        });
        CHECK(left);
    }

    void Logout(ObjectHandle controller) noexcept override {
        ++rules->logouts;
        GameDirector::Logout(controller);
    }
};

class NetTestGame final : public GameInstance {
    ROCKS_NATIVE_TYPE(NetTestGame, GameInstance, 0x8a4d71e60cf2b359ull, 0x4fb903d68e17ca25ull)

public:
    explicit NetTestGame(Allocator& allocator) noexcept : GameInstance(allocator) {
    }

protected:
    Result<void> OnPostInit() noexcept override {
        auto configured =
            GetSubsystem<NetInstanceSubsystem>()->Host().TryConfigure(Move(rules->host));
        rules->configured = configured ? ErrorCode::None : configured.Error();
        return configured;
    }
};

Result<void> RegisterTestTypes(TypeRegistry& types) noexcept {
    if (auto game = RegisterNativeClass<NetTestGame>(types); !game) {
        return Result<void>::Failure(game.Error());
    }

    auto director = RegisterNativeClass<NetTestDirector>(types);
    return director ? Result<void>::Success() : Result<void>::Failure(director.Error());
}

Result<void> FailPopulate(World&, PreparedLevel*, void*) noexcept {
    return Result<void>::Failure(ErrorCode::DependencyFailed);
}

// "Broken"은 여는 데 실패하고 "Editing"은 게임 World가 아니다.
Result<MapDesc> FindTestMap(StringView name, void*) noexcept {
    static constexpr StringView names[] = {"Menu", "Arena", "Harbor", "Broken", "Editing"};
    for (StringView known : names) {
        if (known == name) {
            MapDesc map;
            map.name = known;
            map.populate = known == StringView("Broken") ? &FailPopulate : nullptr;
            map.kind = known == StringView("Editing") ? WorldKind::Editor : WorldKind::Game;
            return Result<MapDesc>::Success(map);
        }
    }

    return Result<MapDesc>::Failure(ErrorCode::NotFound);
}

// 엔진 없는 클라이언트다.
struct PeerClient final : public NetSessionClientHandler {
    void OnJoinAccepted(const NetJoinAccepted& message) noexcept override {
        ++accepted;
        worldNumber = message.worldNumber;
        serverTick = message.serverTick;
        CHECK(worldName.TryAssign(message.worldName));
        CHECK(session.TryReportWorldReady());
    }

    void OnPlayerStart() noexcept override {
        ++started;
    }

    void OnSessionClosed(const NetSessionEnd& end) noexcept override {
        ++closed;
        reason = end.reason;
        CHECK(text.TryAssign(end.text));
    }

    String worldName{NetAllocator()};
    String text{NetAllocator()};
    NetCloseReason reason = NetCloseReason::None;
    uint32 accepted = 0;
    uint32 started = 0;
    uint32 closed = 0;
    uint32 worldNumber = 0;
    uint32 serverTick = 0;
    bool connected = false;
    bool stalled = false;
    NetSessionClient session;
};

// 엔진 없는 서버다.
struct PeerServer final : public NetSessionServerHandler {
    Result<void> ApproveJoin(NetSessionPlayer& player,
                             StringBuilderBase& reason) noexcept override {
        CHECK(playerName.TryAssign(player.Name()));
        CHECK(team.TryAssign(player.Request().options.Find("team")));
        if (refusal.IsEmpty()) {
            return Result<void>::Success();
        }

        CHECK(reason.TryAppend(refusal));
        return Result<void>::Failure(ErrorCode::PermissionDenied);
    }

    void OnPlayerReady(NetSessionPlayer& player) noexcept override {
        ++ready;
        if (startPlayers) {
            CHECK(session.TryStartPlayer(player));
        }
    }

    void OnPlayerLeft(NetSessionPlayer& player) noexcept override {
        ++left;
        leftReason = player.Connection().CloseReason();
    }

    StringView refusal;
    String playerName{NetAllocator()};
    String team{NetAllocator()};
    NetCloseReason leftReason = NetCloseReason::None;
    uint32 ready = 0;
    uint32 left = 0;
    bool startPlayers = true;
    bool running = false;
    NetAuthNone openAuth;
    NetSessionServer session;
};

// 상태 알림을 남긴다. onState가 있으면 그 안에서 부른다.
struct StateLog final : public NetHostHandler {
    void OnHostStateChanged(NetHost& host, NetHostState state) noexcept override {
        CHECK(host.State() == state);
        if (count < MaxStates) {
            states[count++] = state;
        }

        if (state == NetHostState::Closing && openOnClosing != nullptr) {
            MapDesc map;
            map.name = openOnClosing;
            openOnClosing = nullptr;
            CHECK(rules->client->WithInstance(
                [&](GameInstance& game) noexcept { return game.OpenWorld(map); }));
        }

        if (state == NetHostState::Offline && reconnect != nullptr) {
            CHECK(host.TryConnect(*reconnect));
            reconnect = nullptr;
        }
    }

    void DescribeServer(NetServerStatus& status) noexcept override {
        CHECK(status.attributes.TryAdd("mode", "ctf"));
    }

    bool Saw(NetHostState state) const noexcept {
        for (uint32 index = 0; index < count; ++index) {
            if (states[index] == state) {
                return true;
            }
        }

        return false;
    }

    static constexpr uint32 MaxStates = 32;
    NetHostState states[MaxStates] = {};
    uint32 count = 0;
    const NetConnectDesc* reconnect = nullptr;
    // Closing 알림 안에서 열 World다.
    const char* openOnClosing = nullptr;
};

crypto::ChannelServerKey MakeServerKey() noexcept {
    auto id = crypto::TryNewKeyId();
    CHECK(id);
    auto key = crypto::ChannelServerKey::TryGenerate(id.Value());
    CHECK(key);
    return Move(key.Value());
}

const GameInstanceSubsystemType netSubsystems[] = {NetInstanceSubsystem::Type()};

// 엔진 하나와 상대들이다. 시험은 game·config·rules.host를 고치고 Start한다.
struct Table {
    explicit Table(NetMode mode) noexcept {
        rules = &state;
        REQUIRE(TryRegisterNetTransportStats());
        REQUIRE(TryRegisterNetSessionStats());
        REQUIRE(network.TryInitialize({}));
        game.timeStep = {1.0 / 60.0, 0.25, 8};
        game.netMode = mode;
        game.gameInstanceType = ObjectTypeIdOf<NetTestGame>();
        game.defaultDirectorType = ObjectTypeIdOf<NetTestDirector>();
        game.defaultMap.name = mode == NetMode::DedicatedServer ? "Arena" : "Menu";
        game.resolveMap = &FindTestMap;
        game.subsystems = netSubsystems;
        config.modules = &rocks::test::ProcessModules();
        config.fixedFrameDeltaSeconds = 1.0 / 60.0;
        config.registerTypes = &RegisterTestTypes;
        state.host.memoryNetwork = &network;
        state.host.auth = &openAuth;
        state.host.handler = &log;
        state.host.port = GamePort;
    }

    ~Table() {
        Stop();
        rules = nullptr;
    }

    Result<void> Start() noexcept {
        auto madeClient = UniquePtr<GameInstanceClient>::TryMake(allocator, allocator, game);
        auto madeEngine = UniquePtr<Engine>::TryMake(allocator, allocator);
        if (!madeClient || !madeEngine) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        client = Move(madeClient.Value());
        engine = Move(madeEngine.Value());
        state.client = client.Get();
        config.client = client.Get();
        return engine->Initialize(config);
    }

    void Stop() noexcept {
        if (engine) {
            CHECK(engine->Shutdown().IsOk());
        }

        engine.Reset();
        client.Reset();
    }

    template <class Function>
    auto With(Function&& function) noexcept {
        return client->WithInstance(static_cast<Function&&>(function));
    }

    NetHost& Host() noexcept {
        NetHost* host = nullptr;
        CHECK(With([&](GameInstance& instance) noexcept {
            host = &instance.GetSubsystem<NetInstanceSubsystem>()->Host();
        }));
        return *host;
    }

    World* Current() noexcept {
        World* world = nullptr;
        CHECK(With([&](GameInstance& instance) noexcept { world = instance.CurrentWorld(); }));
        return world;
    }

    NetMode Mode() noexcept {
        NetMode mode = NetMode::Standalone;
        CHECK(With([&](GameInstance& instance) noexcept { mode = instance.GetNetMode(); }));
        return mode;
    }

    Result<void> Open(StringView name) noexcept {
        MapDesc map;
        map.name = name;
        return With([&](GameInstance& instance) noexcept { return instance.OpenWorld(map); });
    }

    // 프레임 하나를 돈다: 엔진, 상대들, 그리고 시각.
    void Step() noexcept {
        CHECK(engine->RunFrame().IsOk());
        StepPeers();
    }

    void StepPeers() noexcept {
        ++tick;
        if (server.running) {
            CHECK(server.session.Receive(tick));
            CHECK(server.session.Send(tick));
        }

        for (PeerClient& peer : peers) {
            if (peer.connected && !peer.stalled) {
                CHECK(peer.session.Receive(tick));
                CHECK(peer.session.Send(tick));
            }
        }

        network.Advance(FrameNs);
    }

    void Run(uint32 frames) noexcept {
        for (uint32 frame = 0; frame < frames; ++frame) {
            Step();
        }
    }

    template <class Done>
    bool RunUntil(Done&& done, uint32 maxFrames = 3 * Second) noexcept {
        for (uint32 frame = 0; frame < maxFrames && !done(); ++frame) {
            Step();
        }

        return done();
    }

    bool RunUntilState(NetHostState wanted, uint32 maxFrames = 3 * Second) noexcept {
        return RunUntil([&]() noexcept { return Host().State() == wanted; }, maxFrames);
    }

    // 상대 클라이언트가 이 엔진의 서버에 접속을 시작한다.
    PeerClient& Join(uint32 index, NetSessionClientDesc desc = {}) noexcept {
        NetSessionServer* session = Host().ServerSession();
        CHECK(session != nullptr);
        desc.endpoint.socket.memoryNetwork = &network;
        desc.endpoint.stats.role = NetStatRole::Client;
        desc.address = session->Endpoint().LocalAddress();
        desc.serverPublicKey = session->Endpoint().PublicKey();
        if (desc.request.playerName.IsEmpty()) {
            desc.request.playerName = "Kim";
        }

        PeerClient& peer = peers[index];
        CHECK(peer.session.TryConnect(Move(desc), peer));
        peer.connected = true;
        return peer;
    }

    // 상대 서버를 띄운다.
    void Serve(StringView world, uint16 tickRate = 30) noexcept {
        NetSessionServerDesc desc;
        desc.endpoint.serverKey = MakeServerKey();
        desc.endpoint.socket.memoryNetwork = &network;
        desc.endpoint.socket.port = GamePort;
        desc.endpoint.stats.role = NetStatRole::Server;
        desc.worldName = world;
        desc.worldOptions = "?mode=ctf";
        desc.tickRate = tickRate;
        desc.auth = &server.openAuth;
        REQUIRE(server.session.TryInitialize(Move(desc), server));
        server.running = true;
        connect.address = server.session.Endpoint().LocalAddress();
        connect.serverKey = server.session.Endpoint().PublicKey();
        connect.playerName = "Mina";
    }

    template <class Function>
    void WithNetPlayer(uint32 index, Function&& function) noexcept {
        const ObjectHandle player = Host().PlayerAt(index);
        REQUIRE(With([&](GameInstance& instance) noexcept {
            return instance.WithPlayer<NetPlayer>(player, function);
        }));
    }

    usize ControllerCount() noexcept {
        World* world = Current();
        return world != nullptr
                   ? world->GetSubsystem<GameplayWorldSubsystem>()->Controllers().Size()
                   : 0;
    }

    SystemAllocator allocator;
    NetMemoryNetwork network;
    NetAuthNone openAuth;
    Rules state;
    StateLog log;
    GameInstanceConfig game;
    EngineConfig config;
    UniquePtr<GameInstanceClient> client;
    UniquePtr<Engine> engine;
    PeerServer server;
    PeerClient peers[3];
    // Serve가 채운다.
    NetConnectDesc connect;
    NetTick tick{1};
};

// 누구든 같은 계정으로 확인한다.
struct AccountAuth final : public NetAuthProvider {
    void BeginVerify(uint64 request, Span<const uint8>, const NetAuthContext&,
                     NetAuthSink& sink) noexcept override {
        NetAuthResult result;
        CHECK(result.account.TryAssign("acct-7"));
        CHECK(result.displayName.TryAssign("Verified Kim"));
        result.flags = NetAuthAdmin;
        sink.OnVerified(request, Result<NetAuthResult>::Success(Move(result)));
    }
};

struct ServerQuery final : public NetServerBrowserHandler {
    void OnServerFound(uint32, const NetFoundServer& server) noexcept override {
        ++found;
        CHECK(name.TryAssign(server.status.name));
        CHECK(world.TryAssign(server.status.worldName));
        CHECK(mode.TryAssign(server.status.attributes.Find("mode")));
    }

    void OnQueryFinished(uint32, uint32) noexcept override {
    }

    String name{NetAllocator()};
    String world{NetAllocator()};
    String mode{NetAllocator()};
    uint32 found = 0;
    NetServerBrowser browser;
};

// 세션이 끝난 것을 안 frame에 World Tick 안에서 다른 World를 청한다.
struct OpenOnReceive {
    static Result<void> Run(World&, const TickContext&, void* user) noexcept {
        OpenOnReceive& hook = *static_cast<OpenOnReceive*>(user);
        if (!hook.asked && hook.host->State() == NetHostState::Closing) {
            hook.asked = true;
            CHECK(hook.client->WithInstance([](GameInstance& game) noexcept {
                MapDesc map;
                map.name = "Harbor";
                return game.OpenWorld(map);
            }));
        }

        return Result<void>::Success();
    }

    GameInstanceClient* client = nullptr;
    NetHost* host = nullptr;
    bool asked = false;
};

// 콘솔 명령이 쓴 글이다.
struct ConsoleText final : public config::ConsoleSink {
    Result<void> Write(StringView value) noexcept override {
        return text.TryAppend(value);
    }

    String text{NetAllocator()};
};

// 엔진에 줄 설정 문맥이다.
struct SettingsTable {
    SettingsTable() noexcept : fixture(DevelopmentRules()) {
        config::ConfigContext& settings = fixture.Context();
        REQUIRE(input::RegisterInputSettings(settings));
        REQUIRE(RegisterNetTransportSettings(settings));
        REQUIRE(RegisterNetSessionSettings(settings));
        REQUIRE(RegisterNetDiagnosticsSettings(settings));
        REQUIRE(RegisterNetGameSettings(settings));
        // 배포 구성의 기본값은 거짓이다.
        Set("net.dev.trust_any_key", "true");
    }

    void Set(StringView name, StringView value) noexcept {
        REQUIRE(fixture.Context().AddAssignment(config::ConfigLayer::Session, "test", name, value));
        REQUIRE(fixture.Context().Sync());
    }

    ConfigFixture fixture;
};

} // namespace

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
        CHECK(table.server.session.TryStartPlayer(player));
    });
    REQUIRE(table.RunUntilState(NetHostState::Playing));
    table.Run(2);
    CHECK(table.Current() == world && world->State() == WorldState::Playing);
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
        auto secret = NetSharedSecret::TryDerive("open sesame", desc.endpoint.serverKey.Id());
        REQUIRE(secret);
        NetAuthSharedSecret auth(Move(secret.Value()));
        desc.auth = &auth;
        PeerServer server;
        REQUIRE(server.session.TryInitialize(Move(desc), server));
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
            REQUIRE(server.session.Send(tick));
            platform::YieldThread();
        }

        CHECK(host.State() == NetHostState::Playing && server.ready == 1);
    }
}

} // namespace net_game_tests_file
