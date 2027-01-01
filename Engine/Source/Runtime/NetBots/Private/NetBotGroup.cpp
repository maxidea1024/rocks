#include "NetBotGroup.h"

#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::net {
namespace {

// 실제 클라이언트는 tick마다 입력을 보낸다. 재는 데는 이만큼이면 된다.
constexpr uint32 ProbeMs = 100;

void AddReceived(const NetBotReceived& received, NetBotCrowdStatus& status) noexcept {
    status.receivedBytes += received.bytes;
    status.stateFrames += received.stateFrames;
    status.rpcFrames += received.rpcFrames;
    status.stateGapMs.Merge(received.stateGapMs);
    status.probes += received.probes;
    status.lostProbes += received.lostProbes;
}

} // namespace

NetBotGroup::NetBotGroup(const NetBotGroupDesc& desc) noexcept : desc_(desc) {
}

NetBotGroup::~NetBotGroup() noexcept = default;

Result<void> NetBotGroup::TryInitialize() noexcept {
    const NetBotCrowdDesc& crowd = *desc_.crowd;
    const uint64 gapNs = 1'000'000'000 / crowd.joinRate;
    joinGapNs_ = gapNs * desc_.stride;
    nextJoinNs_ = desc_.startNs + gapNs * desc_.first;
    const uint32 count = (crowd.count - desc_.first + desc_.stride - 1) / desc_.stride;
    if (auto reserved = slots_.TryReserve(count); !reserved) {
        return reserved;
    }

    for (uint32 index = 0; index < count; ++index) {
        Slot slot;
        slot.dueNs = desc_.startNs;
        (void)slots_.TryPushBack(Move(slot)); // 자리는 앞에서 잡았다
    }

    return Result<void>::Success();
}

void NetBotGroup::FollowLevels(const SharedPtr<const NetLevelRoster>& roster) noexcept {
    if (!roster || !roster->isComplete) {
        return;
    }

    roster_ = roster;
    for (Slot& slot : slots_) {
        if (slot.bot) {
            slot.bot->FollowLevels(roster);
        }
    }
}

void NetBotGroup::Leave() noexcept {
    if (isLeaving_) {
        return;
    }

    isLeaving_ = true;
    for (Slot& slot : slots_) {
        if (slot.bot) {
            slot.bot->Leave();
        } else if (slot.stage == Stage::Waiting) {
            slot.stage = Stage::Left;
            slot.isReturning = false;
        }
    }
}

void NetBotGroup::Step(const NetBotTurn& turn, uint64 nowNs) noexcept {
    // 차례를 세는 것은 봇의 수다. 건너뛴 tick에서는 모두가 차례를 잃었다.
    uint64 turns = 0;
    for (usize index = turn.phase; index < slots_.Size(); index += NetBotPhases) {
        turns += slots_[index].bot ? 1 : 0;
    }

    uint64 skipped = 0;
    if (turn.skippedTicks != 0) {
        for (const Slot& slot : slots_) {
            skipped += slot.bot ? turn.skippedTicks : 0;
        }
    }

    totals_.steps += turns + skipped;
    totals_.lateSteps += skipped + (turn.isLate ? turns : 0);
    totals_.stalledSteps += turn.lateNs > NetBotStallNs ? turns + skipped : 0;
    if (turns + skipped != 0) {
        const double lateMs = static_cast<double>(turn.lateNs) * 1e-6;
        totals_.longestLateMs = lateMs > totals_.longestLateMs ? lateMs : totals_.longestLateMs;
    }

    for (usize index = turn.phase; index < slots_.Size(); index += NetBotPhases) {
        if (slots_[index].bot) {
            StepSlot(slots_[index], NetTick(turn.tick), nowNs);
        }
    }

    JoinDue(nowNs);
}

