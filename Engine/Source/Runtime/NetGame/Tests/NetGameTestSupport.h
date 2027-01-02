#pragma once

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
#include <NetBase/NetBitWriter.h>
#include <NetDiagnostics/NetDiagnostics.h>
#include <NetGame/NetGameSettings.h>
#include <NetGame/NetGameStats.h>
#include <NetGame/NetInstanceSubsystem.h>
#include <NetGame/NetPlayer.generated.h>
#include <NetGame/NetPlayer.h>
#include <NetReplication/NetReplicationMessages.h>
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

namespace rocks::net::test::player {
// NetPlayerTestSupport가 정의한다.
Result<void> RegisterPlayerTypes(TypeRegistry& types) noexcept;
} // namespace rocks::net::test::player

// GameInstance와 세션을 잇는 시험의 도구다(Docs/Design/GameNetworking 5.11절). 엔진 하나와 엔진
// 없는 상대 세션을 메모리 망으로 잇는다. 시각은 Step으로만 흐른다.
namespace rocks::net::test::net_game {

inline constexpr uint64 FrameNs = 1'000'000'000 / 60;
inline constexpr uint32 Second = 60;
inline constexpr uint16 GamePort = 7777;

// 시험이 게임 규칙에 시키는 일이다. Table이 만들 때 처음으로 돌린다.
struct Rules {
    StringView refusal;
    bool failLogin = false;
    bool kickInPostLogin = false;
    void (*onPostLogin)(World& world, ObjectHandle controller) noexcept = nullptr;
    void (*onPlayerStarted)(World& world, ObjectHandle controller) noexcept = nullptr;
    // 비지 않으면 이 클래스의 PlayerController로 로그인시킨다.
    TypeId controllerType;
    uint32 logins = 0;
    // OnPlayerStarted를 부른 수와 마지막 것이다.
    uint32 starts = 0;
    ObjectHandle startedController;
    uint32 logouts = 0;
    // 그 가운데 서버의 복제가 살아 있을 때 불린 수다.
    uint32 replicatingLogouts = 0;
    String options{NetAllocator()};
    GameInstanceClient* client = nullptr;
    // OnPostInit에서 NetHost에 준다.
    NetHostDesc host;
    ErrorCode configured = ErrorCode::None;
};

inline Rules* rules = nullptr;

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

    Result<ObjectHandle> Login(ObjectHandle player) noexcept override {
        playerControllerType = rules->controllerType;
        return GameDirector::Login(player);
    }

    void OnPlayerStarted(ObjectHandle controller) noexcept override {
        ++rules->starts;
        rules->startedController = controller;
        if (rules->onPlayerStarted != nullptr) {
            rules->onPlayerStarted(GetWorld(), controller);
        }
    }

