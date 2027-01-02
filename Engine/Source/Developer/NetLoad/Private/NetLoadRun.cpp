#include "NetLoadCalls.h"
#include "NetLoadField.h"
#include "NetLoadLevel.h"
#include "NetLoadServer.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogCategory.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <NetGame/NetGameStats.h>
#include <NetBots/NetBot.h>
#include <NetReplication/NetLevelRoster.h>
#include <NetReplication/NetReplicationStats.h>
#include <NetReplication/NetRpcStats.h>
#include <NetReplication/NetServerLevels.h>
#include <NetReplication/NetServerReplication.h>
#include <NetSession/NetSessionServer.h>
#include <NetSocket/NetSocketStats.h>
#include <Platform/Clock.h>

namespace rocks::net {
namespace {

constexpr LogCategory LogNetLoad{"NetLoad"};

constexpr uint64 LoadNsPerSecond = 1'000'000'000;
// 한 tick에 접속을 시작하는 봇의 수다.
constexpr uint32 LoadJoinsPerTick = 4;
// 봇이 모두 들어오기를 기다리는 시간이다.
constexpr uint32 LoadJoinSeconds = 60;
// Burst가 재기 시작한 뒤 일을 벌이는 때(초)다. 들어오는 것은 1초 걸린다. 레벨은 모두 들어온 뒤에
// 올리고, 만든 것을 없애기 앞에 내린다.
constexpr uint32 LoadBurstSpawnSeconds = 1;
constexpr uint32 LoadBurstJoinSeconds = 2;
constexpr double LoadBurstOpenSeconds = 3.5;
constexpr double LoadBurstCloseSeconds = 4.5;
constexpr uint32 LoadBurstDestroySeconds = 5;
// Busy와 Upstream의 접속자마다의 RPC다.
constexpr uint32 LoadRpcsPerSecond = 20;
// Busy의 망이다. 다른 장면은 정하지 않으면 잃지도 늦지도 않는다.
constexpr uint32 LoadBusyRoundTripMs = 80;
constexpr uint32 LoadBusyLossPercent = 2;
constexpr uint32 LoadMaxRoundTripMs = 2000;
constexpr uint32 LoadMaxLossPercent = 90;

// 장면 하나를 처음부터 끝까지 돌린다. 봇의 할당은 서버의 것과 섞이지 않게 따로 둔다.
class LoadRun {
public:
    LoadRun(const NetLoadDesc& desc, NetLoadReport& report) noexcept
        : desc_(desc), report_(report), field_(desc) {
    }

    Result<void> Run(ModuleLoader& modules) noexcept;

private:
    enum class LevelWork : uint8 {
        None,
        Open,
        Close
    };

    Result<void> TryJoin() noexcept;
    // measured는 재는 tick의 번호다. 재는 중이 아니면 0이다.
    Result<void> Step(uint32 measured = 0) noexcept;
    Result<void> StepBots() noexcept;
    Result<void> RunUntilAllPlay(uint32 wanted) noexcept;
    // 재는 tick의 일이다. 들어오는 봇은 재는 시간에 넣지 않고, 만들고 없애는 것은 넣는다.
    Result<void> JoinBurst(uint32 tick) noexcept;
    Result<void> ChangeBurst(uint32 tick) noexcept;
    Result<void> ChangeLevel(uint32 tick) noexcept;
    // 서버가 바꾼 레벨을 봇이 따라 바꿨다고 한다. 아직 말하지 못한 봇은 다음 tick에 잇는다.
    void ReportLevel() noexcept;
    // 서버가 내보낸 Burst의 레벨을 찾는다.
    bool FindBurstLevel() noexcept;
    // 레벨을 link만큼 아는 연결의 수다.
    uint32 CountLevelLinks(NetLevelLink link) noexcept;
    bool AreAllPlaying() const noexcept;
    void CallRpcs() noexcept;
    // 봇이 서버를 부르게 한다. 자기 Pawn을 아직 모르는 봇은 다음 tick에 시작한다.
    Result<void> CallServer() noexcept;
    // 봇의 복제 연결 번호다. 없으면 0이다.
    uint32 LinkOf(NetBot& bot) noexcept;
    void Record() noexcept;
    // 서버의 누적된 수다. 재기 앞에 빼고 뒤에 더해 그사이의 것만 남긴다.
    void AddCounts(bool isEnd) noexcept;
    void Finish() noexcept;
    uint32 CountObjects() noexcept;

