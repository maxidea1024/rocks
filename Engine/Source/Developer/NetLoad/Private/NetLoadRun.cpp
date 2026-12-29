#include "NetLoadField.h"
#include "NetLoadServer.h"

#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogCategory.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <NetGame/NetGameStats.h>
#include <NetLoad/NetLoadBot.h>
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
// Burst가 재는 동안 일을 벌이는 tick이다.
constexpr uint32 LoadBurstSpawnTick = 60;
constexpr uint32 LoadBurstJoinTick = 120;
constexpr uint32 LoadBurstDestroyTick = 300;
// Busy의 접속자마다의 RPC다.
constexpr uint32 LoadRpcsPerSecond = 20;

// 장면 하나를 처음부터 끝까지 돌린다. 봇의 할당은 서버의 것과 섞이지 않게 따로 둔다.
class LoadRun {
public:
    LoadRun(const NetLoadDesc& desc, NetLoadReport& report) noexcept
        : desc_(desc), report_(report), field_(desc) {
    }

    Result<void> Run(ModuleLoader& modules) noexcept;

private:
    Result<void> TryJoin() noexcept;
    Result<void> Step() noexcept;
    Result<void> StepBots() noexcept;
    Result<void> RunUntilAllPlay(uint32 wanted) noexcept;
    Result<void> RunBurst(uint32 tick) noexcept;
    void CallRpcs() noexcept;
    void Record(uint64 frameNs) noexcept;
    Result<void> Summarize() noexcept;

    const NetStatBlock& LaneStats() noexcept {
        return server_.Host().ServerSession()->Endpoint().LaneStats();
    }

    const NetLoadDesc& desc_;
    NetLoadReport& report_;
    SystemAllocator botMemory_;
    NetLoadServer server_;
    // server_의 망을 쓴다.
    Array<UniquePtr<NetLoadBot>> bots_{botMemory_};
    NetLoadField field_;
    uint32 tick_ = 0;
    uint32 calls_ = 0;
    uint64 frameNs_ = 0;
};

Result<void> LoadRun::Run(ModuleLoader& modules) noexcept {
    if (auto started = server_.TryStart(modules, desc_); !started) {
        return started;
    }

    if (auto filled = field_.TryFill(server_); !filled) {
        return filled;
    }

    // Burst의 나머지 절반은 재는 동안 들어온다.
    const bool isBurst = desc_.scene == NetLoadScene::Burst;
    if (auto joined = RunUntilAllPlay(isBurst ? desc_.connections / 2 : desc_.connections);
        !joined) {
        return joined;
    }

    for (uint32 tick = 0; tick < desc_.warmTicks; ++tick) {
        if (auto stepped = Step(); !stepped) {
            return stepped;
        }
    }

    const uint64 bytes = LaneStats().Total(StatSocketSentBytes);
    const uint64 datagrams = LaneStats().Total(StatSocketSentDatagrams);
    if (auto reserved = report_.ticks.TryReserve(desc_.ticks); !reserved) {
        return reserved;
    }

    for (uint32 tick = 0; tick < desc_.ticks; ++tick) {
        if (isBurst) {
            if (auto done = RunBurst(tick); !done) {
                return done;
            }
        }

        if (auto stepped = Step(); !stepped) {
            return stepped;
        }

        Record(frameNs_);
    }

    report_.sentBytes = LaneStats().Total(StatSocketSentBytes) - bytes;
    report_.sentDatagrams = LaneStats().Total(StatSocketSentDatagrams) - datagrams;
    return Summarize();
}

Result<void> LoadRun::TryJoin() noexcept {
    const ScopedNetAllocatorOverride scope(botMemory_);
    auto bot = UniquePtr<NetLoadBot>::TryMake(botMemory_);
    if (!bot) {
        return Result<void>::Failure(bot.Error());
    }

    NetLoadBotDesc desc;
    desc.network = &server_.Network();
    desc.server = server_.Host().ServerSession();
    desc.number = static_cast<uint32>(bots_.Size()) + 1;
    desc.seed = desc_.seed;
    if (desc_.scene == NetLoadScene::Busy) {
        desc.conditions.lossPercent = 2.0F;
        desc.conditions.delayMs = 40.0F;
    }

    if (auto joined = bot.Value()->TryJoin(desc); !joined) {
        return joined;
    }

    return bots_.TryPushBack(Move(bot.Value()));
}

Result<void> LoadRun::Step() noexcept {
    ++tick_;
    if (auto moved = field_.Move(server_, tick_); !moved) {
        return moved;
    }

    if (desc_.scene == NetLoadScene::Busy) {
        CallRpcs();
    }

    const uint64 startNs = platform::MonotonicNanoseconds();
    if (auto ran = server_.RunFrame(); !ran) {
        return ran;
    }

    frameNs_ = platform::MonotonicNanoseconds() - startNs;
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

        bool areAllPlaying = bots_.Size() == wanted;
        for (const UniquePtr<NetLoadBot>& bot : bots_) {
            areAllPlaying = areAllPlaying && bot->IsPlaying();
        }

        if (areAllPlaying) {
            return Result<void>::Success();
        }
    }

    Log::Error(LogNetLoad, "The bots did not enter the game in {Seconds} s", LoadJoinSeconds);
    return Result<void>::Failure(ErrorCode::DependencyFailed);
}