void NetBotGroup::JoinDue(uint64 nowNs) noexcept {
    if (isLeaving_ || nowNs < nextJoinNs_) {
        return;
    }

    // 스레드가 멈춘 동안 밀린 자리는 버린다. 마지막 자리 하나와 한 차례 안의 것은 둔다. 조금 늦게
    // 깬 것으로 자리를 버리면 정한 속도보다 느려지고, 차례보다 촘촘한 속도도 지키지 못한다. 간격의
    // 배수만큼 옮겨야 스레드끼리 어긋난 것이 남는다.
    const uint64 lagNs = nowNs - nextJoinNs_;
    const uint64 turnNs = 1'000'000'000 / desc_.crowd->tickRate / NetBotPhases;
    const uint64 keptNs = turnNs > joinGapNs_ ? turnNs : joinGapNs_;
    if (lagNs > keptNs) {
        nextJoinNs_ += (lagNs - keptNs + joinGapNs_ - 1) / joinGapNs_ * joinGapNs_;
    }

    // 붙일 봇이 없어도 자리는 지나간다. 모아 두면 뒤에 스레드마다 하나씩 한꺼번에 붙는다.
    for (; nextJoinNs_ <= nowNs; nextJoinNs_ += joinGapNs_) {
        JoinOldest(nowNs);
    }
}

void NetBotGroup::JoinOldest(uint64 nowNs) noexcept {
    usize oldest = slots_.Size();
    for (usize index = 0; index < slots_.Size(); ++index) {
        const Slot& slot = slots_[index];
        if (slot.stage == Stage::Waiting && slot.dueNs <= nowNs &&
            (oldest == slots_.Size() || slot.dueNs < slots_[oldest].dueNs)) {
            oldest = index;
        }
    }

    if (oldest == slots_.Size()) {
        return;
    }

    Slot& slot = slots_[oldest];
    if (slot.isReturning) {
        ++slot.returns;
        slot.returnEndNs = slot.returnEndNs == 0 ? nowNs + ReturnLimitNs : slot.returnEndNs;
    }

    slot.joinNs = nowNs;
    if (auto joined = TryJoin(oldest); joined) {
        slot.stage = Stage::Joining;
    } else {
        FailWith(slot, joined.Error());
    }
}

Result<void> NetBotGroup::TryJoin(usize index) noexcept {
    const NetBotCrowdDesc& crowd = *desc_.crowd;
    const uint32 number = desc_.first + static_cast<uint32>(index) * desc_.stride;
    Slot& slot = slots_[index];
    StringBuilder<NetMaxPlayerNameBytes + 1> name(NetAllocator());
    if (auto named = name.TryAppendFormat("{}{}", crowd.namePrefix.View(), number + 1); !named) {
        return named;
    }

    NetSessionClientDesc session;
    session.endpoint.socket = crowd.socket;
    session.endpoint.connection = crowd.connection;
    session.endpoint.stats.role = NetStatRole::Client;
    session.endpoint.maxConnections = 1;
    session.address = target_.address;
    session.serverPublicKey = target_.publicKey;
    session.request.buildId = crowd.buildId.View();
    session.request.playerName = name.View();
    session.request.schemaHash = target_.schemaHash;
    session.request.contentHash = target_.contentHash;
    session.request.platform = NetLocalPlatform();
    if (!crowd.tokens.IsEmpty()) {
        session.request.token = crowd.tokens[number].View();
    }

    session.secret = target_.secret;
    auto made = UniquePtr<NetBot>::TryMake(NetAllocator());
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    const uint64 seed = SeedOf(crowd, number, slot.attempts++);
    if (auto joined = made.Value()->TryJoin(Move(session), {.seed = seed,
                                                            .conditions = crowd.conditions,
                                                            .levels = crowd.levels,
                                                            .probeMs = ProbeMs});
        !joined) {
        return joined;
    }

    slot.bot = Move(made.Value());
    slot.bot->FollowLevels(roster_);
    return Result<void>::Success();
}

