#include "NetClientStart.h"

#include "NetGameLog.h"
#include "NetWorldReceiver.h"

#include <Gameplay/GameInstance.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <World/World.h>

namespace rocks::net {
namespace {

constexpr uint64 NsPerMs = 1'000'000;
constexpr uint32 MaxNamedObjects = 3;

double MsBetween(uint64 fromNs, uint64 toNs) noexcept {
    return fromNs != 0 && toNs > fromNs
               ? static_cast<double>(toNs - fromNs) / static_cast<double>(NsPerMs)
               : 0.0;
}

// 시각 0은 "아직"이다.
uint64 KeepNonZero(uint64 nowNs) noexcept {
    return nowNs != 0 ? nowNs : 1;
}

StringView TypeNameOf(const NetClientReplication& replication, NetObjectId id) noexcept {
    const NetStateRef ref = replication.StateOf(id);
    return ref.IsValid() ? replication.Store().Type(ref)->Schema().Name() : StringView("object");
}

} // namespace

void NetClientStart::Begin(uint64 nowNs) noexcept {
    begunNs_ = KeepNonZero(nowNs);
    reportedNs_ = begunNs_;
}

void NetClientStart::Allow(const NetPlayerStart& message, uint64 nowNs) noexcept {
    if (allowedNs_ == 0) {
        allowedNs_ = KeepNonZero(nowNs);
        needsPlayerState_ = message.hasPlayerState;
    }
}

NetStartResult NetClientStart::Update(GameInstance& game, World& world,
                                      const NetWorldReceiver& receiver, uint64 nowNs,
                                      uint32 timeoutMs) noexcept {
    if (HasStarted()) {
        // 서버가 PlayerController를 다시 만들었으면 새것과 잇는다. 아직 오지 않았으면 다음에 한다.
        const auto linked = game.LinkReceivedPlayer(world);
        NoteLinked(linked.IsOk(), nowNs);
        return !linked && linked.Error() == ErrorCode::NotFound ? NetStartResult::NoLocalPlayer
                                                                : NetStartResult::Running;
    }

    ReportWait(world, receiver, nowNs);
    if (allowedNs_ == 0) {
        return NetStartResult::Waiting;
    }

    if (!listed_) {
        waiting_.Clear();
        listed_ = receiver.Replication().ListWaitingForAsset(waiting_).IsOk();
    }

    DropFinishedAssets(receiver);
    const bool late = timeoutMs != 0 && nowNs >= allowedNs_ + timeoutMs * NsPerMs;
    const NetStartResult keepWaiting = late ? NetStartResult::TimedOut : NetStartResult::Waiting;
    if (IsBlocked(world, receiver)) {
        return keepWaiting;
    }

    if (!late && (!listed_ || !waiting_.IsEmpty())) {
        return NetStartResult::Waiting;
    }

    if (!waiting_.IsEmpty()) {
        StringBuilder<256> text(NetAllocator());
        (void)DescribeWait(world, receiver, text);
        Log::Warning(LogNetGame,
                     "Starting without everything the server created: still waiting for {What} "
                     "after {Ms} ms",
                     text.View(), timeoutMs);
        waiting_.Clear();
    }

    if (auto linked = game.LinkReceivedPlayer(world); !linked) {
        return linked.Error() == ErrorCode::NotFound ? NetStartResult::NoLocalPlayer : keepWaiting;
    }

    // 시작 자리 둘레의 셀은 이미 읽었다. Pawn이 그사이 움직였으면 그 둘레를 마저 읽고 보인다.
    world.RequestStreamingBlock(StreamingBlockScope::AllCells);
    startedNs_ = KeepNonZero(nowNs);
    ReportStart(nowNs);
    return NetStartResult::Started;
}

bool NetClientStart::IsBlocked(World& world, const NetWorldReceiver& receiver) const noexcept {
    const auto* gameplay = world.GetSubsystem<GameplayWorldSubsystem>();
    const ObjectHandle controller =
        gameplay != nullptr ? gameplay->ReceivedPlayerController() : ObjectHandle{};
    return allowedNs_ == 0 || world.State() != WorldState::Playing || controller.IsNull() ||
           (needsPlayerState_ && receiver.IsPlayerStateMissing(controller));
}

void NetClientStart::DropFinishedAssets(const NetWorldReceiver& receiver) noexcept {
    for (usize index = waiting_.Size(); index-- > 0;) {
        if (!receiver.Replication().IsWaitingForAsset(waiting_[index])) {
            (void)waiting_.TryRemoveAt(index);
        }
    }
}

Result<void> NetClientStart::DescribeWait(World& world, const NetWorldReceiver& receiver,
                                          StringBuilderBase& out) const noexcept {
    if (HasStarted()) {
        return Result<void>::Success();
    }

    bool any = false;
    const auto add = [&](StringView what) noexcept {
        out.Append(any ? "; " : "");
        out.Append(what);
        any = true;
    };
    const auto* gameplay = world.GetSubsystem<GameplayWorldSubsystem>();
    const ObjectHandle controller =
        gameplay != nullptr ? gameplay->ReceivedPlayerController() : ObjectHandle{};
    if (gameplay == nullptr || gameplay->GameStateHandle().IsNull()) {
        add("the game state");
    } else if (world.State() != WorldState::Playing) {
        add("the game to begin");
    }

    if (controller.IsNull()) {
        add("the player controller");
    } else if ((allowedNs_ == 0 || needsPlayerState_) &&
               receiver.IsPlayerStateMissing(controller)) {
        add("the player state");
    }

    // 서버가 시작해도 된다고 한 뒤에는 셀을 기다리지 않는다.
    if (allowedNs_ == 0 && !world.IsLoadSettled()) {
        add("");
        (void)world.DescribeUnsettledLoads(out);
    }

    if (allowedNs_ == 0) {
        add("the server to start this player");
    }

    if (!waiting_.IsEmpty()) {
        add("");
        out.AppendFormat("{} whose assets are loading (", waiting_.Size());
        for (usize index = 0; index < waiting_.Size() && index < MaxNamedObjects; ++index) {
            out.Append(index != 0 ? ", " : "");
            out.Append(TypeNameOf(receiver.Replication(), waiting_[index]));
        }

        out.Append(waiting_.Size() > MaxNamedObjects ? ", ...)" : ")");
    }

    return out.Status();
}

void NetClientStart::ReportWait(World& world, const NetWorldReceiver& receiver,
                                uint64 nowNs) noexcept {
    if (begunNs_ == 0 || nowNs < reportedNs_ + ReportIntervalNs) {
        return;
    }

    reportedNs_ = nowNs;
    StringBuilder<256> text(NetAllocator());
    (void)DescribeWait(world, receiver, text);
    Log::Info(LogNetGame,
              "Has not started for {Seconds} s since the world was opened; waits for "
              "{What}",
              MsBetween(begunNs_, nowNs) / 1000.0, text.View());
}

void NetClientStart::NoteLinked(bool linked, uint64 nowNs) noexcept {
    if (linked) {
        lostNs_ = 0;
    } else if (lostNs_ == 0) {
        lostNs_ = KeepNonZero(nowNs);
        reportedNs_ = lostNs_;
    } else if (nowNs >= reportedNs_ + ReportIntervalNs) {
        reportedNs_ = nowNs;
        Log::Warning(LogNetGame,
                     "The player controller has been gone for {Seconds} s; this player can do "
                     "nothing until the server creates another",
                     MsBetween(lostNs_, nowNs) / 1000.0);
    }
}

void NetClientStart::ReportStart(uint64 nowNs) const noexcept {
    Log::Info(LogNetGame,
              "The player started {Total} ms after the world was opened: {Sync} ms until the "
              "server let it start, {Wait} ms for what was still missing",
              MsBetween(begunNs_, nowNs), MsBetween(begunNs_, allowedNs_),
              MsBetween(allowedNs_, nowNs));
}

} // namespace rocks::net