    const NetLoadDesc& desc_;
    NetLoadReport& report_;
    SystemAllocator botMemory_;
    // server_가 가리킨다.
    NetLoadField field_;
    NetLoadServer server_;
    NetLoadLevel level_;
    // Upstream의 봇마다의 것이다. bots_가 가리킨다.
    Array<UniquePtr<NetLoadCalls>> botCalls_{botMemory_};
    // server_의 망을 쓴다.
    Array<UniquePtr<NetBot>> bots_{botMemory_};
    uint32 tick_ = 0;
    uint32 calls_ = 0;
    uint64 frameNs_ = 0;
    // 봇이 보고할 것과, 이미 보고한 봇의 수다.
    LevelWork levelWork_ = LevelWork::None;
    usize levelReports_ = 0;
    // 서버가 내보낸 레벨과, 그 가운데 Burst의 것이다.
    Array<NetLevelRosterItem> published_{botMemory_};
    const NetLevelRosterItem* burstLevel_ = nullptr;
};

Result<void> LoadRun::Run(ModuleLoader& modules) noexcept {
    if (auto started = server_.TryStart(modules, desc_, field_); !started) {
        return started;
    }

    if (auto filled = field_.TryFill(server_); !filled) {
        return filled;
    }

    const bool isBurst = desc_.scene == NetLoadScene::Burst;
    if (isBurst) {
        if (auto saved = level_.TrySave(server_, field_, desc_); !saved) {
            return saved;
        }
    }

    // Burst의 나머지 절반은 재는 동안 들어온다.
    if (auto joined = RunUntilAllPlay(isBurst ? desc_.connections / 2 : desc_.connections);
        !joined) {
        return joined;
    }

    for (uint32 tick = 0; tick < desc_.warmTicks; ++tick) {
        if (auto stepped = Step(); !stepped) {
            return stepped;
        }
    }

    for (const UniquePtr<NetLoadCalls>& calls : botCalls_) {
        if (!calls->IsOpen()) {
            Log::Error(LogNetLoad, "Some bots did not learn of their pawns before the measurement");
            return Result<void>::Failure(ErrorCode::DependencyFailed);
        }
    }

    if (auto reserved = report_.ticks.TryReserve(desc_.ticks); !reserved) {
        return reserved;
    }

    report_.totals.objectsAtStart = CountObjects();
    report_.totals.mostObjects = report_.totals.objectsAtStart;
    AddCounts(false);
    for (uint32 tick = 1; tick <= desc_.ticks; ++tick) {
        if (isBurst) {
            if (auto joined = JoinBurst(tick); !joined) {
                return joined;
            }
        }

        if (auto stepped = Step(tick); !stepped) {
            return stepped;
        }

        Record();
    }

    AddCounts(true);
    if (bots_.Size() != desc_.connections || !AreAllPlaying()) {
        Log::Error(LogNetLoad, "Some bots were still joining when the load ended");
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    Finish();
    return Result<void>::Success();
}

Result<void> LoadRun::TryJoin() noexcept {
    const ScopedNetAllocatorOverride scope(botMemory_);
    auto bot = UniquePtr<NetBot>::TryMake(botMemory_);
    if (!bot) {
        return Result<void>::Failure(bot.Error());
    }

    const uint32 number = static_cast<uint32>(bots_.Size()) + 1;
    StringBuilder<32> name(NetAllocator());
    if (auto written = name.TryAppendFormat("Bot {}", number); !written) {
        return written;
    }

    NetSessionServer& server = *server_.Host().ServerSession();
    NetSessionClientDesc session;
    session.endpoint.socket.memoryNetwork = &server_.Network();
    session.endpoint.stats.role = NetStatRole::Client;
    session.address = server.Endpoint().LocalAddress();
    session.serverPublicKey = server.Endpoint().PublicKey();
    session.request.schemaHash = server.SchemaHash();
    session.request.contentHash = server.ContentHash();
    session.request.playerName = name.View();
    session.request.platform = NetLocalPlatform();

    NetBotDesc desc;
    desc.seed = desc_.seed + number;
    const bool isGiven = desc_.roundTripMs != 0 || desc_.lossPercent != 0;
    const bool usesBusy = desc_.scene == NetLoadScene::Busy && !isGiven;
    const uint32 loss = usesBusy ? LoadBusyLossPercent : desc_.lossPercent;
    const uint32 roundTrip = usesBusy ? LoadBusyRoundTripMs : desc_.roundTripMs;
    desc.conditions.lossPercent = static_cast<float>(loss);
    desc.conditions.delayMs = static_cast<float>(roundTrip) * 0.5F;

    if (desc_.scene == NetLoadScene::Upstream) {
        auto calls = UniquePtr<NetLoadCalls>::TryMake(botMemory_);
        if (!calls) {
            return Result<void>::Failure(calls.Error());
        }

        desc.feed = calls.Value().Get();
        if (auto added = botCalls_.TryPushBack(Move(calls.Value())); !added) {
            return added;
        }
    }

    if (auto joined = bot.Value()->TryJoin(Move(session), desc); !joined) {
        return joined;
    }

    return bots_.TryPushBack(Move(bot.Value()));
}

Result<void> LoadRun::Step(uint32 measured) noexcept {
    ++tick_;
    const uint64 startNs = platform::MonotonicNanoseconds();
    if (desc_.scene == NetLoadScene::Burst) {
        if (auto changed = ChangeBurst(measured); !changed) {
            return changed;
        }
    }

    if (auto moved = field_.Move(server_, tick_); !moved) {
        return moved;
    }

    if (desc_.scene == NetLoadScene::Busy) {
        CallRpcs();
    }

    if (auto ran = server_.RunFrame(); !ran) {
        return ran;
    }

    frameNs_ = platform::MonotonicNanoseconds() - startNs;
    ReportLevel();
    if (desc_.scene == NetLoadScene::Upstream) {
        if (auto called = CallServer(); !called) {
            return called;
        }
    }

    if (auto stepped = StepBots(); !stepped) {
        return stepped;
    }

    server_.Network().Advance(LoadNsPerSecond / desc_.tickRate);
    return Result<void>::Success();
}

Result<void> LoadRun::StepBots() noexcept {
    const ScopedNetAllocatorOverride scope(botMemory_);
    for (usize index = 0; index < bots_.Size(); ++index) {
        if (auto stepped = bots_[index]->Step(NetTick(tick_)); !stepped) {
            Log::Error(LogNetLoad, "Bot {Bot} stopped: {Error}, close reason {Reason}", index + 1,
                       ErrorCodeName(stepped.Error()),
                       NetCloseReasonName(bots_[index]->EndReason()));
            return Result<void>::Failure(ErrorCode::DependencyFailed);
        }
    }

    return Result<void>::Success();
}

Result<void> LoadRun::RunUntilAllPlay(uint32 wanted) noexcept {
    for (uint32 tick = 0; tick < LoadJoinSeconds * desc_.tickRate; ++tick) {
        for (uint32 join = 0; join < LoadJoinsPerTick && bots_.Size() < wanted; ++join) {
            if (auto joined = TryJoin(); !joined) {
                return joined;
            }
        }

        if (auto stepped = Step(); !stepped) {
            return stepped;
        }

        if (bots_.Size() == wanted && AreAllPlaying()) {
            return Result<void>::Success();
        }
    }

    Log::Error(LogNetLoad, "The bots did not enter the game in {Seconds} s", LoadJoinSeconds);
    return Result<void>::Failure(ErrorCode::DependencyFailed);
}

bool LoadRun::AreAllPlaying() const noexcept {
    for (const UniquePtr<NetBot>& bot : bots_) {
        if (!bot->IsPlaying()) {
            return false;
        }
    }

    return true;
}

Result<void> LoadRun::ChangeLevel(uint32 tick) noexcept {
    if (desc_.burstLevelActors == 0) {
        return Result<void>::Success();
    }

    if (tick == static_cast<uint32>(LoadBurstOpenSeconds * desc_.tickRate)) {
        levelWork_ = LevelWork::Open;
        levelReports_ = 0;
        burstLevel_ = nullptr;
        return level_.TryOpen(server_);
    }

    if (tick == static_cast<uint32>(LoadBurstCloseSeconds * desc_.tickRate)) {
        report_.totals.levelsOpened = CountLevelLinks(NetLevelLink::Open);
        if (levelReports_ != bots_.Size()) {
            Log::Error(LogNetLoad, "Only {Bots} bots reported the level of the burst scene",
                       levelReports_);
            return Result<void>::Failure(ErrorCode::DependencyFailed);
        }

        levelWork_ = LevelWork::Close;
        levelReports_ = 0;
        return level_.Close(server_);
    }

    return Result<void>::Success();
}

void LoadRun::ReportLevel() noexcept {
    if (levelWork_ == LevelWork::None) {
        return;
    }

    const ScopedNetAllocatorOverride scope(botMemory_);
    if (levelWork_ == LevelWork::Open && !FindBurstLevel()) {
        return; // 서버가 아직 내보내지 않았다
    }

    while (levelReports_ < bots_.Size()) {
        NetBot& bot = *bots_[levelReports_];
        const bool isSent = levelWork_ == LevelWork::Open ? bot.TryReportLoaded(*burstLevel_)
                                                          : bot.TryReportUnloaded(level_.Key());
        if (!isSent) {
            return;
        }

        ++levelReports_;
    }
}

bool LoadRun::FindBurstLevel() noexcept {
    if (burstLevel_ != nullptr) {
        return true;
    }

    if (!server_.Host().ServerReplication()->Levels().TryListPublished(published_)) {
        return false;
    }

    for (const NetLevelRosterItem& level : published_) {
        burstLevel_ = level.key == level_.Key() ? &level : burstLevel_;
    }

    return burstLevel_ != nullptr;
}

uint32 LoadRun::CountLevelLinks(NetLevelLink link) noexcept {
    const NetServerLevels& levels = server_.Host().ServerReplication()->Levels();
    uint32 count = 0;
    server_.Host().ServerSession()->Endpoint().ForEachConnection(
        [&](NetConnection& connection) noexcept {
            const uint32 number = server_.Host().ReplicationLinkOf(connection.Id());
            count += number != 0 && levels.LinkOf(number, level_.Key()) == link ? 1 : 0;
        });
    return count;
}

Result<void> LoadRun::ChangeBurst(uint32 tick) noexcept {
    if (auto changed = ChangeLevel(tick); !changed) {
        return changed;
    }

    if (tick == LoadBurstSpawnSeconds * desc_.tickRate) {
        return field_.TrySpawnBurst(server_);
    }

    return tick == LoadBurstDestroySeconds * desc_.tickRate ? field_.DestroyBurst(server_)
                                                            : Result<void>::Success();
}

Result<void> LoadRun::JoinBurst(uint32 tick) noexcept {
    const uint32 begin = LoadBurstJoinSeconds * desc_.tickRate;
    if (tick < begin || tick >= begin + desc_.tickRate) {
        return Result<void>::Success();
    }

    // 나머지를 1초에 고르게 나눈다.
    const uint32 first = desc_.connections / 2;
    const uint64 step = tick - begin + 1;
    const uint64 wanted = first + (desc_.connections - first) * step / desc_.tickRate;
    while (bots_.Size() < wanted) {
        if (auto joined = TryJoin(); !joined) {
            return joined;
        }
    }

    return Result<void>::Success();
}

void LoadRun::CallRpcs() noexcept {
    World& world = server_.CurrentWorld();
    const Span<const ObjectHandle> pawns = server_.Pawns();
    for (uint32 player = 0; player < pawns.Size(); ++player) {
        // 접속자마다 차례를 어긋나게 해 한 tick에 몰리지 않는다. 접속자 하나에게는 신뢰와 비신뢰가
        // 번갈아 간다.
        const uint64 before = uint64{tick_ - 1 + player} * LoadRpcsPerSecond / desc_.tickRate;
        const uint64 after = uint64{tick_ + player} * LoadRpcsPerSecond / desc_.tickRate;
        for (uint64 call = before; call < after; ++call) {
            ++calls_;
            field_.CallPawn(world, pawns[player], calls_, call % 2 == 0);
        }
    }
}

uint32 LoadRun::LinkOf(NetBot& bot) noexcept {
    const NetAddress address = bot.LocalAddress();
    uint32 link = 0;
    server_.Host().ServerSession()->Endpoint().ForEachConnection(
        [&](NetConnection& connection) noexcept {
            if (connection.RemoteAddress() == address) {
                link = server_.Host().ReplicationLinkOf(connection.Id());
            }
        });
    return link;
}

Result<void> LoadRun::CallServer() noexcept {
    const ScopedNetAllocatorOverride scope(botMemory_);
    for (uint32 index = 0; index < botCalls_.Size(); ++index) {
        NetLoadCalls& calls = *botCalls_[index];
        if (!calls.IsOpen()) {
            // 시작하기 전에 부르면 서버가 위반으로 센다.
            const uint32 link = bots_[index]->IsPlaying() ? LinkOf(*bots_[index]) : 0;
            if (link == 0 || !calls.TryOpen(server_.Host(), link, server_.Pawns())) {
                continue;
            }
        }

        // CallRpcs와 같은 차례다.
        const uint64 before = uint64{tick_ - 1 + index} * LoadRpcsPerSecond / desc_.tickRate;
        const uint64 after = uint64{tick_ + index} * LoadRpcsPerSecond / desc_.tickRate;
        for (uint64 call = before; call < after; ++call) {
            if (auto called = calls.TryCall(static_cast<int32>(++calls_), call % 2 == 0); !called) {
                return called;
            }
        }
    }

    return Result<void>::Success();
}

uint32 LoadRun::CountObjects() noexcept {
    return server_.Host().ServerReplication()->ObjectCount();
}

void LoadRun::AddCounts(bool isEnd) noexcept {
    NetEndpoint& endpoint = server_.Host().ServerSession()->Endpoint();
    const NetStatBlock& host = endpoint.Stats().Host();
    NetLoadTotals& totals = report_.totals;
    const struct {
        uint64* total;
        uint64 now;
    } counts[] = {
        {&totals.sentBytes, endpoint.LaneTotal(StatSocketSentBytes)},
        {&totals.sentDatagrams, endpoint.LaneTotal(StatSocketSentDatagrams)},
        {&totals.rpcsEnqueued, host.Total(StatRpcEnqueued)},
        {&totals.rpcsConfirmed, host.Total(StatRpcConfirmed)},
        {&totals.rpcsUnreliableSent, host.Total(StatRpcUnreliableSent)},
        {&totals.rpcsReceived, host.Total(StatRpcReceived)},
        {&totals.rpcsExecuted, host.Total(StatRpcExecuted)},
        {&totals.fieldsQuantized, host.Total(StatReplQuantized)},
        {&totals.fieldsShared, host.Total(StatReplQuantizedShared)},
        {&totals.recordsSent, host.Total(StatReplRecordsSent)},
        {&totals.deltaPartial, host.Total(StatDeltaPartial)},
        {&totals.deltaWhole, host.Total(StatDeltaWhole)},
        {&totals.deltaUnitsSkipped, host.Total(StatDeltaUnitsSkipped)},
    };
    for (const auto& count : counts) {
        *count.total = isEnd ? count.now - *count.total : count.now;
    }
}

void LoadRun::Record() noexcept {
    NetEndpoint& endpoint = server_.Host().ServerSession()->Endpoint();
    // 자리는 미리 잡았다.
    const NetStageTimes& stages = endpoint.Stages().Last();
    (void)report_.ticks.TryPushBack({stages, frameNs_});
    NetLoadTotals& totals = report_.totals;
    totals.repairedRuns += stages.repaired;
    totals.mostWorkers = math::Max(totals.mostWorkers, stages.workers);
    uint32 starved = 0;
    endpoint.ForEachConnection([&](NetConnection& connection) noexcept {
        ++totals.connectionTicks;
        starved += static_cast<uint32>(connection.Stats().Value(StatPriorityStarved));
        const auto pending = static_cast<uint32>(connection.Stats().Value(StatPriorityPending));
        totals.mostPending = math::Max(totals.mostPending, pending);
    });
    totals.mostStarved = math::Max(totals.mostStarved, starved);
    totals.mostObjects = math::Max(totals.mostObjects, CountObjects());
}

void LoadRun::Finish() noexcept {
    NetLoadTotals& totals = report_.totals;
    double scope = 0.0;
    server_.Host().ServerSession()->Endpoint().ForEachConnection(
        [&](NetConnection& connection) noexcept {
            scope += connection.Stats().Value(StatInterestScopeSize);
            ++totals.connections;
        });
    totals.meanScope = totals.connections != 0 ? scope / totals.connections : 0.0;
    const NetServerReplication& replication = *server_.Host().ServerReplication();
    const NetReplicationMemory memory = replication.Memory();
    totals.totalBytes = NetAllocationStats().liveBytes;
    totals.deferredJudgements = server_.Host().ServerSession()->Endpoint().Stats().Host().Total(
        StatInterestInstantDeferred);
    totals.storeBytes = memory.storeBytes;
    totals.connectionBytes = memory.connectionBytes;
    totals.objectBytes = replication.ObjectBytes();
    totals.objectsAtEnd = CountObjects();
    if (levelWork_ == LevelWork::Close) {
        totals.levelsClosed = CountLevelLinks(NetLevelLink::None);
    }

    totals.mapSide = field_.Side();
    for (const UniquePtr<NetBot>& bot : bots_) {
        totals.plaintextHash =
            (totals.plaintextHash ^ bot->PlaintextHash()) * 0x0000'0100'0000'01b3;
        totals.droppedDatagrams += bot->DroppedDatagrams();
    }
}

bool IsValidLoad(const NetLoadDesc& desc) noexcept {
    const bool hasBurst =
        desc.scene != NetLoadScene::Burst || desc.ticks > LoadBurstDestroySeconds * desc.tickRate;
    const bool hasNetwork =
        desc.roundTripMs <= LoadMaxRoundTripMs && desc.lossPercent <= LoadMaxLossPercent;
    return NetLoadField::IsValid(desc) && desc.ticks != 0 && hasBurst && hasNetwork;
}

} // namespace

StringView NetLoadSceneName(NetLoadScene scene) noexcept {
    switch (scene) {
    case NetLoadScene::Steady:
        return "steady";
    case NetLoadScene::Burst:
        return "burst";
    case NetLoadScene::Busy:
        return "busy";
    case NetLoadScene::Crowd:
        return "crowd";
    case NetLoadScene::Mixed:
        return "mixed";
    case NetLoadScene::Upstream:
        return "upstream";
    }

    return "unknown";
}

Result<void> RunNetLoad(ModuleLoader& modules, const NetLoadDesc& desc,
                        NetLoadReport& report) noexcept {
    if (!IsValidLoad(desc)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    report.ticks.Clear();
    report.totals = {};
    // 엔진과 봇을 모두 갖고 있어 스택에 두지 않는다.
    SystemAllocator allocator;
    auto run = UniquePtr<LoadRun>::TryMake(allocator, desc, report);
    return run ? run.Value()->Run(modules) : Result<void>::Failure(run.Error());
}

} // namespace rocks::net