    void PostLogin(ObjectHandle controller) noexcept override {
        ++rules->logins;
        GameDirector::PostLogin(controller);
        if (rules->onPostLogin != nullptr) {
            rules->onPostLogin(GetWorld(), controller);
        }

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
        CHECK(rules->client->WithInstance([](GameInstance& game) noexcept {
            NetHost& host = game.GetSubsystem<NetInstanceSubsystem>()->Host();
            rules->replicatingLogouts += host.ServerReplication() != nullptr;
        }));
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

inline Result<void> RegisterTestTypes(TypeRegistry& types) noexcept {
    if (auto game = RegisterNativeClass<NetTestGame>(types); !game) {
        return Result<void>::Failure(game.Error());
    }

    if (auto director = RegisterNativeClass<NetTestDirector>(types); !director) {
        return Result<void>::Failure(director.Error());
    }

    return player::RegisterPlayerTypes(types);
}

inline Result<void> FailPopulate(World&, PreparedLevel*, void*) noexcept {
    return Result<void>::Failure(ErrorCode::DependencyFailed);
}

// "Broken"은 여는 데 실패하고 "Editing"은 게임 World가 아니다.
inline Result<MapDesc> FindTestMap(StringView name, void*) noexcept {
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
        stateChecks = message.stateChecks;
        if (state != nullptr) {
            state->OnJoinAccepted(message);
        }

        CHECK(worldName.TryAssign(message.worldName));
        CHECK(session.TryReportWorldReady());
        if (reportsReady) {
            ReportReady();
        }
    }

    // 올린 레벨이 없고 더 올릴 것도 없다고 알린다. 서버는 이것을 받아야 시작시킨다. state의 World가
    // 레벨을 올리면 그것은 뒤에 따로 알린다.
    void ReportReady() noexcept {
        uint8 bytes[8]{};
        NetBitWriter writer{Span<uint8>(bytes)};
        writer.WriteBits(NetLevelReportMessageKind, 8);
        writer.WriteBits(worldNumber & NetWorldEpochMask, 8);
        writer.WriteBool(true);
        writer.WriteBits(0, 16); // 레벨의 수
        writer.AlignToByte();
        CHECK(session.Connection()->TrySendMessage(writer.View()));
    }

    void OnPlayerStart(const NetPlayerStart& start) noexcept override {
        ++started;
        hasPlayerState = start.hasPlayerState;
    }

    void OnSessionClosed(const NetSessionEnd& end) noexcept override {
        ++closed;
        reason = end.reason;
        CHECK(text.TryAssign(end.text));
        CHECK(detail.TryAssign(end.detail));
    }

    bool ListSchemaTypes(Array<NetSchemaListType>& types) noexcept override {
        return state != nullptr && state->ListSchemaTypes(types);
    }

    void OnSchemaDiff(const NetSchemaDiff& diff) noexcept override {
        if (state != nullptr) {
            state->OnSchemaDiff(diff);
        }
    }

    // 엔진이 없으므로 state가 없으면 받은 상태를 읽지 않고 받았다고만 한다.
    NetFrameOutcome OnFrame(NetConnection& connection, NetFrameKind kind,
                            NetBitReader& reader) noexcept override {
        if (refusesFrames) {
            ++refused;
            return NetFrameOutcome::Retry;
        }

        frames += kind == NetFrameKind::State;
        return state != nullptr ? state->OnFrame(connection, kind, reader)
                                : NetFrameOutcome::Accepted;
    }

    NetFrameOutcome OnMessage(NetConnection& connection,
                              Span<const uint8> message) noexcept override {
        ++messages;
        return state != nullptr ? state->OnMessage(connection, message) : NetFrameOutcome::Accepted;
    }

    bool WriteFrames(NetConnection& connection, NetPacketWriter& packet,
                     uint32 worker) noexcept override {
        return state != nullptr && state->WriteFrames(connection, packet, worker);
    }

    String worldName{NetAllocator()};
    String text{NetAllocator()};
    String detail{NetAllocator()};
    NetCloseReason reason = NetCloseReason::None;
    uint32 accepted = 0;
    uint32 started = 0;
    bool hasPlayerState = false;
    uint32 closed = 0;
    uint32 worldNumber = 0;
    uint32 serverTick = 0;
    uint32 frames = 0;
    uint32 messages = 0;
    uint32 refused = 0;
    uint8 stateChecks = 0;
    // 거짓이면 시험이 ReportReady를 부르거나 state의 World가 알린다.
    bool reportsReady = true;
    // 받지 못한 것으로 한다. 서버는 그 패킷을 잃은 것으로 안다.
    bool refusesFrames = false;
    bool connected = false;
    bool stalled = false;
    // 있으면 받은 상태를 이것이 읽는다. 세션보다 오래 산다.
    NetSessionClientHandler* state = nullptr;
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

    Result<void> DescribeSchemaDiff(NetSessionPlayer& player, const NetSchemaList& theirs,
                                    NetSchemaDiff& diff) noexcept override {
        return state != nullptr ? state->DescribeSchemaDiff(player, theirs, diff)
                                : Result<void>::Failure(ErrorCode::Unsupported);
    }

    void OnPlayerReady(NetSessionPlayer& player) noexcept override {
        ++ready;
        if (state != nullptr) {
            state->OnPlayerReady(player);
        }

        if (startPlayers) {
            CHECK(session.TryStartPlayer(player, true));
        }
    }

    bool WriteFrames(NetSessionPlayer& player, NetPacketWriter& packet,
                     uint32 worker) noexcept override {
        if (stateFrames > 0) {
            // 머리도 다 들지 않은 State frame이다.
            --stateFrames;
            packet.BeginFrame(NetFrameKind::State).WriteBits(1, 8);
            CHECK(packet.EndFrame());
            return false;
        }

        return state != nullptr && state->WriteFrames(player, packet, worker);
    }

    void OnFramesWritten() noexcept override {
        if (state != nullptr) {
            state->OnFramesWritten();
        }
    }

    // 시작한 엔진은 tick마다 입력을 보낸다.
    NetFrameOutcome OnFrame(NetSessionPlayer& player, NetFrameKind kind,
                            NetBitReader& reader) noexcept override {
        if (kind == NetFrameKind::Input) {
            ++inputFrames;
            return NetFrameOutcome::Accepted;
        }

        return state != nullptr ? state->OnFrame(player, kind, reader) : NetFrameOutcome::Rejected;
    }

    NetFrameOutcome OnMessage(NetSessionPlayer& player,
                              Span<const uint8> message) noexcept override {
        if (state == nullptr) {
            // 접속하는 것이 엔진이면 World에 들어온 뒤 레벨을 알린다.
            return !message.IsEmpty() && message[0] == NetLevelReportMessageKind
                       ? NetFrameOutcome::Accepted
                       : NetFrameOutcome::Rejected;
        }

        return state->OnMessage(player, message);
    }

    void OnMessageDelivered(NetSessionPlayer& player, uint32 sequence) noexcept override {
        if (state != nullptr) {
            state->OnMessageDelivered(player, sequence);
        }
    }

    void OnPacketFate(NetSessionPlayer& player, const NetPacketFate& fate) noexcept override {
        if (state != nullptr) {
            state->OnPacketFate(player, fate);
        }
    }

    void OnPlayerLeft(NetSessionPlayer& player) noexcept override {
        ++left;
        if (state != nullptr) {
            state->OnPlayerLeft(player);
        }

        leftReason = player.Connection().CloseReason();
    }

    StringView refusal;
    String playerName{NetAllocator()};
    String team{NetAllocator()};
    NetCloseReason leftReason = NetCloseReason::None;
    uint32 ready = 0;
    uint32 left = 0;
    uint32 stateFrames = 0;
    uint32 inputFrames = 0;
    bool startPlayers = true;
    bool running = false;
    NetAuthNone openAuth;
    // 있으면 접속자의 상태를 이것이 보낸다. 세션보다 오래 산다.
    NetSessionServerHandler* state = nullptr;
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

inline crypto::ChannelServerKey MakeServerKey() noexcept {
    auto id = crypto::TryNewKeyId();
    CHECK(id);
    auto key = crypto::ChannelServerKey::TryGenerate(id.Value());
    CHECK(key);
    return Move(key.Value());
}

inline const GameInstanceSubsystemType netSubsystems[] = {NetInstanceSubsystem::Type()};

// WorldTestFixtures의 타입을 등록한다.
Result<void> RegisterTestModules(ModuleRegistration& modules) noexcept;
// 지금 이 엔진에 등록된 타입의 schema 묶음 해시다.
NetSessionHash SchemaHashOf(Engine& engine) noexcept;

// 엔진과 상대가 같이 쿠킹한 콘텐츠의 해시다.
inline NetSessionHash CookedContent() noexcept {
    NetSessionHash hash;
    hash.bytes[0] = 0xC0;
    return hash;
}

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
        config.registerModuleTypes = &RegisterTestModules;
        state.host.memoryNetwork = &network;
        state.host.auth = &openAuth;
        state.host.handler = &log;
        state.host.port = GamePort;
        state.host.contentHash = CookedContent();
        // 상대 서버는 대개 PlayerController를 보내지 않는다.
        state.host.startTimeoutMs = 0;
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
        auto started = engine->Initialize(config);
        if (started && server.running) {
            ShareSchema(server.session);
        }

        return started;
    }