void NetBotGroup::StepSlot(Slot& slot, NetTick tick, uint64 nowNs) noexcept {
    if (auto stepped = slot.bot->Step(tick); !stepped && stepped.Error() != ErrorCode::Destroyed) {
        FailWith(slot, stepped.Error());
        return;
    }

    if (slot.bot->State() == NetSessionClientState::Closed) {
        Finish(slot, slot.bot->EndReason(), nowNs);
        return;
    }

    if (!slot.bot->IsPlaying()) {
        // 붙은 채로 시작하지 못하는 봇이다. 새 월드의 명단이 오지 않으면 그렇다.
        if (slot.isReturning && !isLeaving_ && nowNs - slot.joinNs >= ReturnLimitNs) {
            Fail(slot, NetCloseReason::StartTimeout);
        }

        return;
    }

    if (slot.stage != Stage::Playing) {
        slot.stage = Stage::Playing;
        slot.isReturning = false;
        slot.returnEndNs = 0;
        slot.returns = 0;
        slot.sampleNs = nowNs + SampleNs;
        slot.countedNs = nowNs;
        slot.hasPlayed = true;
    }

    totals_.playingNs += nowNs - slot.countedNs;
    slot.countedNs = nowNs;
    if (nowNs >= slot.sampleNs) {
        slot.sampleNs = nowNs + SampleNs;
        // 표본이 없으면 어림한 처음 값이라 적지 않는다.
        const NetConnection* const connection = slot.bot->Connection();
        if (connection != nullptr && connection->Rtt().HasSample()) {
            totals_.rttMs.Record(static_cast<double>(connection->Rtt().SmoothedNs()) * 1e-6);
        }
    }
}

void NetBotGroup::Finish(Slot& slot, NetCloseReason reason, uint64 nowNs) noexcept {
    Release(slot);
    if (isLeaving_) {
        slot.stage = Stage::Left;
        slot.isReturning = false;
        return;
    }

    if (reason == NetCloseReason::Travel) {
        ++totals_.travels;
        slot.isReturning = true;
        slot.returnEndNs = 0;
        slot.returns = 0;
    } else {
        // 월드를 아직 열지 않은 서버는 거절하고, 멈춘 서버는 답하지 않는다.
        const bool isNotReady =
            slot.stage == Stage::Joining &&
            (reason == NetCloseReason::Rejected || reason == NetCloseReason::Timeout);
        const bool triesAgain =
            desc_.crowd->keepsTrying || (slot.isReturning && !IsOutOfReturns(slot, nowNs));
        if (!isNotReady || !triesAgain) {
            Fail(slot, reason);
            return;
        }

        ++totals_.retries;
    }

    slot.stage = Stage::Waiting;
    slot.dueNs = nowNs + RetryNs;
}

void NetBotGroup::Fail(Slot& slot, NetCloseReason reason) noexcept {
    Release(slot);
    ++totals_.reasons[static_cast<uint32>(reason)];
    slot.stage = Stage::Failed;
    slot.isReturning = false;
}

void NetBotGroup::FailWith(Slot& slot, ErrorCode error) noexcept {
    Release(slot);
    if (isLeaving_) {
        slot.stage = Stage::Left;
        slot.isReturning = false;
        return;
    }

    ++totals_.errors;
    totals_.lastError = error;
    slot.stage = Stage::Failed;
    slot.isReturning = false;
}

void NetBotGroup::Release(Slot& slot) noexcept {
    if (slot.bot) {
        AddReceived(slot.bot->Received(), totals_);
        slot.bot.Reset();
    }
}

NetBotCrowdStatus NetBotGroup::Status() const noexcept {
    NetBotCrowdStatus status = totals_;
    for (const Slot& slot : slots_) {
        status.waiting += slot.stage == Stage::Waiting ? 1 : 0;
        status.joining += slot.stage == Stage::Joining ? 1 : 0;
        status.playing += slot.stage == Stage::Playing ? 1 : 0;
        status.left += slot.stage == Stage::Left ? 1 : 0;
        status.failed += slot.stage == Stage::Failed ? 1 : 0;
        status.returning += slot.isReturning ? 1 : 0;
        status.neverPlayed += slot.hasPlayed ? 0 : 1;
        if (slot.bot) {
            status.waitingForLevels += slot.bot->IsWaitingForLevels() ? 1 : 0;
            AddReceived(slot.bot->Received(), status);
            status.loadedLevels += slot.bot->LoadedLevels();
            status.skippedLevels += slot.bot->SkippedLevels();
        }
    }

    return status;
}

} // namespace rocks::net
