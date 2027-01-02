#include "PlumeAllocator.h"
#include "PlumeTickMath.h"

#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Plume/PlumeSimSeeds.h>
#include <Plume/PlumeSimulationHost.h>
#include <Plume/PlumeTickTime.h>

namespace rocks {

PlumeSimulationHost::PlumeSimulationHost(const PlumeSimulationHostSettings& settings) noexcept
    : settings_(settings), random_(settings.seed, PlumeHostRandomStream),
      deferredCalls_(detail::PlumeAllocator()), batches_(detail::PlumeAllocator()),
      soloBatches_(detail::PlumeAllocator()), frameGroups_(detail::PlumeAllocator()) {
}

PlumeSimulationHost::~PlumeSimulationHost() noexcept = default;

PlumePortDeferredCalls& PlumeSimulationHost::DeferredCalls() noexcept {
    return deferredCalls_;
}

Result<PlumeSystemBatch*>
PlumeSimulationHost::AddSystem(const PlumeSystemSimSettings& settings) noexcept {
    using BatchResult = Result<PlumeSystemBatch*>;
    // 호스트 묶음은 호스트 보관함을 쓴다(다른 곳에 넣는 길을 막는다 — 9.15.5절).
    if (settings.deferredCalls != nullptr) {
        return BatchResult::Failure(ErrorCode::InvalidArgument);
    }

    if (auto reserved = batches_.TryReserve(batches_.Size() + 1); !reserved) {
        return BatchResult::Failure(reserved.Error());
    }

    auto created = PlumeSystemBatch::Create(settings);
    if (!created) {
        return BatchResult::Failure(created.Error());
    }

    PlumeSystemBatch* batch = created.Value().Get();
    batch->hostRandom_ = &random_;
    batch->host_ = this;
    // 열린 프레임의 무리 tick 안(완료 처리기)에서 더한 묶음은 다음 프레임부터 돈다(8.22.2절).
    batch->skipFrame_ = frameOpen_ && ticking_;
    (void)batches_.TryPushBack(Move(created.Value())); // 위에서 자리를 잡았다
    return BatchResult::Success(batch);
}

Result<void> PlumeSimulationHost::RemoveSystem(PlumeSystemBatch* batch) noexcept {
    for (usize index = 0; index < batches_.Size(); ++index) {
        if (batches_[index].Get() != batch || batch == nullptr) {
            continue;
        }

        // 묶음 Tick·알림·전진이 도는 중에는 묶음을 없애지 않는다(8.17.6절, 8.20.3절 — solo 묶음은
        // home의 이미터 스크립트를 빌려 쓰므로 같이 본다).
        if (ticking_ || batch->dispatching_ || batch->advancing_ > 0) {
            return Result<void>::Failure(ErrorCode::WrongContext);
        }

        for (const UniquePtr<PlumeSystemBatch>& solo : soloBatches_) {
            if (solo->home_ == batch && (solo->dispatching_ || solo->advancing_ > 0)) {
                return Result<void>::Failure(ErrorCode::WrongContext);
            }
        }

        // solo 묶음을 home보다 먼저 없앤다.
        for (usize soloIndex = 0; soloIndex < soloBatches_.Size();) {
            if (soloBatches_[soloIndex]->home_ == batch) {
                (void)soloBatches_.TryRemoveAtSwap(soloIndex);
                continue;
            }

            ++soloIndex;
        }

        return batches_.TryRemoveAt(index);
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

PlumeBatchTickArgs PlumeSimulationHost::MakeTickArgs(float deltaTime, float time,
                                                     float realTime) const noexcept {
    PlumeBatchTickArgs args;
    args.worldDeltaTime = deltaTime;
    args.deltaTime = deltaTime;
    args.time = time;
    args.realTime = realTime;
    args.qualityLevel = settings_.qualityLevel;
    args.vmOptions = settings_.vmOptions;
    args.scheduler = settings_.scheduler;
    args.lwcTileRecache = settings_.lwcTileRecache;
    args.lwcMaxTilesBeforeReset = settings_.lwcMaxTilesBeforeReset;
    args.boundsDynamicSnap = settings_.boundsDynamicSnap;
    args.boundsDynamicExpand = settings_.boundsDynamicExpand;
    args.boundsFixedExpand = settings_.boundsFixedExpand;
    args.limitDeltaTime = settings_.limitDeltaTime;
    args.maxDeltaTimePerTick = settings_.maxDeltaTimePerTick;
    args.maxTickSubsteps = settings_.maxTickSubsteps;
    args.skipTickDeltaTime = settings_.skipTickDeltaTime;
    return args;
}

bool PlumeSimulationHost::Owns(const PlumeSystemInstance& instance) const noexcept {
    const PlumeSystemBatch* batch = instance.batch_;
    const PlumeSystemBatch* home = batch->home_ != nullptr ? batch->home_ : batch;
    return home->host_ == this;
}

bool PlumeSimulationHost::Busy() const noexcept {
    if (ticking_) {
        return true;
    }

    for (const UniquePtr<PlumeSystemBatch>& batch : batches_) {
        if (batch->dispatching_) {
            return true;
        }
    }

    for (const UniquePtr<PlumeSystemBatch>& solo : soloBatches_) {
        if (solo->dispatching_) {
            return true;
        }
    }

    return false;
}

void PlumeSimulationHost::ReapSolos() noexcept {
    if (advanceDepth_ > 0 || Busy()) {
        return;
    }

    for (usize index = 0; index < soloBatches_.Size();) {
        if (soloBatches_[index]->instances_.IsEmpty()) {
            (void)soloBatches_.TryRemoveAtSwap(index);
            continue;
        }

        ++index;
    }
}

Result<PlumeSystemBatch*> PlumeSimulationHost::MakeSolo(PlumeSystemBatch& home) noexcept {
    using BatchResult = Result<PlumeSystemBatch*>;
    if (auto reserved = soloBatches_.TryReserve(soloBatches_.Size() + 1); !reserved) {
        return BatchResult::Failure(reserved.Error());
    }

    auto created = PlumeSystemBatch::CreateSolo(home);
    if (!created) {
        return BatchResult::Failure(created.Error());
    }

    PlumeSystemBatch* solo = created.Value().Get();
    (void)soloBatches_.TryPushBack(Move(created.Value())); // 위에서 자리를 잡았다
    return BatchResult::Success(solo);
}

void PlumeSimulationHost::DiscardSolo(PlumeSystemBatch* solo) noexcept {
    if (!solo->instances_.IsEmpty() || solo->dispatching_ || solo->advancing_ > 0) {
        return;
    }

    for (usize index = 0; index < soloBatches_.Size(); ++index) {
        if (soloBatches_[index].Get() == solo) {
            (void)soloBatches_.TryRemoveAtSwap(index);
            return;
        }
    }
}

Result<void> PlumeSimulationHost::SetSolo(PlumeSystemInstance& instance, bool solo) noexcept {
    if (!Owns(instance) || Busy() || instance.removed_) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    ReapSolos();
    if (instance.IsSolo() == solo) {
        return Result<void>::Success();
    }

    PlumeSystemBatch* current = instance.batch_;
    if (solo) {
        // 꺼진 묶음 인스턴스를 켜진 solo 묶음으로 옮기면 다시 돌게 된다(꺼진 묶음은 활성을 거절).
        if (current->disabled_) {
            return Result<void>::Failure(ErrorCode::WrongContext);
        }

        auto made = MakeSolo(*current);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (auto moved = made.Value()->TransferInstance(instance); !moved) {
            DiscardSolo(made.Value());
            return moved;
        }

        instance.forcedSolo_ = true;
        return Result<void>::Success();
    }

    if (auto moved = current->home_->TransferInstance(instance); !moved) {
        return moved;
    }

    instance.forcedSolo_ = false;
    DiscardSolo(current);
    // 꺼진 home으로 돌아와 Disabled가 됐으면 그 알림을 돌린다.
    instance.batch_->DispatchNotifications();
    return Result<void>::Success();
}

Result<void> PlumeSimulationHost::ManualTick(PlumeSystemInstance& instance,
                                             float deltaTime) noexcept {
    // UE ManualTick: 인자 → Disabled(성공) → solo 차례다(8.20.3절).
    if (!math::IsFinite(deltaTime) || deltaTime < 0.0f) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!Owns(instance) || Busy() || instance.removed_) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    ReapSolos();
    if (instance.actual_ == PlumeExecutionState::Disabled) {
        return Result<void>::Success();
    }

    if (!instance.IsSolo()) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    const PlumeBatchTickArgs args = MakeTickArgs(deltaTime, time_, realTime_);
    if (!PlumeBatchTickArgsValid(args)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    PlumeSystemBatch& batch = *instance.batch_;
    ++advanceDepth_;
    ++batch.advancing_;
    batch.TickInternal(args);
    --batch.advancing_;
    --advanceDepth_;
    batch.DestroyRemovedInstances();
    return Result<void>::Success();
}

Result<bool> PlumeSimulationHost::MultiTick(PlumeSystemInstance& instance, int32 ticks,
                                            float deltaPerTick, float maxSimTime) noexcept {
    using BoolResult = Result<bool>;
    if (!math::IsFinite(deltaPerTick) || !math::IsFinite(maxSimTime)) {
        return BoolResult::Failure(ErrorCode::InvalidArgument);
    }

    if (!Owns(instance) || Busy() || instance.removed_) {
        return BoolResult::Failure(ErrorCode::WrongContext);
    }

    ReapSolos();
    if (instance.actual_ == PlumeExecutionState::Disabled) {
        return BoolResult::Success(false);
    }

    if (!instance.IsSolo()) {
        return BoolResult::Failure(ErrorCode::WrongContext);
    }

    if (deltaPerTick <= 0.0f || ticks <= 0) {
        return BoolResult::Success(false);
    }

    // 엔진 dt = ticks × dt(float)가 넘치면 시간 값이 무한이 되므로 거절한다.
    PlumeBatchTickArgs args = MakeTickArgs(deltaPerTick, time_, realTime_);
    args.worldDeltaTime = static_cast<float>(ticks) * deltaPerTick;
    if (!PlumeBatchTickArgsValid(args)) {
        return BoolResult::Failure(ErrorCode::InvalidArgument);
    }

    PlumeSystemBatch& batch = *instance.batch_;
    ++advanceDepth_;
    ++batch.advancing_;
    const bool stopped =
        batch.MultiTickInternal(args, ticks, deltaPerTick, maxSimTime, settings_.timeSource);
    --batch.advancing_;
    --advanceDepth_;
    batch.DestroyRemovedInstances();
    return BoolResult::Success(stopped);
}

Result<void> PlumeSimulationHost::AdvanceSimulation(PlumeSystemInstance& instance, int32 ticks,
                                                    float deltaTime) noexcept {
    if (!math::IsFinite(deltaTime) || deltaTime < 0.0f) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!Owns(instance) || Busy() || instance.removed_) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    ReapSolos();
    // 꺼진 원래 묶음으로 돌아와 Disabled가 된 알림을 돌린다(돌아온 뒤 instance는 없을 수 있다).
    PlumeSystemBatch* origin = instance.batch_;
    Result<void> advanced = AdvanceInternal(instance, ticks, deltaTime, nullptr, false);
    origin->DispatchNotifications();
    return advanced;
}

Result<void> PlumeSimulationHost::AdvanceSimulationByTime(PlumeSystemInstance& instance, float time,
                                                          float deltaTime) noexcept {
    if (!math::IsFinite(time) || !math::IsFinite(deltaTime)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 문맥 검사는 dt 판정보다 먼저다(작은 dt라도 처리기 안이면 WrongContext).
    if (!Owns(instance) || Busy() || instance.removed_) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    // UE AdvanceSimulationByTime: dt > SMALL_NUMBER일 때만 FloorToInt(time / dt)번이다.
    if (!(deltaTime > PlumeMinAdvanceDeltaTime)) {
        return Result<void>::Success();
    }

    const int32 ticks = plume_tick::FloorToIntSaturate(time / deltaTime);
    return AdvanceSimulation(instance, ticks, deltaTime);
}

Result<void> PlumeSimulationHost::AdvanceInternal(PlumeSystemInstance& instance, int32 ticks,
                                                  float deltaTime, PlumeSystemBatch* prepared,
                                                  bool warmup) noexcept {
    // UE AdvanceSimulation(8.20.3절): ticks > 0 ∧ 일시정지 아님, 완료면 끝, 잠깐 solo로 ManualTick
    // × ticks(도중 완료돼도 계속), 원래대로. prepared는 이 함수가 맡는다(쓰지 않으면 없앤다).
    const auto discardPrepared = [this, prepared]() noexcept {
        if (prepared != nullptr) {
            DiscardSolo(prepared);
        }
    };

    if (ticks <= 0 || instance.IsPaused() || instance.IsComplete()) {
        discardPrepared();
        return Result<void>::Success();
    }

    const PlumeBatchTickArgs args = MakeTickArgs(deltaTime, time_, realTime_);
    if (!PlumeBatchTickArgsValid(args)) {
        discardPrepared();
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    PlumeSystemBatch* origin = instance.batch_;
    PlumeSystemBatch* solo = nullptr;
    if (!instance.IsSolo()) {
        solo = prepared;
        if (solo == nullptr) {
            auto made = MakeSolo(*origin);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            solo = made.Value();
        }

        if (auto moved = solo->TransferInstance(instance); !moved) {
            DiscardSolo(solo);
            return moved;
        }
    } else {
        discardPrepared();
    }

    // 처리기가 인스턴스를 지워도 전진 끝까지 남게 붙잡는다. 원래 묶음도 쥔다(RemoveSystem 거절).
    PlumeSystemBatch& ticking = *instance.batch_;
    ++instance.pinned_;
    ++advanceDepth_;
    ++origin->advancing_;
    if (solo != nullptr) {
        ++solo->advancing_;
    }

    // warmup tick에는 채널 쓰기·생성을 하지 않는다(포트 문맥 warmingUp — 12-GameplayIntegration/
    // 12.15-Pu11c1ChannelPorts.ko.md 12.15.8절, PUD599).
    instance.warmingUp_ += warmup ? 1 : 0;
    for (int32 index = 0; index < ticks && !instance.removed_; ++index) {
        ticking.TickInternal(args);
    }

    instance.warmingUp_ -= warmup ? 1 : 0;

    if (solo != nullptr) {
        --solo->advancing_;
    }

    --origin->advancing_;
    --advanceDepth_;
    --instance.pinned_;
    if (instance.removed_) {
        // 남은 step과 복귀를 건너뛰고 없앤다(다른 붙잡기가 남았으면 그 주인이 없앤다).
        ticking.DestroyRemovedInstances();
        if (solo != nullptr) {
            DiscardSolo(solo);
        }

        return Result<void>::Success();
    }

    if (warmup) {
        instance.age_ = 0.0f;
        instance.tickCount_ = 0;
    }

    if (solo == nullptr) {
        return Result<void>::Success();
    }

    // 옮기기가 실패하면 인스턴스는 solo 묶음에 남는다(조용한 대체 아님 — 그 오류).
    if (auto moved = origin->TransferInstance(instance); !moved) {
        return moved;
    }

    DiscardSolo(solo);
    return Result<void>::Success();
}

Result<void> PlumeSimulationHost::Tick(float deltaTime) noexcept {
    if (!math::IsFinite(deltaTime) || deltaTime < 0.0f) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 호스트 Tick 안이거나 묶음(solo 포함)이 알림을 돌리는 중(호스트 Tick 밖 Activate·Deactivate의
    // 알림)이면 아무것도 바꾸지 않는다(8.17.6절, 8.20.3절). 열린 프레임은 무리 tick만 돈다.
    if (Busy() || frameOpen_) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    const PlumeBatchTickArgs args =
        MakeTickArgs(deltaTime, time_ + deltaTime, realTime_ + deltaTime);
    // 호스트 설정 값이 조건을 어기면 어느 묶음도 돌기 전에 거절한다(시간도 그대로).
    if (!PlumeBatchTickArgsValid(args)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ReapSolos();
    time_ = args.time;
    realTime_ = args.realTime;
    // 알림 처리기가 AddSystem을 부르면 batches_가 다시 잡힐 수 있으므로 시작 때 수만큼 번호로
    // 돈다(새 묶음은 다음 Tick부터 돈다 — 8.17.6절).
    ticking_ = true;
    const usize count = batches_.Size();
    for (usize index = 0; index < count; ++index) {
        tickingBatch_ = batches_[index].Get();
        if (auto ticked = batches_[index]->Tick(args); !ticked) {
            ticking_ = false;
            tickingBatch_ = nullptr;
            return ticked;
        }
    }

    ticking_ = false;
    tickingBatch_ = nullptr;
    return Result<void>::Success();
}

Result<void> PlumeSimulationHost::BeginFrame(float deltaTime) noexcept {
    if (!math::IsFinite(deltaTime) || deltaTime < 0.0f) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (Busy() || frameOpen_) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    // Tick의 앞부분과 같다(시간을 한 번 정해 프레임 동안 쥔다 — 8.22.2절).
    const PlumeBatchTickArgs args =
        MakeTickArgs(deltaTime, time_ + deltaTime, realTime_ + deltaTime);
    if (!PlumeBatchTickArgsValid(args)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ReapSolos();
    time_ = args.time;
    realTime_ = args.realTime;
    frameArgs_ = args;
    frameGroups_.Clear();
    frameOpen_ = true;
    return Result<void>::Success();
}

Result<void> PlumeSimulationHost::TickGroup(uint32 group) noexcept {
    if (!frameOpen_ || Busy()) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    for (const uint32 done : frameGroups_) {
        if (done == group) {
            return Result<void>::Failure(ErrorCode::WrongContext);
        }
    }

    if (auto pushed = frameGroups_.TryPushBack(group); !pushed) {
        return pushed;
    }

    // Tick과 같이 시작 때 수만큼 번호로 돈다(처리기의 AddSystem이 batches_를 다시 잡아도 된다 —
    // 그 묶음은 skipFrame_ 표시로 이번 프레임 어느 무리에서도 돌지 않는다).
    ticking_ = true;
    const usize count = batches_.Size();
    for (usize index = 0; index < count; ++index) {
        PlumeSystemBatch& batch = *batches_[index];
        if (batch.tickGroup_ != group || batch.skipFrame_) {
            continue;
        }

        tickingBatch_ = &batch;
        if (auto ticked = batch.Tick(frameArgs_); !ticked) {
            ticking_ = false;
            tickingBatch_ = nullptr;
            return ticked;
        }
    }

    ticking_ = false;
    tickingBatch_ = nullptr;
    return Result<void>::Success();
}

Result<void> PlumeSimulationHost::EndFrame() noexcept {
    if (!frameOpen_ || Busy()) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    frameOpen_ = false;
    for (const UniquePtr<PlumeSystemBatch>& batch : batches_) {
        batch->skipFrame_ = false;
    }

    return Result<void>::Success();
}

Result<void> PlumeSimulationHost::RunPortFrameEnd() noexcept {
    // 프레임 끝 일은 그 프레임의 모든 step 뒤다(전진의 step 사이에는 하지 않는다 — 9.22.4절).
    if (advanceDepth_ > 0 || Busy()) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    for (const UniquePtr<PlumeSystemBatch>& batch : batches_) {
        batch->RunPortFrameEnd();
    }

    // solo 배열은 지울 때 자리를 바꾸므로 만든 차례와 다를 수 있다(결과는 차례와 무관하다).
    for (const UniquePtr<PlumeSystemBatch>& batch : soloBatches_) {
        batch->RunPortFrameEnd();
    }

    return Result<void>::Success();
}

bool PlumeSimulationHost::IsFrameOpen() const noexcept {
    return frameOpen_;
}

Result<void> PlumeSimulationHost::MoveInstance(PlumeSystemInstance& instance,
                                               PlumeSystemBatch& target) noexcept {
    PlumeSystemBatch& source = *instance.batch_;
    // 인자 검사(InvalidArgument)가 먼저다: 이 호스트의 두 home 묶음, 같은 컴파일 결과, 같은
    // 이미터 스크립트 유무(이미터가 대상 스크립트를 가리키게 바꾼다).
    if (!Owns(instance) || target.host_ != this || target.home_ != nullptr || instance.IsSolo() ||
        target.compiled_ != source.compiled_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < source.emitterScripts_.Size(); ++index) {
        if ((source.EmitterScripts(index) == nullptr) !=
            (target.EmitterScripts(index) == nullptr)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // 포트 데이터·결합은 인스턴스가 가지고 옮겨 가므로 포트 실행 객체 테이블도 같아야 한다
    // (09-DataPorts/09.10-Pu8dPortRuntime.ko.md 9.10.3절).
    for (usize index = 0; index < source.ports_.Size(); ++index) {
        if (source.ports_[index] != target.ports_[index]) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (Busy() || instance.removed_) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (&source == &target) {
        return Result<void>::Success();
    }

    // 꺼진 묶음의 인스턴스를 켜진 묶음으로 옮기면 다시 돌게 된다(SetSolo와 같은 규칙).
    if (source.disabled_) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (auto moved = target.TransferInstance(instance); !moved) {
        return moved;
    }

    target.RebindEmitterScripts(instance);
    // 꺼진 묶음으로 와 Disabled가 됐으면 그 알림을 돌린다.
    target.DispatchNotifications();
    return Result<void>::Success();
}

float PlumeSimulationHost::Time() const noexcept {
    return time_;
}

float PlumeSimulationHost::RealTime() const noexcept {
    return realTime_;
}

usize PlumeSimulationHost::SystemCount() const noexcept {
    return batches_.Size();
}

PlumeSystemBatch* PlumeSimulationHost::System(usize index) const noexcept {
    return batches_[index].Get();
}

} // namespace rocks