    // 상대 서버를 이 엔진과 같은 타입으로 빌드한 것으로 한다.
    void ShareSchema(NetSessionServer& session) noexcept {
        session.SetSchemaHash(SchemaHashOf(*engine));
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
            StepPeer(peer);
        }

        if (extra != nullptr) {
            StepPeer(*extra);
        }

        network.Advance(FrameNs);
    }

    void StepPeer(PeerClient& peer) noexcept {
        if (peer.connected && !peer.stalled) {
            CHECK(peer.session.Receive(tick));
            CHECK(peer.session.Send(tick));
        }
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
        Connect(peers[index], Move(desc));
        return peers[index];
    }

    void Connect(PeerClient& peer, NetSessionClientDesc desc = {}) noexcept {
        NetSessionServer* session = Host().ServerSession();
        CHECK(session != nullptr);
        desc.endpoint.socket.memoryNetwork = &network;
        desc.endpoint.stats.role = NetStatRole::Client;
        desc.address = session->Endpoint().LocalAddress();
        desc.serverPublicKey = session->Endpoint().PublicKey();
        // 정하지 않으면 같은 빌드다.
        if (desc.request.schemaHash == NetSessionHash{}) {
            desc.request.schemaHash = session->SchemaHash();
        }

        if (desc.request.contentHash == NetSessionHash{} && !peersAreUncooked) {
            desc.request.contentHash = session->ContentHash();
        }

        if (desc.request.playerName.IsEmpty()) {
            desc.request.playerName = "Kim";
        }

        CHECK(peer.session.TryConnect(Move(desc), peer));
        peer.connected = true;
    }

    // 상대 서버를 띄운다. stateChecks는 접속하는 쪽에 알리기만 한다. 엔진보다 먼저 띄워도 된다.
    void Serve(StringView world, uint16 tickRate = 30, uint8 stateChecks = 0) noexcept {
        NetSessionServerDesc desc;
        desc.endpoint.serverKey = MakeServerKey();
        desc.endpoint.socket.memoryNetwork = &network;
        desc.endpoint.socket.port = GamePort;
        desc.endpoint.stats.role = NetStatRole::Server;
        desc.worldName = world;
        desc.worldOptions = "?mode=ctf";
        desc.tickRate = tickRate;
        desc.stateChecks = stateChecks;
        desc.contentHash = servedContent;
        desc.describeMismatch = describesMismatch;
        desc.auth = &server.openAuth;
        REQUIRE(server.session.TryInitialize(Move(desc), server));
        server.running = true;
        if (engine) {
            ShareSchema(server.session);
        }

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
    // 셋보다 많이 접속하는 시험이 채운다.
    PeerClient* extra = nullptr;
    // 참이면 상대 클라이언트가 콘텐츠 해시 없이 접속한다.
    bool peersAreUncooked = false;
    // 상대 서버의 콘텐츠다.
    NetSessionHash servedContent = CookedContent();
    // 상대 서버가 어느 타입이 다른지 답한다. server.state가 답을 만든다.
    bool describesMismatch = false;
    // Serve가 채운다.
    NetConnectDesc connect;
    NetTick tick{1};
};

