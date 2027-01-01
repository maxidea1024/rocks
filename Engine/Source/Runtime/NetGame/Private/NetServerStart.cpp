#include "NetServerStart.h"

#include "NetGameLog.h"
#include "NetStartTime.h"
#include "NetWorldReplication.h"

#include <Core/Assert.h>
#include <NetBase/NetMemory.h>
#include <NetBase/NetTime.h>
#include <NetGame/NetGameStats.h>
#include <NetReplication/NetServerLevels.h>
#include <NetReplication/NetServerReplication.h>

namespace rocks::net {

void NetServerStart::Begin(uint64 nowNs, NetWatchedTime watched, uint64 sentBytes) noexcept {
    state_ = State::WaitingLevels;
    begunNs_ = KeepNonZero(nowNs);
    begunAt_ = watched;
    syncingNs_ = 0;
    sentBytes_ = sentBytes;
}

void NetServerStart::Advance(NetWorldReplication& replication, uint32 link, uint64 nowNs) noexcept {
    if (state_ != State::WaitingLevels) {
        return;
    }

    if (!replication.Replication().Interest().HasJudged(link)) {
        return; // 둘레에 무엇이 있는지 아직 모른다
    }

    // 번호를 보내지 않은 레벨의 객체에는 아직 셀 레코드가 없다. 보낸 번호의 도착은 기다리지 않는다.
    // 서버가 놓인 물건을 계속 없애면 보낼 것이 끊이지 않는다.
    const NetServerLevels& levels = replication.Replication().Levels();
    if (!levels.IsReady(link) || replication.IsRegisteringLevelOf(link) || levels.HasUnsent(link)) {
        return;
    }

    replication.Replication().BeginInitialSync(link);
    state_ = State::Syncing;
    syncingNs_ = KeepNonZero(nowNs);
}

bool NetServerStart::IsSynced(const NetWorldReplication& replication, uint32 link) const noexcept {
    return state_ == State::Syncing && replication.Replication().InitialSyncOf(link).remaining == 0;
}

bool NetServerStart::IsLate(NetWatchedTime watched, uint32 timeoutMs) const noexcept {
    return IsWaiting() && timeoutMs != 0 && watched.NsSince(begunAt_) >= NetMsToNs(timeoutMs);
}

void NetServerStart::Finish(const NetWorldReplication& replication, uint32 link, uint32 playerId,
                            uint64 nowNs, uint64 sentBytes, NetStatBlock& stats) noexcept {
    ROCKS_ASSERT(IsSynced(replication, link));
    const NetInitialSync sync = replication.Replication().InitialSyncOf(link);
    const double levelsMs = MsBetween(begunNs_, syncingNs_);
    const double syncMs = MsBetween(syncingNs_, nowNs);
    const uint64 bytes = sentBytes > sentBytes_ ? sentBytes - sentBytes_ : 0;
    state_ = State::Started;
    stats.Record(StatInitialSyncLevelsMs, levelsMs);
    stats.Record(StatInitialSyncMs, syncMs);
    stats.Record(StatInitialSyncBytes, static_cast<double>(bytes));
    stats.Record(StatInitialSyncObjects, sync.objects);
    stats.Add(StatInitialSyncBlocked, sync.blocked);
    Log::Info(LogNetGame,
              "Player {Player} starts {Total} ms after it entered: {Levels} ms until its levels "
              "were known, {Sync} ms until {Objects} objects had arrived, {Bytes} bytes sent",
              playerId, MsBetween(begunNs_, nowNs), levelsMs, syncMs, sync.objects, bytes);
    if (sync.blocked != 0) {
        Log::Warning(LogNetGame,
                     "Player {Player} starts without the state of {Count} objects that are too "
                     "large to send",
                     playerId, sync.blocked);
    }
}

Result<void> NetServerStart::DescribeWait(const NetWorldReplication& replication, uint32 link,
                                          StringBuilderBase& out) const noexcept {
    const NetServerReplication& server = replication.Replication();
    if (state_ == State::Syncing) {
        const NetInitialSync sync = server.InitialSyncOf(link);
        out.AppendFormat("{} of {} objects to arrive (", sync.remaining, sync.objects);
        if (auto written = server.DescribeInitialSync(link, out); !written) {
            return written;
        }

        out.Append(")");
        return out.Status();
    }

    if (!server.Levels().IsReady(link)) {
        out.Append("the client to report the levels it loaded");
    } else if (StringBuilder<> name(NetAllocator());
               replication.IsRegisteringLevelOf(link, &name)) {
        out.Append(name.View()).Append(" to be registered");
    } else {
        out.Append("the numbers of its levels to be sent");
    }

    return out.Status();
}

double NetServerStart::WaitedMs(uint64 nowNs) const noexcept {
    return MsBetween(begunNs_, nowNs);
}

} // namespace rocks::net
