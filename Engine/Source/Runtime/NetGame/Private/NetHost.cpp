#include <NetGame/NetHost.h>

#include "NetClientHost.h"
#include "NetGameCommands.h"
#include "NetGameLog.h"
#include "NetHostShared.h"
#include "NetHostTarget.h"
#include "NetServerHost.h"
#include "NetWorldReceiver.h"

#include <Core/Move.h>
#include <Engine/Engine.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstance.h>
#include <NetGame/NetGameSettings.h>
#include <NetReplication/NetTypeSchema.h>
#include <Object/TypeRegistry.h>
#include <Platform/Clock.h>
#include <Platform/Fatal.h>
#include <World/World.h>

namespace rocks::net {
namespace {

// 취소한 접속이 남긴 일의 상한이다. 이름 서버가 느릴 때 스레드가 쌓이지 않게 한다.
constexpr usize MaxAbandonedJobs = 4;
constexpr double KilobitsPerByte = 8.0 / 1000.0;

bool IsGameWorld(const MapDesc& map) noexcept {
    return map.kind == WorldKind::Game || map.kind == WorldKind::Tryout;
}

} // namespace

const char* NetHostStateName(NetHostState state) noexcept {
    switch (state) {
    case NetHostState::Offline:
        return "offline";
    case NetHostState::Listening:
        return "listening";
    case NetHostState::Preparing:
        return "preparing";
    case NetHostState::Connecting:
        return "connecting";
    case NetHostState::Joining:
        return "joining";
    case NetHostState::Loading:
        return "loading";
    case NetHostState::Syncing:
        return "syncing";
    case NetHostState::Playing:
        return "playing";
    case NetHostState::Started:
        return "started";
    case NetHostState::Closing:
        return "closing";
    }

    return "unknown";
}

NetHost::NetHost() noexcept = default;

NetHost::~NetHost() noexcept = default;

Result<void> NetHost::Initialize(GameInstance& game) noexcept {
    auto shared = UniquePtr<NetHostShared>::TryMake(NetAllocator());
    if (!shared) {
        return Result<void>::Failure(shared.Error());
    }

    if (auto reserved = abandoned_.TryReserve(MaxAbandonedJobs); !reserved) {
        return reserved;
    }

    shared_ = Move(shared.Value());
    Engine& engine = game.GetEngine();
    shared_->engine = &engine;
    shared_->settings = engine.Settings();
    shared_->instance = game.Handle();
    shared_->dedicatedServer = game.IsDedicatedServer();
    if (auto ready = shared_->diagnostics.TryInitialize({}); !ready) {
        return ready;
    }

    if (shared_->settings != nullptr) {
        // 명령을 등록하지 않은 문맥일 수 있다. 명령이 없어도 게임은 된다.
        auto bound = shared_->diagnostics.TryBindCommands(*shared_->settings);
        shared_->commandsBound = static_cast<bool>(bound);
        for (const cvar::ConsoleCommand* command : net_game_detail::Commands()) {
            if (bound) {
                bound = shared_->settings->BindCommand(*command, *this);
            }
        }

        if (!bound) {
            Log::Warning(LogNetGame, "The net.* commands are not available: {Error}",
                         ErrorCodeName(bound.Error()));
        }
    }

    return Result<void>::Success();
}

void NetHost::Deinitialize(GameInstance&) noexcept {
    // World는 이미 끝났으므로 서버는 접속자를 내보냈고 세션 World가 있던 클라이언트도 나갔다.
    if (client_) {
        client_->Disconnect();
        client_->FlushClose();
        client_.Reset();
    }

    server_.Reset();
    UnbindCommands();
    shared_->SetRole(config::NetworkRole::Standalone);
    // 이름 서버를 기다리는 일이 끝날 때까지 기다린다.
    abandoned_.Clear();
    shared_.Reset();
}

void NetHost::UnbindCommands() noexcept {
    if (shared_->settings == nullptr) {
        return;
    }

    // 묶지 않은 것은 그대로 지나간다.
    for (const cvar::ConsoleCommand* command : net_game_detail::Commands()) {
        (void)shared_->settings->UnbindCommand(*command, *this);
    }

    if (shared_->commandsBound) {
        shared_->diagnostics.UnbindCommands(*shared_->settings);
    }
}

Result<void> NetHost::TryConfigure(NetHostDesc desc) noexcept {
    if (!shared_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (server_ || client_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (desc.port > 65'535 || (desc.bindAddress.IsValid() && !desc.bindAddress.IsIp()) ||
        !IsNetSessionText(desc.serverName, NetMaxServerNameBytes) ||
        !IsNetSessionText(desc.buildId, NetMaxBuildIdBytes)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    String serverName(NetAllocator());
    String buildId(NetAllocator());
    auto copied = serverName.TryAssign(desc.serverName);
    if (copied) {
        copied = buildId.TryAssign(desc.buildId);
    }

    String stateDirectory(NetAllocator());
    if (copied) {
        copied = stateDirectory.TryAssign(desc.stateDirectory);
    }

    if (!copied) {
        return copied;
    }

    shared_->serverName = Move(serverName);
    shared_->buildId = Move(buildId);
    shared_->stateDirectory = Move(stateDirectory);
    shared_->hasServerKey = !desc.serverKey.IsEmpty();
    shared_->desc = Move(desc);
    shared_->desc.serverName = shared_->serverName.View();
    shared_->desc.buildId = shared_->buildId.View();
    shared_->desc.stateDirectory = shared_->stateDirectory.View();
    return Result<void>::Success();
}

Result<void> NetHost::TryConnect(const NetConnectDesc& desc) noexcept {
    if (!shared_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (shared_->dedicatedServer) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (client_ || abandoned_.Size() >= MaxAbandonedJobs) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    auto client = UniquePtr<NetClientHost>::TryMake(NetAllocator(), *shared_);
    if (!client) {
        return Result<void>::Failure(client.Error());
    }

    if (auto started = client.Value()->TryStart(desc); !started) {
        return started;
    }

    client_ = Move(client.Value());
    return Result<void>::Success();
}

void NetHost::Disconnect() noexcept {
    if (client_) {
        client_->Disconnect();
    }
}

NetHostState NetHost::State() const noexcept {
    if (client_) {
        return client_->State();
    }

    return server_ && server_->IsListening() ? NetHostState::Listening : NetHostState::Offline;
}

const NetHostEnd& NetHost::LastEnd() const noexcept {
    return shared_->lastEnd;
}

ErrorCode NetHost::ServerFailure() const noexcept {
    return shared_ ? shared_->serverFailure : ErrorCode::None;
}

uint32 NetHost::PlayerCount() const noexcept {
    return server_ ? server_->PlayerCount() : 0;
}

ObjectHandle NetHost::PlayerAt(uint32 index) const noexcept {
    return server_ ? server_->PlayerAt(index) : ObjectHandle{};
}

Result<void> NetHost::TryKick(uint32 connectionId, StringView text) noexcept {
    RequireNotSending();
    NetSessionServer* session = ServerSession();
    NetSessionPlayer* player = session != nullptr ? session->FindPlayer(connectionId) : nullptr;
    // 이미 나가는 사람은 없는 것과 같다.
    if (player == nullptr || !player->HasJoined() ||
        player->Connection().State() != NetConnectionState::Open) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Log::Info(LogNetAudit, "Player {Player} ({Account}) is kicked: '{Text}'", connectionId,
              player->Account(), text);
    player->Connection().Close(NetCloseReason::Kicked, text);
    return Result<void>::Success();
}

Result<void> NetHost::DescribeSchema(StringView typeName, StringBuilderBase& out) const noexcept {
    if (!shared_ || shared_->engine == nullptr) {
        return out.TryAppend("no game is running\n");
    }

    auto type = shared_->engine->Types().AcquireByToolName(
        Span<const char>(typeName.Data(), typeName.ByteCount()));
    if (!type) {
        return out.TryAppendFormat("no type is named {}\n", typeName);
    }

    NetSchemaFailure failure;
    auto schema = NetTypeSchema::TryMake(type.Value(), &failure);
    if (schema) {
        return ::rocks::net::DescribeSchema(*schema.Value(), out);
    }

    if (schema.Error() == ErrorCode::OutOfMemory) {
        return Result<void>::Failure(schema.Error());
    }

    out.AppendFormat("{} cannot be replicated: ", typeName);
    if (!failure.field.IsEmpty()) {
        out.Append(failure.field);
        if (!failure.member.IsEmpty()) {
            out.AppendFormat(".{}", failure.member);
        }

        out.Append(": ");
    }

    return out.TryAppendFormat("{}\n", StringView(failure.reason));
}

Result<void> NetHost::DescribeStatus(StringBuilderBase& out) noexcept {
    using Described = Result<void>;
    NetSessionServer* server = ServerSession();
    NetSessionClient* client = ClientSession();
    if (auto written = out.TryAppendFormat("{}\n", NetHostStateName(State())); !written) {
        return written;
    }

    if (server == nullptr && client == nullptr) {
        const NetHostEnd& end = LastEnd();
        if (client_ || (end.reason == NetCloseReason::None && end.error == ErrorCode::None)) {
            return Described::Success();
        }

        return out.TryAppendFormat("last session: {} {}\n",
                                   end.error != ErrorCode::None ? ErrorCodeName(end.error)
                                                                : NetCloseReasonName(end.reason),
                                   end.text.View());
    }

    NetEndpoint& endpoint = server != nullptr ? server->Endpoint() : client->Endpoint();
    if (auto written =
            out.TryAppendFormat("address {}, world {}\n", endpoint.LocalAddress(),
                                world_ != nullptr ? world_->Name() : StringView("(none)"));
        !written) {
        return written;
    }

    if (server != nullptr) {
        if (auto written = out.TryAppendFormat("players {} of {}\n", PlayerCount(),
                                               server->Limits().maxPlayers);
            !written) {
            return written;
        }
    }

    if (world_ != nullptr) {
        if (auto written = out.TryAppendFormat("tick rate {:.1f}",
                                               1.0 / world_->Clock().Policy().fixedStepSeconds);
            !written) {
            return written;
        }

        if (server != nullptr && shared_->tickStats != nullptr) {
            const NetTickStats stats = shared_->tickStats(shared_->tickStatsContext);
            if (auto written =
                    out.TryAppendFormat(", measured {:.1f}, {} dropped, {} over budget",
                                        stats.measuredHz, stats.droppedTicks, stats.overrunTicks);
                !written) {
                return written;
            }
        }

        if (auto written = out.TryAppend("\n"); !written) {
            return written;
        }
    }

    const uint64 nowNs = endpoint.NowNs();
    uint64 received = 0;
    uint64 sent = 0;
    endpoint.ForEachConnection([&](const NetConnection& connection) noexcept {
        received += connection.ReceivedBytesPerSecond(nowNs);
        sent += connection.SentBytesPerSecond(nowNs);
    });
    return out.TryAppendFormat("in {:.1f} kbps, out {:.1f} kbps\n",
                               static_cast<double>(received) * KilobitsPerByte,
                               static_cast<double>(sent) * KilobitsPerByte);
}

Result<void> NetHost::SendServerLine(StringView line, StringBuilderBase& out) noexcept {
    if (server_) {
        return out.TryAppend("this is the server; type the line without net.server.exec\n");
    }

    return client_ ? client_->SendServerLine(line, out)
                   : out.TryAppend("this game is not connected to a server; type the line "
                                   "without net.server.exec\n");
}

void NetHost::SetTickStatsSource(NetTickStatsSource source, void* context) noexcept {
    if (shared_) {
        shared_->tickStats = source;
        shared_->tickStatsContext = context;
    }
}

NetSessionServer* NetHost::ServerSession() noexcept {
    return server_ && server_->IsListening() ? &server_->Session() : nullptr;
}

NetServerReplication* NetHost::ServerReplication() noexcept {
    NetWorldReplication* replication = server_ ? server_->Replication() : nullptr;
    return replication != nullptr ? &replication->Replication() : nullptr;
}

void NetHost::RequireNotSending() noexcept {
    if (NetServerReplication* replication = ServerReplication();
        replication != nullptr && replication->IsSending()) {
        platform::Fatal("NetHost was changed from a NetFilter or a NetPrioritizer that it called");
    }
}

Result<void> NetHost::AddFilter(Name name, const NetFilter& filter) noexcept {
    RequireNotSending();
    if (!shared_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (auto added = shared_->filters.TryAdd(name, filter); !added) {
        return Result<void>::Failure(added.Error());
    }

    if (NetServerReplication* replication = ServerReplication()) {
        if (auto added = replication->AddFilter(name, filter); !added) {
            (void)shared_->filters.Remove(name);
            return added;
        }
    }

    return Result<void>::Success();
}

void NetHost::RemoveFilter(Name name) noexcept {
    RequireNotSending();
    if (NetServerReplication* replication = ServerReplication()) {
        replication->RemoveFilter(name);
    }

    if (shared_) {
        (void)shared_->filters.Remove(name);
    }
}

Result<void> NetHost::SetFilterData(uint32 connectionId, uint32 data) noexcept {
    RequireNotSending();
    return server_ ? server_->SetFilterData(connectionId, data)
                   : Result<void>::Failure(ErrorCode::NotFound);
}

Result<void> NetHost::AddToPredictionGroup(ObjectHandle actor) noexcept {
    return server_ ? server_->AddToPredictionGroup(actor)
                   : Result<void>::Failure(ErrorCode::NotReady);
}

void NetHost::RemoveFromPredictionGroup(ObjectHandle actor) noexcept {
    if (server_) {
        server_->RemoveFromPredictionGroup(actor);
    }
}

void NetHost::SetPrioritizer(const NetPrioritizer* prioritizer) noexcept {
    RequireNotSending();
    if (NetServerReplication* replication = ServerReplication()) {
        replication->SetPrioritizer(prioritizer);
    }

    if (shared_) {
        shared_->prioritizer = prioritizer;
    }
}

Result<void> NetHost::SetActorGroup(ObjectHandle actor, NetGroupId group) noexcept {
    RequireNotSending();
    NetWorldReplication* replication = server_ ? server_->Replication() : nullptr;
    return replication != nullptr ? replication->SetActorGroup(actor, group)
                                  : Result<void>::Failure(ErrorCode::NotReady);
}

Result<void> NetHost::RemoveGroup(NetGroupId group) noexcept {
    RequireNotSending();
    NetWorldReplication* replication = server_ ? server_->Replication() : nullptr;
    return replication != nullptr ? replication->RemoveGroup(group)
                                  : Result<void>::Failure(ErrorCode::NotReady);
}

Result<void> NetHost::AddDependency(ObjectHandle source, ObjectHandle target) noexcept {
    RequireNotSending();
    NetWorldReplication* replication = server_ ? server_->Replication() : nullptr;
    return replication != nullptr ? replication->AddDependency(source, target)
                                  : Result<void>::Failure(ErrorCode::NotReady);
}

void NetHost::RemoveDependency(ObjectHandle source, ObjectHandle target) noexcept {
    RequireNotSending();
    if (NetWorldReplication* replication = server_ ? server_->Replication() : nullptr) {
        replication->RemoveDependency(source, target);
    }
}

Result<NetViewId> NetHost::AddView(uint32 connectionId, ObjectHandle actor) noexcept {
    RequireNotSending();
    NetServerViews* views = server_ ? server_->Views() : nullptr;
    return views != nullptr ? views->Add(server_->ReplicationLinkOf(connectionId), actor)
                            : Result<NetViewId>::Failure(ErrorCode::NotReady);
}

Result<NetViewId> NetHost::AddView(uint32 connectionId, const Vec3d& place) noexcept {
    RequireNotSending();
    NetServerViews* views = server_ ? server_->Views() : nullptr;
    return views != nullptr ? views->Add(server_->ReplicationLinkOf(connectionId), place)
                            : Result<NetViewId>::Failure(ErrorCode::NotReady);
}

Result<void> NetHost::SetView(NetViewId view, ObjectHandle actor) noexcept {
    RequireNotSending();
    NetServerViews* views = server_ ? server_->Views() : nullptr;
    return views != nullptr ? views->Set(view, actor) : Result<void>::Failure(ErrorCode::NotReady);
}

Result<void> NetHost::SetView(NetViewId view, const Vec3d& place) noexcept {
    RequireNotSending();
    NetServerViews* views = server_ ? server_->Views() : nullptr;
    return views != nullptr ? views->Set(view, place) : Result<void>::Failure(ErrorCode::NotReady);
}

void NetHost::RemoveView(NetViewId view) noexcept {
    RequireNotSending();
    if (NetServerViews* views = server_ ? server_->Views() : nullptr) {
        views->Remove(view);
    }
}

const NetClientReplication* NetHost::ClientReplication() const noexcept {
    return receiver_ ? &receiver_->Replication() : nullptr;
}

uint32 NetHost::ReplicationLinkOf(uint32 connectionId) const noexcept {
    return server_ ? server_->ReplicationLinkOf(connectionId) : 0;
}

NetSessionClient* NetHost::ClientSession() noexcept {
    return client_ ? client_->Session() : nullptr;
}

Result<void> NetHost::OpenWorld(GameInstance& game, World& world, const MapDesc& map) noexcept {
    using Opened = Result<void>;
    // 메뉴 World와 편집 World에는 붙지 않는다.
    const bool serves = shared_->dedicatedServer && IsGameWorld(map);
    const bool joins = client_ && client_->IsOpeningWorld();
    if (!serves && !joins) {
        return Opened::Success();
    }

    if (serves && !MayHostGame(build::CurrentTargetType(), ROCKS_BUILD_RELEASE != 0)) {
        Log::Error(LogNetGame, "This build cannot host a game; use the dedicated server");
        return Opened::Failure(ErrorCode::Unsupported);
    }

    if (serves && !server_) {
        auto server = UniquePtr<NetServerHost>::TryMake(NetAllocator(), *shared_);
        if (!server) {
            return Opened::Failure(server.Error());
        }

        server_ = Move(server.Value());
    }

    auto attached = Opened::Success();
    if (serves) {
        attached = server_->TryOpenWorld(world, map);
    } else if (auto receiver = client_->AttachWorld(world); receiver) {
        receiver_ = Move(receiver.Value());
    } else {
        attached = Opened::Failure(receiver.Error());
    }

    if (!attached) {
        if (serves && !server_->IsListening()) {
            server_.Reset();
        }

        return attached;
    }

    world_ = &world;
    auto staged = world.SetEngineStage(EngineStage::NetReceive, &NetHost::RunReceive, this);
    if (staged && serves) {
        staged = world.SetEngineStage(EngineStage::NetStepBegin, &NetHost::RunStepBegin, this);
    }

    if (staged && joins) {
        staged = world.SetEngineStage(EngineStage::NetStarted, &NetHost::RunStarted, this);
    }

    if (staged && joins) {
        staged = world.SetEngineStage(EngineStage::NetReconcile, &NetHost::RunReconcile, this);
    }

    if (staged && joins) {
        staged = world.SetEngineStage(EngineStage::NetInterpolate, &NetHost::RunInterpolate, this);
    }

    if (staged) {
        staged = world.SetEngineStage(EngineStage::NetSend, &NetHost::RunSend, this);
    }

    if (!staged) {
        // 실패한 hook의 정리는 제 몫이다(GameInstanceSubsystem::OnWorldOpening).
        CloseWorld(game, world);
    }

    return staged;
}

void NetHost::EndWorld(World& world) noexcept {
    if (world_ != &world) {
        return;
    }

    if (server_) {
        server_->EndWorld();
    }

    EndReceiver();
}

void NetHost::EndReceiver() noexcept {
    // 받은 객체는 World가 없앤다.
    if (client_) {
        client_->ReleaseReceiver();
    }

    receiver_.Reset();
}

void NetHost::CloseWorld(GameInstance& game, World& world) noexcept {
    if (world_ != &world) {
        return;
    }

    world_ = nullptr;
    EndReceiver();
    if (world.State() != WorldState::Destroyed) {
        world.ClearEngineStage(EngineStage::NetReceive);
        world.ClearEngineStage(EngineStage::NetStepBegin);
        world.ClearEngineStage(EngineStage::NetStarted);
        world.ClearEngineStage(EngineStage::NetReconcile);
        world.ClearEngineStage(EngineStage::NetInterpolate);
        world.ClearEngineStage(EngineStage::NetSend);
    }

    if (server_) {
        server_->CloseWorld(game, world);
    }

    if (client_) {
        client_->DetachWorld(game, world);
    }
}

void NetHost::ConnectAtStart() noexcept {
    const StringView address = NetConnectSetting();
    if (address.IsEmpty() || shared_->dedicatedServer) {
        return;
    }

    NetConnectDesc desc;
    desc.host = address;
    desc.playerName = NetPlayerNameSetting();
    if (auto started = TryConnect(desc); !started) {
        Log::Error(LogNetGame, "Cannot connect to {Address} from net.connect: {Error}", address,
                   ErrorCodeName(started.Error()));
    }
}

void NetHost::Tick(GameInstance& game) noexcept {
    if (!ticked_) {
        ticked_ = true;
        if (shared_->settings != nullptr) {
            ConnectAtStart();
        }
    }

    for (usize index = abandoned_.Size(); index-- > 0;) {
        if (abandoned_[index]->IsDone()) {
            (void)abandoned_.TryRemoveAt(index);
        }
    }

    if (server_ && world_ == nullptr) {
        server_->Receive(game);
        server_->Send();
    }

    if (client_) {
        client_->Tick(game);
        if (client_->IsDone()) {
            FinishClient(game);
        }
    }

    if (world_ == nullptr) {
        // World가 있으면 NetSend가 부른다.
        shared_->diagnostics.Update();
    }

    NotifyState();
}

void NetHost::FinishClient(GameInstance& game) noexcept {
    const bool returns = client_->NeedsDefaultMap(game);
    shared_->lastEnd = client_->TakeEnd();
    if (auto job = client_->TakeJob()) {
        // 자리는 TryConnect가 남겨 두었다.
        (void)abandoned_.TryPushBack(Move(job));
    }

    // 먼저 놓아야 세션 World를 닫는 hook이 게임이 떠난 것으로 보지 않는다.
    client_.Reset();
    clientEnded_ = true;
    auto switched = game.SetNetMode(NetMode::Standalone);
    (void)switched;
    shared_->SetRole(config::NetworkRole::Standalone);
    const Engine& engine = game.GetEngine();
    // 게임이 이미 다른 World를 열어 달라고 했으면 그것이 이어서 열린다.
    if (!returns || game.HasPendingOpen() || engine.State() != EngineState::Running ||
        engine.IsExitRequested()) {
        return;
    }

    if (auto opened = game.OpenWorld(game.DefaultMap()); !opened) {
        Log::Error(LogNetGame, "Cannot return to the default map: {Error}",
                   ErrorCodeName(opened.Error()));
    }
}

void NetHost::NotifyState() noexcept {
    const NetHostState state = State();
    // 한 frame 안에 끝난 접속도 끝났다고 알린다.
    if (state != reportedState_ || clientEnded_) {
        clientEnded_ = false;
        reportedState_ = state;
        if (shared_->desc.handler != nullptr) {
            shared_->desc.handler->OnHostStateChanged(*this, state);
        }
    }
}

Result<void> NetHost::RunReceive(World& world, const TickContext&, void* user) noexcept {
    NetHost& host = *static_cast<NetHost*>(user);
    // 게임이 EndPlay를 바로 부른 World다. 비운 World에 다시 만들지 않는다.
    if (host.receiver_ && world.HasEndedPlay()) {
        host.EndReceiver();
    }

    if (host.client_ && host.client_->IsAttachedTo(world)) {
        host.client_->Receive();
    }

    if (host.client_ && host.client_->HasReceiver()) {
        host.client_->SettleReceiver();
    } else if (host.receiver_) {
        // 접속은 끝났고 World는 남았다. 받아 둔 것은 마저 옮긴다. 새 접속을 시도하는 중일 수도
        // 있다. 더 올 것이 없으므로 밀린 자리도 모두 놓는다.
        host.receiver_->SetView({}, {});
        host.receiver_->Settle(nullptr, platform::MonotonicNanoseconds());
    }

    if (host.server_) {
        auto received = rocks::detail::WithEngineObject<GameInstance>(
            host.shared_->engine->Objects(), host.shared_->instance,
            [&](GameInstance& game) noexcept { host.server_->Receive(game); });
        (void)received;
        // GameInstance를 빌리지 않는다. 본문이 GameInstance를 쓸 수 있다.
        host.server_->RunCallsWithoutSteps();
    }

    return Result<void>::Success();
}

Result<void> NetHost::RunStarted(World& world, const TickContext&, void* user) noexcept {
    NetHost& host = *static_cast<NetHost*>(user);
    // 접속이 끝났으면 받은 RPC는 이미 버렸다.
    if (host.client_ && host.client_->IsAttachedTo(world)) {
        host.client_->RunStarted();
    }

    return Result<void>::Success();
}

Result<void> NetHost::RunReconcile(World& world, const TickContext&, void* user) noexcept {
    NetHost& host = *static_cast<NetHost*>(user);
    if (host.client_ && host.client_->IsAttachedTo(world)) {
        host.client_->Reconcile();
    }

    return Result<void>::Success();
}

Result<void> NetHost::RunInterpolate(World& world, const TickContext&, void* user) noexcept {
    NetHost& host = *static_cast<NetHost*>(user);
    if (host.client_ && host.client_->IsAttachedTo(world)) {
        host.client_->Interpolate();
    }

    return Result<void>::Success();
}

Result<void> NetHost::RunStepBegin(World&, const TickContext& context, void* user) noexcept {
    NetHost& host = *static_cast<NetHost*>(user);
    if (host.server_) {
        host.server_->BeginStep(context.fixedStepIndex);
    }

    return Result<void>::Success();
}

Result<void> NetHost::RunSend(World& world, const TickContext&, void* user) noexcept {
    NetHost& host = *static_cast<NetHost*>(user);
    if (host.client_ && host.client_->IsAttachedTo(world)) {
        host.client_->Send();
    }

    if (host.server_) {
        host.server_->Send();
    }

    host.shared_->diagnostics.Update();
    return Result<void>::Success();
}

} // namespace rocks::net