// 지금 World에 복제하는 ReplicatedActor를 만든다. 상태는 다음 송신부터 간다.
template <class T>
ObjectHandle SpawnReplicated(Table& table, ObjectHandle owner = {}) noexcept {
    SpawnParams params;
    params.owner = owner;
    auto made = table.Current()->SpawnActor<T>(params);
    CHECK(made);
    CHECK(made && table.Current()->With<Actor>(made.Value(), [](Actor& value) noexcept {
        return value.SetReplicated(true);
    }));
    return made ? made.Value() : ObjectHandle{};
}

ObjectHandle SpawnReplicated(Table& table, ObjectHandle owner = {}) noexcept;
// index번째 접속자의 복제 연결과 PlayerController다.
uint32 LinkAt(Table& table, uint32 index) noexcept;
ObjectHandle ControllerAt(Table& table, uint32 index) noexcept;
// 지금까지 바뀐 것을 담은 뒤 그것이 모두 도착할 때까지 돈다.
bool RunUntilSettled(Table& table, uint32 link) noexcept;

// 누구든 같은 계정으로 확인한다. 권한은 flags다.
struct AccountAuth final : public NetAuthProvider {
    void BeginVerify(uint64 request, Span<const uint8>, const NetAuthContext&,
                     NetAuthSink& sink) noexcept override {
        NetAuthResult result;
        CHECK(result.account.TryAssign("acct-7"));
        CHECK(result.displayName.TryAssign("Verified Kim"));
        result.flags = flags;
        sink.OnVerified(request, Result<NetAuthResult>::Success(Move(result)));
    }

    uint32 flags = NetAuthAdmin;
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
    explicit SettingsTable(const config::ConfigContextOptions& options =
                               rocks::test::config::DevelopmentRules()) noexcept
        : fixture(options) {
        config::ConfigContext& settings = fixture.Context();
        REQUIRE(input::RegisterInputSettings(settings));
        REQUIRE(RegisterNetTransportSettings(settings));
        REQUIRE(RegisterNetSessionSettings(settings));
        REQUIRE(RegisterNetDiagnosticsSettings(settings));
        REQUIRE(RegisterNetGameSettings(settings));
        // 배포 구성의 기본값은 거짓이다.
        Set("net.dev.trust_any_key", "true");
        // 다른 빌드가 CPU를 다 쓰는 기계에서도 지표를 쓰는 스레드를 놓아두지 않는다.
        Set("net.metrics.stop_timeout_ms", "60000");
    }

    void Set(StringView name, StringView value) noexcept {
        REQUIRE(fixture.Context().AddAssignment(config::ConfigLayer::Session, "test", name, value));
        REQUIRE(fixture.Context().Sync());
    }

    rocks::test::config::ConfigFixture fixture;
};

} // namespace rocks::net::test::net_game
