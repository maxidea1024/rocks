#include "NetServerHost.h"

#include "NetConnectionSender.h"
#include "NetGameLog.h"
#include "NetHostShared.h"
#include "NetJoinOptions.h"
#include "NetLevelsDocument.h"
#include "NetRosterText.h"
#include "NetSchemaCompare.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Crypto/KeyId.h>
#include <Engine/Engine.h>
#include <Gameplay/GameDirector.generated.h>
#include <Gameplay/GameDirector.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstance.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <NetBase/NetTime.h>
#include <NetGame/NetGameSettings.h>
#include <NetGame/NetGameStats.h>
#include <NetGame/NetPlayer.generated.h>
#include <NetReplication/NetInputReferences.h>
#include <NetReplication/NetClientReplication.h>
#include <NetReplication/NetReplicationMessages.h>
#include <NetReplication/NetReplicationStats.h>
#include <NetReplication/NetRpcOutbox.h>
#include <NetReplication/NetServerLevels.h>
#include <NetSession/NetSessionSettings.h>
#include <NetTransport/NetTransportStats.h>
#include <World/Component.generated.h>
#include <World/Component.h>
#include <World/World.h>
#include <math.h>

namespace rocks::net {

static_assert(NetMaxInputMembers <= NetMaxControlledObjects);
namespace {

// 명단 파일은 레벨이 달라도 이만큼까지만 쓴다. 상대가 디스크를 채우지 못한다.
constexpr usize MaxWrittenRosters = 16;

// 고정 스텝이 이만큼 없으면 받은 RPC가 스텝을 기다리지 않는다. 시간 배율이 0에 가깝거나 고정 누적을
// 멈춘 World다.
constexpr uint64 MaxStepWaitNs = 250'000'000;
// 한 접속자의 규칙 위반을 로그에 다시 적는 간격이다.
constexpr uint64 ViolationReportNs = 10'000'000'000;
// 이만큼마다 보고, 그동안 이보다 많은 객체가 범위에 들고 났으면 이벤트 이력에 적는다.
constexpr uint64 ScopeNoteIntervalNs = 1'000'000'000;
constexpr uint64 ScopeNoteChanges = 100;

// World의 고정 스텝에 맞는 tick rate다. 오류: 정수가 아니거나 범위 밖이면 InvalidArgument.
Result<uint16> TickRateOf(const World& world) noexcept {
    const double rate = 1.0 / world.Clock().Policy().fixedStepSeconds;
    const double rounded = round(rate);
    if (rounded < NetMinTickRate || rounded > NetMaxTickRate || fabs(rate - rounded) > 1e-6) {
        Log::Error(LogNetGame,
                   "A server needs a whole number of fixed steps per second between {Min} and "
                   "{Max}, not {Rate}",
                   NetMinTickRate, NetMaxTickRate, rate);
        return Result<uint16>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<uint16>::Success(static_cast<uint16>(rounded));
}

constexpr uint64 TickNsOf(uint16 rate) noexcept {
    return rate != 0 ? 1'000'000'000 / uint64{rate} : 1;
}

// 접속자의 값을 게임이 받는 꼴로 옮긴다. 글은 player와 아래 저장소를 가리킨다.
struct JoinInfoText {
    StringBuilder<1024> options{NetAllocator()};
    StringBuilder<64> address{NetAllocator()};
};

// 오류: 옵션의 글이 다른 옵션을 끼워 넣을 수 있으면 InvalidArgument, OutOfMemory.
Result<PlayerJoinInfo> MakeJoinInfo(NetSessionPlayer& player, bool masksAddresses,
                                    JoinInfoText& text) noexcept {
    using Made = Result<PlayerJoinInfo>;
    for (const NetSessionOption& option : player.Request().options.View()) {
        if (!IsNetJoinOption(option)) {
            return Made::Failure(ErrorCode::InvalidArgument);
        }

        if (auto written = text.options.TryAppendFormat("?{}={}", option.key, option.value);
            !written) {
            return Made::Failure(written.Error());
        }
    }

    const NetAddressText style = masksAddresses ? NetAddressText::Masked : NetAddressText::Full;
    if (auto written = player.Connection().RemoteAddress().AppendText(text.address, style);
        !written) {
        return Made::Failure(written.Error());
    }

    PlayerJoinInfo info;
    info.accountId = player.Account();
    info.displayName = player.Name();
    info.options = text.options.View();
    info.address = text.address.View();
    info.admin = (player.AuthFlags() & NetAuthAdmin) != 0;
    info.developer = (player.AuthFlags() & NetAuthDeveloper) != 0;
    return Made::Success(info);
}

// 레벨 명단을 다시 쓰는 가장 짧은 간격이다. 봇은 1초마다 읽는다.
constexpr uint32 LevelsIntervalMs = 250;

constexpr StringView BuildConfiguration = ROCKS_BUILD_RELEASE != 0       ? "Release"
                                          : ROCKS_BUILD_DEVELOPMENT != 0 ? "Development"
                                                                         : "Debug";

} // namespace

NetServerHost::NetServerHost(NetHostShared& shared) noexcept : shared_(shared) {
}

NetServerHost::~NetServerHost() noexcept {
    bots_.Stop();
    if (listening_) {
        metrics_.Finish(MetricsState());
        shared_.diagnostics.Remove(session_.Endpoint());
        shared_.SetRole(config::NetworkRole::Standalone);
    }
}

Result<void> NetServerHost::TryOpenWorld(World& world, const MapDesc& map) noexcept {
    auto opened = listening_ ? session_.TrySetWorld(map.name, map.options) : TryListen(world, map);
    if (opened) {
        opened = TryOpenReplication(world);
    }

    if (!opened) {
        Log::Error(LogNetGame, "The server cannot take players into world {World}: {Error}",
                   map.name, ErrorCodeName(opened.Error()));
        return opened;
    }

    world_ = &world;
    commands_.Attach(world);
    DriveSteps(true);
    UpdateTick();
    OpenBots();
    return opened;
}

void NetServerHost::OpenBots() noexcept {
    if (shared_.settings != nullptr && shared_.dedicatedServer) {
        bots_.OpenWorld(session_, {.count = NetServerBotsSetting(),
                                   .tickRate = tickRate_,
                                   .buildId = shared_.desc.buildId});
    }
}

Result<void> NetServerHost::TryOpenReplication(World& world) noexcept {
    auto made = UniquePtr<NetWorldReplication>::TryMake(NetAllocator(), world,
                                                        &session_.Endpoint().Stats().Host());
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    const NetReplicationSettings settings = shared_.Replication();
    // 이보다 큰 번호를 받은 클라이언트는 접속을 닫는다.
    constexpr uint32 MostObjects = NetClientReplicationDesc{}.maxObjects;
    if (settings.maxObjects > MostObjects) {
        Log::Error(LogNetGame,
                   "A server world can hold at most {Most} replicated objects, not {Wanted}",
                   MostObjects, settings.maxObjects);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    NetServerReplicationDesc desc;
    desc.maxObjects = settings.maxObjects;
    desc.maxGroups = settings.maxGroups;
    desc.maxTokens = settings.maxTokens;
    desc.skipUntouched = settings.skipUntouched;
    // 접속하는 쪽에 알린 것이다. 그사이 바뀐 설정을 읽으면 레코드를 읽지 못한다.
    desc.recordGuards = recordGuards_;
    desc.checksumInterval = checksumInterval_;
    // 하위 4 bit만 간다.
    desc.worldEpoch = static_cast<uint8>(session_.WorldNumber());
    if (auto opened = made.Value()->TryOpen(desc); !opened) {
        return opened;
    }

    // 필터 하나라도 빠지면 그것을 쓰는 Actor가 보이지 않는다. 열지 않는 편이 낫다.
    NetServerReplication& replication = made.Value()->Replication();
    for (uint32 number = 1; number < shared_.filters.End(); ++number) {
        const NetFilterSet::Entry& entry = shared_.filters.At(number);
        if (entry.filter != nullptr) {
            if (auto added = replication.AddFilter(entry.name, *entry.filter); !added) {
                return added;
            }
        }
    }

    replication.SetPrioritizer(shared_.prioritizer);
    replication.SetStageClock(&session_.Endpoint().Stages());

    // World를 바꾸는 사이 모듈이 타입을 더했을 수 있으므로 이 World가 쓰는 표로 구한다.
    NetSchemaDigest schema;
    if (auto hashed = schema.TryBuild(world.Objects(), made.Value()->Types().Table()); !hashed) {
        return hashed;
    }

    NetStatBlock& stats = session_.Endpoint().Stats().Host();
    auto rpcs = UniquePtr<NetServerRpcs>::TryMake(
        NetAllocator(), made.Value()->Replication(), world.Objects(), world.Access(),
        static_cast<NetServerRpcHost&>(*this),
        NetServerRpcsDesc{.settings = settings.rpc,
                          .placed = &made.Value()->Placed(),
                          .stats = &stats,
                          .maxLeadTicks = NetInputTiming::QueueTicks});
    if (!rpcs) {
        return Result<void>::Failure(rpcs.Error());
    }

    made.Value()->Replication().Rpcs().Configure(settings.rpc, &stats);
    made.Value()->Replication().RpcLog().BeginPass(settings.logRpc, session_.Endpoint().NowNs());
    auto calls = UniquePtr<NetServerCalls>::TryMake(NetAllocator(), world, *made.Value(),
                                                    session_.Endpoint(), tick_);
    if (!calls) {
        return Result<void>::Failure(calls.Error());
    }

    auto views = UniquePtr<NetServerViews>::TryMake(NetAllocator(), world,
                                                    made.Value()->Replication(), lastView_);
    if (!views) {
        return Result<void>::Failure(views.Error());
    }

    if (auto attached = calls.Value()->TryAttach(); !attached) {
        return attached;
    }

    schema_ = Move(schema);
    session_.SetSchemaHash(schema_.Hash());
    replication_ = Move(made.Value());
    rpcs_ = Move(rpcs.Value());
    calls_ = Move(calls.Value());
    views_ = Move(views.Value());
    lastStepNs_ = session_.Endpoint().NowNs();
    return Result<void>::Success();
}

void NetServerHost::DriveSteps(bool enabled) noexcept {
    if (world_ == nullptr || world_->State() == WorldState::Destroyed) {
        return;
    }

    if (auto* steps = world_->GetSubsystem<NetStepSubsystem>()) {
        steps->SetDriver(enabled ? this : nullptr);
    }
}

void NetServerHost::EndWorld() noexcept {
    commands_.Detach();
    DriveSteps(false);
    predicted_.Clear();
    // 이어지는 Actor의 정리와 로그아웃은 복제하지 않는다. 접속자는 이 World를 떠난다.
    views_.Reset();
    calls_.Reset();
    rpcs_.Reset();
    replication_.Reset();
    session_.Endpoint().Stats().Host().Set(StatInterestEverywhere, 0);
    for (Entry& entry : players_) {
        entry.link = 0;
    }
}

Result<void> NetServerHost::TryListen(World& world, const MapDesc& map) noexcept {
    auto tickRate = TickRateOf(world);
    if (!tickRate) {
        return Result<void>::Failure(tickRate.Error());
    }

    NetHostDesc& host = shared_.desc;
    if (host.auth == nullptr && !shared_.AllowsUnverifiedPlayers()) {
        Log::Error(LogNetGame, "The server has no authentication provider and "
                               "net.server.allow_unverified_players is off");
        return Result<void>::Failure(ErrorCode::PermissionDenied);
    }

    NetSessionServerDesc desc;
    if (!host.serverKey.IsEmpty()) {
        desc.endpoint.serverKey = Move(host.serverKey);
    } else if (shared_.hasServerKey) {
        // 앞의 시작이 실패하면서 키를 썼다. 다른 키로 조용히 열지 않는다.
        Log::Error(LogNetGame, "The server key was used by a start that failed; configure it "
                               "again before opening another world");
        return Result<void>::Failure(ErrorCode::NotReady);
    } else {
        auto id = crypto::TryNewKeyId();
        auto key = id ? crypto::ChannelServerKey::TryGenerate(id.Value())
                      : Result<crypto::ChannelServerKey>::Failure(id.Error());
        if (!key) {
            return Result<void>::Failure(key.Error());
        }

        desc.endpoint.serverKey = Move(key.Value());
    }

    // 키를 먼저 넣어야 끝점의 값이 서버 것이 된다.
    if (shared_.settings != nullptr) {
        ApplyNetSessionSettings(desc);
    }

    desc.endpoint.stats.role = NetStatRole::Server;
    desc.endpoint.socket.memoryNetwork = host.memoryNetwork;
    if (host.memoryNetwork != nullptr) {
        // 가상 시각으로 도는 망이다. 읽는 스레드가 따로 돌면 결과가 달라진다.
        desc.endpoint.receiveMode = NetReceiveMode::Inline;
    }

    desc.endpoint.socket.port = host.port >= 0                ? static_cast<uint16>(host.port)
                                : shared_.settings != nullptr ? NetServerPortSetting()
                                                              : NetDefaultGamePort;
    if (host.bindAddress.IsValid() && host.memoryNetwork == nullptr) {
        desc.endpoint.socket.bindAddress = host.bindAddress.WithPort(desc.endpoint.socket.port);
    }

    desc.describeMismatch = ROCKS_BUILD_RELEASE == 0;
    desc.tickRate = tickRate.Value();
    tickRate_ = tickRate.Value();
    tickMs_ = 1'000.0 / tickRate.Value();
    const NetReplicationSettings settings = shared_.Replication();
    recordGuards_ = settings.recordGuards;
    checksumInterval_ = settings.checksumInterval;
    desc.stateChecks = static_cast<uint8>((recordGuards_ ? NetCheckRecordGuards : 0) |
                                          (checksumInterval_ != 0 ? NetCheckStateSums : 0));
    desc.contentHash = shared_.ContentHash();
    desc.content = shared_.ContentSummary();
    desc.skipContentCheck = shared_.SkipsContentCheck();
    const bool comparesContent = !(desc.contentHash == NetSessionHash{});
    const bool skipsContentCheck = desc.skipContentCheck;
    const StringView serverName = host.serverName.IsEmpty() && shared_.settings != nullptr
                                      ? NetServerNameSetting()
                                      : host.serverName;
    desc.worldName = map.name;
    desc.worldOptions = map.options;
    desc.serverName = serverName;
    desc.buildId = host.buildId;
    desc.auth = host.auth != nullptr ? host.auth : &unverified_;
    if (!IsNetSessionText(desc.serverName, NetMaxServerNameBytes)) {
        Log::Error(LogNetGame, "net.server.name is longer than {Limit} bytes or not plain text",
                   NetMaxServerNameBytes);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 통계의 칸은 끝점을 만들 때 정해진다.
    if (auto registered = TryRegisterNetGameStats(); !registered) {
        return registered;
    }

    if (auto ready = session_.TryInitialize(Move(desc), *this); !ready) {
        return ready;
    }

    if (auto added = shared_.diagnostics.TryAdd("server", session_.Endpoint()); !added) {
        return added;
    }

    shared_.diagnostics.SetTickRate(tickRate.Value());
    listening_ = true;
    shared_.SetRole(config::NetworkRole::Server);
    Log::Info(LogNetGame, "Server listens on {Address} at {Rate} ticks per second",
              session_.Endpoint().LocalAddress(), tickRate.Value());
    if (skipsContentCheck) {
        Log::Warning(LogNetGame, "net.dev.skip_content_check is on: clients with other levels and "
                                 "prefabs can join");
    } else if (!comparesContent) {
        Log::Warning(LogNetGame,
                     "This server has no content hash because its content is not cooked, so every "
                     "client will be refused. Cook the content or turn on "
                     "net.dev.skip_content_check");
    }

    if (recordGuards_ || checksumInterval_ != 0) {
        Log::Info(LogNetGame,
                  "Replication checks are on and make every record larger: guards {Guards}, a sum "
                  "with one of {Interval} records (0 is never)",
                  recordGuards_, checksumInterval_);
    }

    StartMetrics(serverName, tickRate.Value());
    return Result<void>::Success();
}

void NetServerHost::StartMetrics(StringView serverName, uint32 tickRate) noexcept {
    if (shared_.settings == nullptr || !shared_.dedicatedServer) {
        return;
    }

    auto started =
        metrics_.TryStart(session_.Endpoint(), {.settings = NetMetricsSetting(),
                                                .serverName = serverName,
                                                .build = shared_.desc.buildId,
                                                .configuration = BuildConfiguration,
                                                .run = session_.Instance(),
                                                .maxPlayers = session_.Limits().maxPlayers,
                                                .tickRate = tickRate});
    if (!started) {
        Log::Warning(LogNetGame, "The server runs without metrics: {Error}",
                     ErrorCodeName(started.Error()));
    }
}

NetMetricsState NetServerHost::MetricsState() noexcept {
    return {.world = world_ != nullptr ? world_->Name() : StringView(),
            .players = PlayerCount(),
            // 봇의 수는 조금 묵은 것이다.
            .bots = math::Min(bots_.PlayingCount(), PlayerCount()),
            .workers = workers_,
            .objects = replication_ ? replication_->Replication().ObjectCount() : 0};
}

void NetServerHost::CloseWorld(GameInstance& game, World& world) noexcept {
    EndWorld();
    const Engine& engine = game.GetEngine();
    const bool ending = engine.State() != EngineState::Running || engine.IsExitRequested();
    if (ending) {
        bots_.Stop();
    }

    session_.CloseAll(ending ? NetCloseReason::ServerShutdown : NetCloseReason::Travel);
    // 되풀이해 보내는 것은 새 tick이 아니다. 지금이나 다음 tick의 것에 함께 든다.
    const NetStageSpan span(session_.Endpoint().Stages(), NetStage::SendFinish);
    for (uint32 index = 0; index < CloseSendCount && listening_; ++index) {
        Send();
    }

    // PlayerController는 World가 끝날 때 로그아웃했다(21.3절).
    players_.Clear();
    tickBase_ += world.Clock().FixedStepCount();
    world_ = nullptr;
}

void NetServerHost::UpdateTick() noexcept {
    const uint64 steps = tickBase_ + (world_ != nullptr ? world_->Clock().FixedStepCount() : 0);
    tick_ = NetTick(steps != 0 ? steps : 1);
}

void NetServerHost::ReceiveOnce(GameInstance& game) noexcept {
    UpdateTick();
    RecordTickStats();
    RemoveLeftPlayers(game);
    game_ = &game;
    receiveNs_ = session_.Endpoint().NowNs();
    auto received = session_.Receive(tick_);
    game_ = nullptr;
    RemoveLeftPlayers(game);
    if (!received) {
        HandleSocketFailure(received.Error());
        return;
    }

    StartPlayers(game);
}

void NetServerHost::StartPlayers(GameInstance& game) noexcept {
    const uint32 timeoutMs = shared_.ServerStartTimeoutMs();
    // 게임 코드가 World를 없앨 수 있다. 그러면 복제도 접속자의 목록도 빈다.
    for (usize index = 0; replication_ && index < players_.Size(); ++index) {
        Entry& entry = players_[index];
        NetSessionPlayer* player = entry.link != 0 && !entry.left && entry.start.IsWaiting()
                                       ? session_.FindPlayer(entry.connectionId)
                                       : nullptr;
        if (player == nullptr || player->Connection().State() != NetConnectionState::Open ||
            TryStart(game, entry, *player)) {
            continue;
        }

        if (entry.start.IsLate(session_.Endpoint().Watched(), timeoutMs)) {
            StringBuilder<256> text(NetAllocator());
            (void)entry.start.DescribeWait(*replication_, entry.link, text);
            Log::Warning(LogNetGame,
                         "Player {Player} did not start within {Timeout} ms and is removed; it was "
                         "waiting for {What}",
                         player->Id(), timeoutMs, text.View());
            session_.Endpoint().Stats().Host().Add(StatInitialSyncTimeouts);
            player->Connection().Close(NetCloseReason::StartTimeout);
        }
    }
}

bool NetServerHost::TryStart(GameInstance& game, Entry& entry, NetSessionPlayer& player) noexcept {
    const ObjectHandle controller = ControllerOf(entry);
    const auto state = world_->With<PlayerController>(
        controller, [](PlayerController& value) noexcept { return value.PlayerStateHandle(); });
    if (!state || world_->IsDestroyRequested(controller)) {
        // 상대는 PlayerController 없이 레벨을 읽지 못하므로, 두면 시한까지 까닭 모르게 기다린다.
        Log::Warning(LogNetGame,
                     "Player {Player} lost its player controller before it started and is removed",
                     player.Id());
        player.Connection().Close(NetCloseReason::Kicked);
        return true;
    }

    // 받을 객체를 다 적지 못한 연결은 남은 것이 없어 보인다. 다음 Replicate가 닫는다.
    if (replication_->Replication().HasFailed(entry.link) ||
        !entry.start.IsSynced(*replication_, entry.link)) {
        return false;
    }

    // 복제하지 않거나 보낼 수 없는 PlayerState를 있다고 하면 상대가 제 시한까지 기다린다.
    const NetServerReplication& replication = replication_->Replication();
    const bool hasState = world_->HasActor(state.Value()) &&
                          replication.HasOrAwaits(entry.link, replication.Find(state.Value()));
    auto started = session_.TryStartPlayer(player, hasState);
    if (!started) {
        // 메모리가 모자라면 다음에 다시 하고, 닫기로 한 연결(NotReady)이면 그 까닭대로 닫히게 둔다.
        if (started.Error() == ErrorCode::OutOfMemory || started.Error() == ErrorCode::NotReady) {
            return false;
        }

        Log::Warning(LogNetGame, "Player {Player} could not be started: {Error}", player.Id(),
                     ErrorCodeName(started.Error()));
        player.Connection().Close(NetCloseReason::InternalError);
        return true;
    }

    // 이 뒤로 온 RPC는 받는다. 상대는 시작하라는 메시지를 받은 뒤에만 보낸다.
    rpcs_->SetStarted(entry.link);
    entry.ticks->Start(ranTick_);
    entry.start.Finish(*replication_, entry.link, player.Id(), session_.Endpoint().NowNs(),
                       player.Connection().Stats().Total(StatPacketSentBytes),
                       session_.Endpoint().Stats().Host());
    // 그사이 게임이 내보냈으면 부를 것이 없다.
    (void)game.NotifyPlayerStarted(entry.player.Handle());
    return true;
}

void NetServerHost::BeginStep(uint64 fixedStepIndex) noexcept {
    ranTick_ = NetTick(tickBase_ + fixedStepIndex + 1);
    if (rpcs_) {
        lastStepNs_ = session_.Endpoint().NowNs();
        rpcs_->Run(lastStepNs_);
    }

    // RPC가 조종하는 것을 바꿨으면 이 스텝부터 그것을 돌린다.
    PrepareInputs();
}

void NetServerHost::ListControlled(const Entry& entry) noexcept {
    controlled_.Clear();
    const auto pawn = world_->With<PlayerController>(
        ControllerOf(entry), [](PlayerController& value) noexcept { return value.PawnHandle(); });
    uint64 bits = 0;
    const NetServerReplication& replication = replication_->Replication();
    const auto add = [&](ObjectHandle actor) noexcept {
        const uint64 more = replication.PredictedBitsOf(replication.Find(actor));
        if (bits + more <= NetMaxGroupStateBits) {
            bits += more;
            // 메모리가 모자라 빠진 것은 이번만 묶음을 떠난다.
            (void)controlled_.TryPushBack(actor);
            return;
        }

        replication_->Placements().SetMovedByController(actor, false);
        if (!toldTooLarge_.Contains(actor) && toldTooLarge_.TryPushBack(actor)) {
            Log::Error(
                LogNetGame,
                "Actor #{Slot} is not predicted by its player: its Predicted fields can take "
                "{Bits} bits, and {Used} of the {Most} bits of the player are in use",
                actor.slot, more, bits, NetMaxGroupStateBits);
        }
    };
    if (pawn && !pawn.Value().IsNull()) {
        add(pawn.Value());
    }

    for (const ObjectHandle actor : predicted_) {
        if (replication_->OwnerConnectionOf(actor) == entry.link && !controlled_.Contains(actor)) {
            add(actor);
        }
    }
}

void NetServerHost::PrepareInputs() noexcept {
    if (!replication_) {
        return;
    }

    for (usize index = predicted_.Size(); index-- > 0;) {
        if (!world_->HasActor(predicted_[index])) {
            (void)predicted_.TryRemoveAt(index);
        }
    }

    for (usize index = toldTooLarge_.Size(); index-- > 0;) {
        if (!world_->HasActor(toldTooLarge_[index])) {
            (void)toldTooLarge_.TryRemoveAt(index);
        }
    }

    const auto* steps = world_->GetSubsystem<NetStepSubsystem>();
    const uint32 maxRepeat = shared_.Replication().ticks.maxRepeat;
    for (Entry& entry : players_) {
        if (entry.link == 0) {
            continue;
        }

        ListControlled(entry);
        NetInputServerReferences references(replication_->Replication(), entry.link,
                                            world_->Objects(), world_->Access());
        NetInputQueue& inputs = entry.ticks->Inputs();
        inputs.SetMaxRepeat(maxRepeat);
        if (steps != nullptr) {
            entry.control.Sync(*steps, controlled_.View(), replication_->Types().Table(), inputs);
            for (const ObjectHandle actor : controlled_) {
                replication_->Placements().SetMovedByController(
                    actor, entry.control.MovesRootOf(*steps, actor, references));
            }
        }

        entry.ticks->Run(ranTick_, receiveNs_, {.references = &references});
    }
}

void NetServerHost::RunStep(NetStepSubsystem& steps, const TickContext& context) noexcept {
    NetStepContext step{.tick = ranTick_.value,
                        .deltaSeconds = static_cast<float>(context.deltaSeconds),
                        .stepTimeSeconds =
                            static_cast<double>(ranTick_.value) * context.deltaSeconds};
    for (Entry& entry : players_) {
        if (entry.link != 0) {
            NetInputServerReferences references(replication_->Replication(), entry.link,
                                                world_->Objects(), world_->Access());
            entry.control.Run(steps, entry.ticks->Inputs().Group(), step, references);
        }
    }

    step.flags = NetStepFlags::Authority | NetStepFlags::FirstRun | NetStepFlags::InputReal;
    steps.StepRest(step);
}

void NetServerHost::EndStep(NetStepSubsystem& steps, const TickContext&) noexcept {
    for (Entry& entry : players_) {
        if (entry.link != 0 && replication_) {
            entry.control.EndStep(steps, replication_->Replication(), replication_->Types().Table(),
                                  world_->Objects(), world_->Access());
        }
    }
}

Result<void> NetServerHost::AddToPredictionGroup(ObjectHandle actor) noexcept {
    if (!replication_ || world_ == nullptr || !world_->HasActor(actor)) {
        return Result<void>::Failure(replication_ ? ErrorCode::NotFound : ErrorCode::NotReady);
    }

    return predicted_.Contains(actor) ? Result<void>::Success() : predicted_.TryPushBack(actor);
}

void NetServerHost::RemoveFromPredictionGroup(ObjectHandle actor) noexcept {
    for (usize index = 0; index < predicted_.Size(); ++index) {
        if (predicted_[index] == actor) {
            (void)predicted_.TryRemoveAt(index);
            return;
        }
    }
}

void NetServerHost::RunCallsWithoutSteps() noexcept {
    // 이 frame에 스텝이 있으면 거기서 돈다. 스텝 사이의 frame도 다음 스텝을 기다린다.
    if (!rpcs_ || world_->LastStep().fixedSteps != 0) {
        return;
    }

    const uint64 now = session_.Endpoint().NowNs();
    if (world_->IsPaused() || now - lastStepNs_ >= MaxStepWaitNs) {
        rpcs_->Run(now);
    }
}

NetFrameOutcome NetServerHost::OnFrame(NetSessionPlayer& player, NetFrameKind kind,
                                       NetBitReader& reader) noexcept {
    if (kind == NetFrameKind::Input) {
        for (Entry& entry : players_) {
            if (entry.connectionId == player.Id() && entry.link != 0) {
                NetInputServerReferences references(replication_->Replication(), entry.link,
                                                    world_->Objects(), world_->Access());
                return entry.ticks->ReadInput(reader, player.Connection().LastReceiveNs(),
                                              {.references = &references});
            }
        }

        return NetFrameOutcome::Accepted;
    }

    if (kind != NetFrameKind::Rpc) {
        return NetFrameOutcome::Rejected;
    }

    // World를 바꾸는 동안 엇갈린 것은 버린다.
    const uint32 link = ReplicationLinkOf(player.Id());
    return link != 0 ? rpcs_->ReadFrame(link, reader, session_.Endpoint().NowNs(), tick_.value)
                     : NetFrameOutcome::Accepted;
}

NetSessionPlayer* NetServerHost::PlayerOfLink(uint32 link) noexcept {
    for (const Entry& entry : players_) {
        if (entry.link == link) {
            return entry.left ? nullptr : session_.FindPlayer(entry.connectionId);
        }
    }

    return nullptr;
}

bool NetServerHost::FindSender(uint32 link, NetRpcSender& sender) noexcept {
    for (const Entry& entry : players_) {
        if (entry.link != link) {
            continue;
        }

        sender = {.player = entry.player.Handle(), .connection = entry.connectionId};
        const NetSessionPlayer* player =
            entry.left ? nullptr : session_.FindPlayer(entry.connectionId);
        return player != nullptr && player->Connection().State() == NetConnectionState::Open;
    }

    return false;
}

bool NetServerHost::CanRun(ObjectHandle object) noexcept {
    if (world_->IsDestroyRequested(object)) {
        return false;
    }

    const auto owner = world_->With<Component>(
        object, [](Component& component) noexcept { return component.GetOwner(); });
    return !owner || !world_->IsDestroyRequested(owner.Value());
}

void NetServerHost::OnViolation(uint32 link, StringView rpc, StringView what) noexcept {
    ReportViolation(link, rpc, what, NetFrameKind::Rpc);
}

void NetServerHost::ReportViolation(uint32 link, StringView rpc, StringView what,
                                    NetFrameKind kind) noexcept {
    NetSessionPlayer* player = PlayerOfLink(link);
    if (player == nullptr) {
        return;
    }

    // 한도 아래로 계속 어기는 접속자가 로그를 채우지 못하게 한다. 연결의 이력과 통계는 모두 센다.
    const uint64 now = session_.Endpoint().NowNs();
    for (Entry& entry : players_) {
        if (entry.link != link) {
            continue;
        }

        if (entry.violationNs != 0 && now - entry.violationNs < ViolationReportNs) {
            ++entry.violations;
            break;
        }

        Log::Warning(LogNetGame,
                     "Player {Player} {What}{Separator}{Rpc}. {Count} violations were not reported "
                     "since the last one",
                     player->Id(), what, rpc.IsEmpty() ? "" : ": ", rpc, entry.violations);
        entry.violationNs = now;
        entry.violations = 0;
        break;
    }

    player->Connection().ReportClientViolation(static_cast<uint32>(kind));
}

void NetServerHost::OnFlood(uint32 link, StringView rpc) noexcept {
    if (NetSessionPlayer* player = PlayerOfLink(link)) {
        Log::Warning(LogNetGame,
                     "Player {Player} keeps calling far more RPCs than allowed and is removed; the "
                     "last one was {Rpc}",
                     player->Id(),
                     rpc.IsEmpty() ? StringView("empty or of an object it may not call") : rpc);
        player->Connection().Close(NetCloseReason::RpcFlood);
    }
}

void NetServerHost::OnValidationFailed(uint32 link, StringView rpc) noexcept {
    if (NetSessionPlayer* player = PlayerOfLink(link)) {
        Log::Warning(LogNetGame,
                     "Player {Player} is removed: the validation function of {Rpc} refused what it "
                     "sent",
                     player->Id(), rpc);
        player->Connection().Close(NetCloseReason::RpcValidationFailed);
    }
}

void NetServerHost::RecordTickStats() noexcept {
    if (shared_.tickStats == nullptr) {
        return;
    }

    const NetTickStats stats = shared_.tickStats(shared_.tickStatsContext);
    NetStatBlock& host = session_.Endpoint().Stats().Host();
    // 줄었으면 새로 시작한 루프다.
    const auto added = [](uint64 now, uint64 before) noexcept {
        return now >= before ? now - before : now;
    };
    host.Add(StatTickDropped, added(stats.droppedTicks, recordedTicks_.droppedTicks));
    host.Add(StatTickOverrun, added(stats.overrunTicks, recordedTicks_.overrunTicks));
    if (stats.lastTickNs != 0) {
        host.Record(StatTickDurationMs, static_cast<double>(stats.lastTickNs) * 1e-6);
    }

    if (stats.measuredHz > 0.0) {
        host.Set(StatTickMeasuredHz, stats.measuredHz);
    }

    recordedTicks_ = stats;
}

AllocationStats NetServerHost::CountAllocations() noexcept {
    const bool counts = session_.Endpoint().Stats().Host().Detail() >= NetStatDetailed;
    return counts ? NetAllocationStats() : AllocationStats{};
}

void NetServerHost::AddAllocations(const AllocationStats& before,
                                   const AllocationStats& after) noexcept {
    // 접속을 듣는 서버는 이미 할당한 것이 있다. 0이면 세지 않은 것이다.
    if (before.totalAllocations != 0 && after.totalAllocations != 0) {
        session_.Endpoint().Stages().NoteAllocations(after.totalAllocations -
                                                     before.totalAllocations);
    }
}

void NetServerHost::RecordStages(const AllocationStats& memory) noexcept {
    constexpr double MsPerNs = 1e-6;
    NetStageClock& stages = session_.Endpoint().Stages();
    stages.FinishTick();
    const NetStageTimes& times = stages.Last();
    NetStatBlock& host = session_.Endpoint().Stats().Host();
    host.Record(StatTickNetworkMs, static_cast<double>(times.TotalNs()) * MsPerNs);
    for (usize index = 0; index < NetStageCount; ++index) {
        const uint64 elapsed = times.ElapsedNs(static_cast<NetStage>(index));
        host.Record(StatTickStageMs[index], static_cast<double>(elapsed) * MsPerNs);
    }

    const uint64 prepared = times.WorkNs(NetStage::SendPrepare);
    host.Record(StatTickPrepareWorkMs, static_cast<double>(prepared) * MsPerNs);
    const uint64 captured = times.WorkNs(NetStage::SendCapture);
    host.Record(StatTickCaptureWorkMs, static_cast<double>(captured) * MsPerNs);
    const uint64 judged = times.WorkNs(NetStage::SendJudge);
    host.Record(StatTickJudgeWorkMs, static_cast<double>(judged) * MsPerNs);
    const uint64 applied = times.WorkNs(NetStage::SendApply);
    host.Record(StatTickApplyWorkMs, static_cast<double>(applied) * MsPerNs);
    const uint64 written = times.WorkNs(NetStage::SendWrite);
    host.Record(StatTickWriteWorkMs, static_cast<double>(written) * MsPerNs);
    host.Record(StatTickWorkers, static_cast<double>(times.workers));
    host.Add(StatTickRepaired, times.repaired);
    host.Record(StatTickWriteLongestMs, static_cast<double>(times.longestConnectionNs) * MsPerNs);
    host.Record(StatMemTickAllocs, static_cast<double>(times.allocations));
    host.Set(StatMemTotalBytes, static_cast<double>(memory.liveBytes));
    const NetReplicationMemory used =
        replication_ ? replication_->Replication().Memory() : NetReplicationMemory{};
    host.Set(StatMemStoreBytes, static_cast<double>(used.storeBytes));
    host.Set(StatMemConnectionBytes, static_cast<double>(used.connectionBytes));
    if (metrics_.IsStarted()) {
        metrics_.NoteTick(times, shared_.tickStats != nullptr ? recordedTicks_.lastTickNs : 0);
        // 방금 끝난 tick은 켜기 전의 것이다.
        metrics_.SetInterval(NetMetricsSetting().intervalMs);
        metrics_.Update(MetricsState());
    }
}

void NetServerHost::Receive(GameInstance& game) noexcept {
    if (!listening_) {
        return;
    }

    // 할당의 수를 모으는 시간은 재는 구간에 넣지 않는다.
    const AllocationStats before = CountAllocations();
    {
        const NetStageSpan span(session_.Endpoint().Stages(), NetStage::ReceiveProcess);
        ReceiveOnce(game);
    }

    AddAllocations(before, CountAllocations());
}

void NetServerHost::Send() noexcept {
    if (!listening_) {
        return;
    }

    // 받는 도중에 보낸 것이면 바깥의 구간이 세고, 그 tick의 송신이 함께 적는다.
    if (session_.Endpoint().Stages().IsRunning()) {
        const NetStageSpan span(session_.Endpoint().Stages(), NetStage::SendPrepare);
        SendOnce();
        return;
    }

    const AllocationStats before = CountAllocations();
    {
        const NetStageSpan span(session_.Endpoint().Stages(), NetStage::SendPrepare);
        SendOnce();
    }

    const AllocationStats after = CountAllocations();
    AddAllocations(before, after);
    RecordStages(after);
    PostLevels();
    bots_.Update(session_.Endpoint().NowNs());
}

void NetServerHost::PostLevels() noexcept {
    const bool isWritten = metrics_.WritesLevels();
    if (!replication_ || (!isWritten && !bots_.WantsLevels()) ||
        !replication_->HaveLevelsChanged()) {
        return;
    }

    // 레벨을 줄지어 올리는 동안 tick마다 명단을 복사하지 않는다.
    const uint64 nowNs = session_.Endpoint().NowNs();
    if (levelsSequence_ != 0 && nowNs - levelsPostedNs_ < NetMsToNs(LevelsIntervalMs)) {
        return;
    }

    // 쓰는 스레드와 봇의 스레드가 함께 읽는다. 읽고 나면 바뀐 것을 잊으므로 나머지를 먼저 만든다.
    auto made = SharedPtr<NetLevelRoster>::TryMake(NetAllocator());
    auto document = isWritten ? UniquePtr<NetLevelsDocument>::TryMake(NetAllocator())
                              : Result<UniquePtr<NetLevelsDocument>>::Success({});
    if (!made || !document || !replication_->TryListLevels(*made.Value())) {
        return; // 다음 tick에 다시 한다
    }

    NetLevelRoster& roster = *made.Value();
    roster.run = session_.Instance();
    roster.worldNumber = session_.WorldNumber();
    roster.sequence = ++levelsSequence_;
    levelsPostedNs_ = nowNs;
    bots_.FollowLevels(made.Value());
    if (isWritten) {
        document.Value()->roster = Move(made.Value());
        metrics_.PostLevels(Move(document.Value()));
    }
}

void NetServerHost::SendOnce() noexcept {
    if (replication_) {
        commands_.SendReplies();
        Replicate();
        ReserveWriters();
    }

    if (auto sent = session_.Send(tick_); !sent) {
        HandleSocketFailure(sent.Error());
    }

    workers_ = session_.Endpoint().Jobs().WorkerCount();
    // 엔진의 것이다. World가 바뀌거나 끝날 수 있는 동안 쥐고 있지 않는다.
    session_.Endpoint().Jobs().SetWorkers(nullptr);
    // 예산이 없으면 WriteFrames가 불리지 않는다. 보낸 뒤에야 이번에 막혔는지를 안다.
    for (const Entry& entry : players_) {
        NetSessionPlayer* player = replication_ && entry.link != 0 && !entry.left
                                       ? session_.FindPlayer(entry.connectionId)
                                       : nullptr;
        if (player != nullptr) {
            player->Connection().Stats().Set(
                StatPriorityUnsentPasses,
                replication_->Replication().LinkCounts(entry.link).unsentPasses);
        }
    }
}

void NetServerHost::ReserveWriters() noexcept {
    const auto reserved =
        replication_->Replication().TryReserveWriters(session_.Endpoint().Jobs().WorkerCount());
    canWriteState_ = reserved.IsOk();
    if (canWriteState_) {
        isShortageTold_ = false;
    } else if (!isShortageTold_) {
        isShortageTold_ = true;
        Log::Error(LogNetGame,
                   "There was no memory for the jobs that write the connections: {Error}. No state "
                   "is sent until there is",
                   ErrorCodeName(reserved.Error()));
    }
}

void NetServerHost::Replicate() noexcept {
    const NetReplicationSettings settings = shared_.Replication();
    session_.Endpoint().Jobs().SetWorkers(settings.sendParallel ? world_->GcScheduler() : nullptr);
    replication_->Replication().Interest().SetSettings(settings.interest);
    replication_->Replication().SetSendSettings(settings.send);
    replication_->Prepare();
    for (const Entry& entry : players_) {
        SyncPlayer(entry);
    }

    replication_->Replication().RpcLog().BeginPass(settings.logRpc, session_.Endpoint().NowNs());
    rpcs_->SetSettings(settings.rpc);
    NetRpcOutbox& sent = replication_->Replication().Rpcs();
    sent.Configure(settings.rpc, &session_.Endpoint().Stats().Host());
    replication_->Capture(tick_.ToWire(),
                          {.nowMs = session_.Endpoint().NowNs() / NetMsToNs(1),
                           .tickMs = tickMs_,
                           .watched = session_.Endpoint().Watched()},
                          &session_.Endpoint().Jobs());
    for (const Entry& entry : players_) {
        if (entry.link != 0) {
            NetSessionPlayer* player =
                entry.left ? nullptr : session_.FindPlayer(entry.connectionId);
            sent.SetSilent(entry.link, player == nullptr || player->Connection().IsUnstable());
        }
    }

    sent.BeginPass(session_.Endpoint().NowNs());
    replication_->VerifyDirty(settings.verifyDirty);
    replication_->Replication().SetTrafficDetail(settings.fieldStats);
    replication_->Replication().AdvanceTraffic(session_.Endpoint().NowNs());
    replication_->Replication().ReportMissingTargets(session_.Endpoint().NowNs());
    const NetServerLevels& levels = replication_->Replication().Levels();
    const bool hasNotes = shared_.WritesCaptureNotes() && replication_->CaptureNames();
    session_.Endpoint().SetCaptureNotes(hasNotes);
    clockIntervalNs_ = NetMsToNs(settings.ticks.intervalMs);
    for (Entry& entry : players_) {
        NetSessionPlayer* player =
            entry.link != 0 && !entry.left ? session_.FindPlayer(entry.connectionId) : nullptr;
        if (player != nullptr && replication_->Replication().HasFailed(entry.link)) {
            if (player->Connection().State() == NetConnectionState::Open) {
                if (replication_->Replication().IsTableFull(entry.link)) {
                    Log::Error(LogNetGame,
                               "Player {Player} is removed: it receives more objects than one "
                               "connection can track. Lower net.repl.max_objects or how far "
                               "objects are visible",
                               player->Id());
                } else {
                    Log::Error(LogNetGame,
                               "Player {Player} is removed: there was no memory to track an "
                               "object it receives",
                               player->Id());
                }

                player->Connection().Close(NetCloseReason::InternalError);
            }
        } else if (player != nullptr) {
            PublishScope(entry, player->Connection());
            entry.ticks->SetState(tick_, world_->IsPaused(),
                                  static_cast<float>(world_->Clock().TimeScale()));
            NetInputServerReferences references(replication_->Replication(), entry.link,
                                                world_->Objects(), world_->Access());
            NetControlMember members[NetMaxInputMembers];
            entry.ticks->SetLayout(entry.control.Describe(references, members));
            // 구성원은 Actor와 그 Component이고 상태는 Actor마다 하나로 간다.
            NetObjectId predicted[NetMaxControlledObjects];
            usize predictedCount = 0;
            for (const NetControlMember& member : entry.ticks->Layout().Members()) {
                bool isKnown = false;
                for (usize at = 0; at < predictedCount; ++at) {
                    isKnown = isKnown || predicted[at] == member.object.object;
                }

                if (!isKnown) {
                    predicted[predictedCount++] = member.object.object;
                }
            }

            replication_->Replication().SetControlled(
                entry.link, Span<const NetObjectId>(predicted, predictedCount));
            PublishTicks(entry, player->Connection().Stats());
            if (hasNotes) {
                // 메시지를 넣기 앞이어야 그 쪽지가 이 표의 것이 된다.
                player->Connection().SetCaptureNames(replication_->CaptureNames());
            }

            NetConnectionSender sender(player->Connection());
            replication_->SendMessages(entry.link, sender);
            if (const NetLevelMismatch* mismatch = levels.MismatchOf(entry.link)) {
                WriteRoster(mismatch->key);
                // 다른 내용의 레벨로는 이어 갈 수 없다. 까닭은 등록한 쪽이 남겼다.
                player->Connection().Close(NetCloseReason::ContentMismatch);
            } else if (const NetRpcOutboxFailure failure = sent.FailureOf(entry.link);
                       failure != NetRpcOutboxFailure::None) {
                // 닿는다고 약속한 RPC를 잃었다. 까닭은 그것이 난 자리에서 남겼다.
                player->Connection().Close(failure == NetRpcOutboxFailure::Overflow
                                               ? NetCloseReason::ReliableOverflow
                                               : NetCloseReason::InternalError);
            } else {
                entry.start.Advance(*replication_, entry.link, session_.Endpoint().NowNs());
            }
        }
    }
}

void NetServerHost::WriteRoster(const Guid& key) noexcept {
    // 그사이 내린 레벨이면 쓸 것이 없다. 다시 올린 뒤에 어긋나면 그때 쓴다.
    const ObjectHandle level = replication_->FindReplicatedLevel(key);
    // 틀린 클라이언트가 거듭 들어와도 파일은 레벨마다 하나다. 적을 메모리가 없으면 쓰지 않는다.
    if (level.IsNull() || writtenRosters_.Contains(key) ||
        writtenRosters_.Size() >= MaxWrittenRosters || !writtenRosters_.TryPushBack(key)) {
        return;
    }

    StringBuilder<> text(NetAllocator());
    String path(NetAllocator());
    auto written = DescribeNetRoster(*world_, level, {}, text);
    written =
        written ? shared_.TryWriteStateFile("server-levels", text.View(), path) : Move(written);
    if (written) {
        Log::Error(LogNetGame,
                   "Wrote the actors placed in that level to {Path}. Compare it with the file of "
                   "the client to find the ones that differ",
                   path.View());
    } else {
        Log::Error(LogNetGame, "Cannot write the actors placed in that level: {Error}",
                   ErrorCodeName(written.Error()));
    }
}

ObjectHandle NetServerHost::ControllerOf(const Entry& entry) const noexcept {
    auto controller = rocks::detail::WithEngineObject<NetPlayer>(
        shared_.engine->Objects(), entry.player.Handle(),
        [](NetPlayer& player) noexcept { return player.PlayerControllerHandle(); });
    return controller ? controller.Value() : ObjectHandle{};
}

ObjectHandle NetServerHost::ControllerOf(uint32 connectionId) const noexcept {
    for (const Entry& entry : players_) {
        if (entry.connectionId == connectionId) {
            return ControllerOf(entry);
        }
    }

    return {};
}

NetSessionPlayer* NetServerHost::PlayerOf(ObjectHandle controller) noexcept {
    for (const Entry& entry : players_) {
        if (!entry.left && ControllerOf(entry) == controller) {
            NetSessionPlayer* player = session_.FindPlayer(entry.connectionId);
            return player != nullptr && player->Connection().State() == NetConnectionState::Open
                       ? player
                       : nullptr;
        }
    }

    return nullptr;
}

Result<void> NetServerHost::SetFilterData(uint32 connectionId, uint32 data) noexcept {
    NetSessionPlayer* player = listening_ ? session_.FindPlayer(connectionId) : nullptr;
    if (player == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    player->SetFilterData(data);
    // 아직 World에 들지 않았으면 들 때 넘긴다.
    if (const uint32 link = ReplicationLinkOf(connectionId); link != 0) {
        replication_->Replication().SetFilterData(link, data);
    }

    return Result<void>::Success();
}

void NetServerHost::SyncPlayer(const Entry& entry) noexcept {
    if (entry.link == 0) {
        return;
    }

    const ObjectHandle owner = ControllerOf(entry);
    auto pawn = world_->With<PlayerController>(
        owner, [](PlayerController& value) noexcept { return value.PawnHandle(); });
    ListControlled(entry);
    replication_->SyncPlayer(entry.link, owner, pawn ? pawn.Value() : ObjectHandle{},
                             controlled_.View());
    views_->Sync(entry.link, owner, entry.connectionId);
}

Result<void> NetServerHost::ListConnectionIds(Array<uint32>& ids) const noexcept {
    ids.Clear();
    for (const Entry& entry : players_) {
        if (entry.link > ids.Size()) {
            if (auto grown = ids.TryResize(entry.link); !grown) {
                return grown;
            }
        }

        if (entry.link != 0) {
            ids[entry.link - 1] = entry.connectionId;
        }
    }

    return Result<void>::Success();
}

Result<void> NetServerHost::DescribeStart(uint32 connectionId, StringBuilderBase& out) noexcept {
    for (const Entry& entry : players_) {
        if (entry.connectionId == connectionId && entry.link != 0 && entry.start.IsWaiting()) {
            out.AppendFormat("  not started for {} ms; waits for ",
                             entry.start.WaitedMs(session_.Endpoint().NowNs()));
            (void)entry.start.DescribeWait(*replication_, entry.link, out);
            out.Append("\n");
        }
    }

    return out.Status();
}

uint32 NetServerHost::ReplicationLinkOf(uint32 connectionId) const noexcept {
    for (const Entry& entry : players_) {
        if (entry.connectionId == connectionId) {
            return entry.link;
        }
    }

    return 0;
}

void NetServerHost::OnFramesWritten() noexcept {
    if (replication_) {
        replication_->FinishWrites();
    }
}

bool NetServerHost::WriteFrames(NetSessionPlayer& player, NetPacketWriter& packet,
                                uint32 worker) noexcept {
    for (Entry& entry : players_) {
        if (entry.connectionId == player.Id() && entry.link != 0) {
            // 작고, 클라이언트의 시계가 이것을 기다린다. 상태를 쓸 자리가 없어도 보낸다.
            // 예측하는 것의 상태를 그 앞에 둔다. 이 패킷만 받아도 견줄 수 있는지를 함께 알린다.
            const uint64 nowNs = session_.Endpoint().NowNs();
            if (entry.ticks->IsClockDue(nowNs, clockIntervalNs_)) {
                const bool isComplete =
                    canWriteState_ && entry.ticks->Layout().count != 0 &&
                    replication_->WriteControlledAs(worker, entry.link, packet,
                                                    entry.ticks->MostClockBytes());
                if (entry.ticks->WriteClock(packet, nowNs, clockIntervalNs_, isComplete)) {
                    return true;
                }
            }

            if (!canWriteState_) {
                return false;
            }

            const bool hasMore = replication_->WriteStateAs(worker, entry.link, packet);
            PublishSending(entry, player.Connection().Stats());
            return hasMore;
        }
    }

    // 앞 World의 것이 남지 않게 한다.
    for (const NetStat* stat :
         {&StatInterestScopeSize, &StatInterestLeavePending, &StatPriorityUnsentPasses,
          &StatPriorityPending, &StatPriorityStarved, &StatPriorityMaxWait}) {
        player.Connection().Stats().Set(*stat, 0);
    }

    return false;
}

void NetServerHost::PublishScope(Entry& entry, NetConnection& connection) noexcept {
    const NetLinkCounts counts = replication_->Replication().LinkCounts(entry.link);
    NetStatBlock& stats = connection.Stats();
    stats.Set(StatInterestScopeSize, counts.scope);
    stats.Set(StatInterestLeavePending, counts.leaving);
    stats.Add(StatInterestEntered, counts.entered - entry.counted.entered);
    stats.Add(StatInterestLeft, counts.left - entry.counted.left);
    entry.counted.entered = counts.entered;
    entry.counted.left = counts.left;

    const uint64 nowNs = session_.Endpoint().NowNs();
    if (nowNs - entry.scopeNoteNs < ScopeNoteIntervalNs) {
        return;
    }

    const uint64 entered = counts.entered - entry.notedEntered;
    const uint64 left = counts.left - entry.notedLeft;
    if (entered + left > ScopeNoteChanges) {
        connection.NoteScopeChange(static_cast<uint32>(entered), static_cast<uint32>(left));
    }

    entry.scopeNoteNs = nowNs;
    entry.notedEntered = counts.entered;
    entry.notedLeft = counts.left;
}

void NetServerHost::PublishSending(Entry& entry, NetStatBlock& stats) noexcept {
    const NetLinkCounts counts = replication_->Replication().LinkCounts(entry.link);
    stats.Set(StatPriorityPending, counts.pending);
    stats.Set(StatPriorityStarved, counts.starved);
    stats.Set(StatPriorityMaxWait, counts.longestWait);
    stats.Add(StatPriorityDeferred, counts.deferred - entry.counted.deferred);
    stats.Add(StatLodSkipped, counts.skipped - entry.counted.skipped);
    entry.counted.deferred = counts.deferred;
    entry.counted.skipped = counts.skipped;
}

void NetServerHost::PublishTicks(Entry& entry, NetStatBlock& stats) noexcept {
    if (const NetRecentMinimum::Entry* margin =
            entry.ticks->SmallestMargin(session_.Endpoint().NowNs())) {
        stats.Set(StatClockMargin, margin->value);
    }

    const NetServerTickCounts counts = entry.ticks->Counts();
    stats.Add(StatInputMissed, counts.missed - entry.countedTicks.missed);
    stats.Add(StatInputGaps, counts.gaps - entry.countedTicks.gaps);
    stats.Add(StatInputLate, counts.late - entry.countedTicks.late);
    stats.Add(StatInputTooEarly, counts.tooEarly - entry.countedTicks.tooEarly);
    entry.countedTicks = counts;

    const NetInputGroupCounts& inputs = entry.ticks->Inputs().Group().Counts();
    stats.Add(StatInputRepeated, inputs.repeated - entry.countedInputs.repeated);
    stats.Add(StatInputNeutral, inputs.neutral - entry.countedInputs.neutral);
    stats.Add(StatInputLateEdges, inputs.movedEdges - entry.countedInputs.movedEdges);
    stats.Add(StatInputLostEdges, inputs.lostEdges - entry.countedInputs.lostEdges);
    if (inputs.rejected != entry.countedInputs.rejected) {
        ReportViolation(entry.link, {}, "sent an input that does not fit its type",
                        NetFrameKind::Input);
    }

    entry.countedInputs = inputs;
}

bool NetServerHost::WantsWholePacket(NetSessionPlayer& player) noexcept {
    const uint32 link = ReplicationLinkOf(player.Id());
    return link != 0 && replication_->Replication().WantsWholePacket(link);
}

NetFrameOutcome NetServerHost::OnMessage(NetSessionPlayer& player,
                                         Span<const uint8> message) noexcept {
    if (!message.IsEmpty() && message[0] == NetLevelReportMessageKind) {
        // World를 바꾸는 동안이면 엇갈린 것이다. 앞 World의 레벨은 이제 없다.
        const uint32 sender = ReplicationLinkOf(player.Id());
        return sender != 0 ? replication_->Replication().Levels().ReadReport(
                                 sender, message, &session_.Endpoint().Stats().Host())
                           : NetFrameOutcome::Accepted;
    }

    if (!message.IsEmpty() && message[0] == NetRpcMessageKind) {
        const uint32 sender = ReplicationLinkOf(player.Id());
        return sender != 0 && rpcs_
                   ? rpcs_->ReadMessage(sender, message, session_.Endpoint().NowNs(), tick_.value)
                   : NetFrameOutcome::Accepted;
    }

    NetStateRequest request;
    if (checksumInterval_ == 0 || !ReadStateRequest(message, request)) {
        return NetFrameOutcome::Rejected;
    }

    // World를 바꾸는 동안 엇갈린 것은 버린다. 그 World의 객체는 이제 없다.
    const uint32 link = ReplicationLinkOf(player.Id());
    if (link != 0 && request.worldEpoch == (session_.WorldNumber() & NetWorldEpochMask)) {
        session_.Endpoint().Stats().Host().Add(StatReplResyncRequests);
        replication_->Replication().Resend(link, request.object);
    }

    return NetFrameOutcome::Accepted;
}

void NetServerHost::OnMessageDelivered(NetSessionPlayer& player, uint32 sequence) noexcept {
    if (const uint32 link = ReplicationLinkOf(player.Id()); link != 0) {
        replication_->Replication().OnMessageDelivered(link, sequence);
    }
}

void NetServerHost::OnPacketFate(NetSessionPlayer& player, const NetPacketFate& fate) noexcept {
    if (const uint32 link = ReplicationLinkOf(player.Id()); link != 0) {
        replication_->Replication().OnPacketFate(link, fate);
        for (Entry& entry : players_) {
            if (entry.link == link) {
                entry.ticks->OnPacketFate(fate);
            }
        }
    }
}

void NetServerHost::HandleSocketFailure(ErrorCode error) noexcept {
    // 아무도 들어올 수 없는 서버를 살려 두지 않는다.
    Log::Error(LogNetGame, "The server socket failed: {Error}; the engine will exit",
               ErrorCodeName(error));
    listening_ = false;
    shared_.serverFailure = error;
    metrics_.Finish(MetricsState());
    shared_.diagnostics.Remove(session_.Endpoint());
    shared_.SetRole(config::NetworkRole::Standalone);
    shared_.engine->RequestExit();
}

Result<void> NetServerHost::ApproveJoin(NetSessionPlayer& player,
                                        StringBuilderBase& reason) noexcept {
    auto* gameplay = world_ != nullptr ? world_->GetSubsystem<GameplayWorldSubsystem>() : nullptr;
    if (gameplay == nullptr || gameplay->Director().IsNull() ||
        world_->State() != WorldState::Playing) {
        (void)reason.TryAppend("The server has no world to join right now");
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    JoinInfoText text;
    auto info = MakeJoinInfo(player, session_.Endpoint().MasksAddresses(), text);
    if (!info) {
        (void)reason.TryAppend("The join options are not allowed");
        return Result<void>::Failure(info.Error());
    }

    return world_->With<GameDirector>(gameplay->Director(), [&](GameDirector& director) noexcept {
        return director.ApproveJoin(info.Value(), reason);
    });
}

Result<void> NetServerHost::DescribeSchemaDiff(NetSessionPlayer& player,
                                               const NetSchemaList& theirs,
                                               NetSchemaDiff& diff) noexcept {
    // World를 열지 못한 동안은 표가 없다. 그래도 어느 타입인지는 안다.
    const NetSchemaTable* table = replication_ ? &replication_->Types().Table() : nullptr;
    TypeRegistry& types = shared_.engine->Types();
    if (auto compared = CompareSchemas(schema_, table, types, theirs, diff); !compared) {
        return compared;
    }

    StringBuilder<> text(NetAllocator());
    (void)net::DescribeSchemaDiff(diff, types, nullptr, nullptr, text);
    ForEachLine(text.View(), [&](StringView line) noexcept {
        Log::Info(LogNetGame, "The replicated types of player {Conn} differ: {Line}", player.Id(),
                  line);
    });
    return Result<void>::Success();
}

void NetServerHost::DescribeServer(NetServerStatus& status) noexcept {
    if (shared_.desc.handler != nullptr) {
        shared_.desc.handler->DescribeServer(status);
    }
}

void NetServerHost::OnPlayerReady(NetSessionPlayer& player) noexcept {
    // 시작은 처음 상태를 다 받은 뒤다(StartPlayers).
    auto entered = LoginPlayer(player);
    if (entered || player.Connection().State() != NetConnectionState::Open) {
        return;
    }

    // hook이 로그아웃시켰으면 실패가 아니라 게임의 결정이다.
    const bool refused = entered.Error() == ErrorCode::Cancelled;
    Log::Warning(LogNetGame, "Player {Player} could not enter the world: {Error}", player.Id(),
                 ErrorCodeName(entered.Error()));
    player.Connection().Close(refused ? NetCloseReason::Kicked : NetCloseReason::InternalError);
}

Result<void> NetServerHost::LoginPlayer(NetSessionPlayer& player) noexcept {
    if (!replication_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    JoinInfoText text;
    auto info = MakeJoinInfo(player, session_.Endpoint().MasksAddresses(), text);
    if (!info) {
        return Result<void>::Failure(info.Error());
    }

    ObjectRegistry& objects = shared_.engine->Objects();
    auto made = objects.NewObject<NetPlayer>(objects.OwnerAccess(), ObjectTypeIdOf<NetPlayer>());
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    // 로그인 hook이 접속자 목록에서 찾을 수 있게 먼저 넣는다.
    const ObjectHandle handle = made.Value().Handle();
    Entry entry;
    entry.player = Move(made.Value());
    entry.connectionId = player.Id();
    if (auto added = players_.TryPushBack(Move(entry)); !added) {
        return added;
    }

    auto ticks = UniquePtr<NetServerTicks>::TryMake(
        NetAllocator(), NetServerTicksDesc{.tickNs = TickNsOf(tickRate_),
                                           .windowMs = shared_.Replication().ticks.windowMs,
                                           .worldEpoch = static_cast<uint8>(session_.WorldNumber()),
                                           .firstPacket = player.Connection().NextPacketNumber()});
    if (!ticks) {
        RemoveEntry(handle);
        return Result<void>::Failure(ticks.Error());
    }

    players_.Last().ticks = Move(ticks.Value());

    // 로그인이 만드는 것의 소유 연결 번호가 먼저 있어야 한다.
    auto link = replication_->AddConnection(player.Connection().NextPacketNumber());
    if (!link) {
        RemoveEntry(handle);
        return Result<void>::Failure(link.Error());
    }

    players_.Last().link = link.Value();
    replication_->Replication().SetLogNumber(link.Value(), player.Id());
    replication_->Replication().SetFilterData(link.Value(), player.FilterData());
    if (auto added = views_->TryAddConnection(link.Value()); !added) {
        RemoveEntry(handle);
        return added;
    }

    if (auto added = rpcs_->AddConnection(link.Value(), session_.Endpoint().NowNs()); !added) {
        RemoveEntry(handle);
        return added;
    }

    auto ready = game_->WithPlayer<NetPlayer>(handle, [&](NetPlayer& value) noexcept {
        value.connectionId_ = player.Id();
        return value.SetJoinInfo(info.Value());
    });
    if (ready) {
        ready = game_->LoginPlayer(handle);
    }

    if (!ready) {
        RemoveEntry(handle);
        return ready;
    }

    // hook이 만든 것이 첫 송신부터 제 연결의 것이 되게 한다.
    for (Entry& known : players_) {
        if (known.player.Handle() == handle) {
            SyncPlayer(known);
            known.start.Begin(session_.Endpoint().NowNs(), session_.Endpoint().Watched(),
                              player.Connection().Stats().Total(StatPacketSentBytes));
        }
    }

    return ready;
}

void NetServerHost::RemoveEntry(ObjectHandle player) noexcept {
    for (usize index = 0; index < players_.Size(); ++index) {
        if (players_[index].player.Handle() == player) {
            if (players_[index].link != 0) {
                rpcs_->RemoveConnection(players_[index].link);
                views_->RemoveConnection(players_[index].link);
                replication_->RemoveConnection(players_[index].link);
            }

            auto removed = players_.TryRemoveAt(index);
            (void)removed;
            return;
        }
    }
}

void NetServerHost::ReportUnconfirmed(const Entry& entry, NetCloseReason reason) const noexcept {
    if (entry.link == 0 || !replication_ || !IsAbnormalClose(reason)) {
        return;
    }

    const NetRpcOutbox& sent = replication_->Replication().Rpcs();
    StringBuilder<> names(NetAllocator());
    (void)sent.DescribePending(entry.link, names);
    if (!names.View().IsEmpty()) {
        Log::Info(LogNetGame,
                  "Connection {Id} ended ({Reason}) before it confirmed these reliable RPCs, "
                  "{Bytes} bytes: {Rpcs}",
                  entry.connectionId, NetCloseReasonName(reason), sent.PendingBytes(entry.link),
                  names.View());
    }
}

void NetServerHost::OnPlayerLeft(NetSessionPlayer& player) noexcept {
    // Send 중에도 온다. 그때는 게임 객체를 파괴할 수 없으므로 표시만 한다.
    for (Entry& entry : players_) {
        if (entry.connectionId == player.Id()) {
            entry.left = true;
            ReportUnconfirmed(entry, player.Connection().CloseReason());
            auto marked = rocks::detail::WithEngineObject<NetPlayer>(
                shared_.engine->Objects(), entry.player.Handle(),
                [](NetPlayer& value) noexcept { value.connectionId_ = 0; });
            (void)marked;
        }
    }
}

void NetServerHost::RemoveLeftPlayers(GameInstance& game) noexcept {
    usize index = 0;
    while (index < players_.Size()) {
        if (!players_[index].left) {
            ++index;
            continue;
        }

        // Logout hook이 도는 동안에는 목록에 있다.
        const ObjectHandle player = players_[index].player.Handle();
        auto loggedOut = game.LogoutPlayer(player);
        (void)loggedOut;
        RemoveEntry(player);
    }
}

} // namespace rocks::net