Result<void> LoadRun::RunBurst(uint32 tick) noexcept {
    if (tick == LoadBurstSpawnTick) {
        return field_.TrySpawnBurst(server_);
    }

    if (tick == LoadBurstDestroyTick) {
        return field_.DestroyBurst(server_);
    }

    if (tick < LoadBurstJoinTick || tick >= LoadBurstJoinTick + desc_.tickRate) {
        return Result<void>::Success();
    }

    // 나머지를 1초에 고르게 나눈다.
    const uint32 first = desc_.connections / 2;
    const uint64 step = tick - LoadBurstJoinTick + 1;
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
    const uint32 players = server_.Host().PlayerCount();
    for (uint32 player = 0; player < players; ++player) {
        // 접속자마다 다른 tick에 부른다. 부를 차례를 초당 20번이 되게 센다.
        const uint64 before = uint64{tick_ - 1 + player} * LoadRpcsPerSecond / desc_.tickRate;
        const uint64 after = uint64{tick_ + player} * LoadRpcsPerSecond / desc_.tickRate;
        if (after != before) {
            ++calls_;
            field_.CallPawn(world, server_.PawnOf(player), calls_, after % 2 == 0);
        }
    }
}

void LoadRun::Record(uint64 frameNs) noexcept {
    NetEndpoint& endpoint = server_.Host().ServerSession()->Endpoint();
    NetLoadTick tick;
    tick.network = endpoint.Stages().Last();
    tick.frameNs = frameNs;
    // 자리는 미리 잡았다.
    (void)report_.ticks.TryPushBack(tick);
    uint32 starved = 0;
    endpoint.ForEachConnection([&](NetConnection& connection) noexcept {
        starved += static_cast<uint32>(connection.Stats().Value(StatPriorityStarved));
        const auto pending = static_cast<uint32>(connection.Stats().Value(StatPriorityPending));
        report_.mostPending = pending > report_.mostPending ? pending : report_.mostPending;
    });
    report_.mostStarved = starved > report_.mostStarved ? starved : report_.mostStarved;
}

Result<void> LoadRun::Summarize() noexcept {
    NetEndpoint& endpoint = server_.Host().ServerSession()->Endpoint();
    double scope = 0.0;
    endpoint.ForEachConnection([&](NetConnection& connection) noexcept {
        scope += connection.Stats().Value(StatInterestScopeSize);
        ++report_.connections;
    });
    report_.meanScope = report_.connections != 0 ? scope / report_.connections : 0.0;
    report_.totalBytes = NetAllocationStats().liveBytes;
    const NetReplicationMemory memory = server_.Host().ServerReplication()->Memory();
    report_.storeBytes = memory.storeBytes;
    report_.connectionBytes = memory.connectionBytes;
    for (const UniquePtr<NetLoadBot>& bot : bots_) {
        report_.plaintextHash =
            (report_.plaintextHash ^ bot->PlaintextHash()) * 0x0000'0100'0000'01b3;
    }

    return Result<void>::Success();
}

bool IsValidLoad(const NetLoadDesc& desc) noexcept {
    const bool hasBurst = desc.scene != NetLoadScene::Burst || desc.ticks > LoadBurstDestroyTick;
    return desc.connections != 0 && desc.neighbors != 0 && desc.ticks != 0 &&
           desc.movers <= desc.actors && desc.crowdMovers <= desc.crowdActors &&
           desc.tickRate >= 10 && desc.tickRate <= 240 && hasBurst;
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
    }

    return "unknown";
}

Result<void> RunNetLoad(ModuleLoader& modules, const NetLoadDesc& desc,
                        NetLoadReport& report) noexcept {
    if (!IsValidLoad(desc)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    report = {};
    // 엔진과 봇을 모두 갖고 있어 스택에 두지 않는다.
    SystemAllocator allocator;
    auto run = UniquePtr<LoadRun>::TryMake(allocator, desc, report);
    return run ? run.Value()->Run(modules) : Result<void>::Failure(run.Error());
}

NetLoadSpread SpreadOf(Span<double> values) noexcept {
    NetLoadSpread spread;
    if (values.IsEmpty()) {
        return spread;
    }

    algo::Sort(values);
    double sum = 0.0;
    for (const double value : values) {
        sum += value;
    }

    const usize count = values.Size();
    spread.mean = sum / static_cast<double>(count);
    spread.median = values[count / 2];
    // 값의 99%가 이 이하다.
    spread.p99 = values[(count * 99 + 99) / 100 - 1];
    spread.most = values[count - 1];
    return spread;
}

} // namespace rocks::net
