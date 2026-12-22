#include "PlumeAllocator.h"

#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Plume/PlumeSimSeeds.h>
#include <Plume/PlumeSimulationHost.h>

namespace rocks {

PlumeSimulationHost::PlumeSimulationHost(const PlumeSimulationHostSettings& settings) noexcept
    : settings_(settings), random_(settings.seed, PlumeHostRandomStream),
      batches_(detail::PlumeAllocator()) {
}

PlumeSimulationHost::~PlumeSimulationHost() noexcept = default;

Result<PlumeSystemBatch*>
PlumeSimulationHost::AddSystem(const PlumeSystemSimSettings& settings) noexcept {
    using BatchResult = Result<PlumeSystemBatch*>;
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
    (void)batches_.TryPushBack(Move(created.Value())); // 위에서 자리를 잡았다
    return BatchResult::Success(batch);
}

Result<void> PlumeSimulationHost::RemoveSystem(PlumeSystemBatch* batch) noexcept {
    for (usize index = 0; index < batches_.Size(); ++index) {
        if (batches_[index].Get() == batch && batch != nullptr) {
            // 묶음 Tick·알림이 도는 중에는 묶음을 없애지 않는다(8.17.6절).
            if (ticking_ || batch->dispatching_) {
                return Result<void>::Failure(ErrorCode::WrongContext);
            }

            return batches_.TryRemoveAt(index);
        }
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

Result<void> PlumeSimulationHost::Tick(float deltaTime) noexcept {
    if (!math::IsFinite(deltaTime) || deltaTime < 0.0f) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 호스트 Tick 안이거나 묶음이 알림을 돌리는 중(호스트 Tick 밖 Activate·Deactivate의 알림)이면
    // 아무것도 바꾸지 않는다(8.17.6절).
    if (ticking_) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    for (const UniquePtr<PlumeSystemBatch>& batch : batches_) {
        if (batch->dispatching_) {
            return Result<void>::Failure(ErrorCode::WrongContext);
        }
    }

    time_ += deltaTime;
    realTime_ += deltaTime;
    PlumeBatchTickArgs args;
    args.worldDeltaTime = deltaTime;
    args.deltaTime = deltaTime;
    args.time = time_;
    args.realTime = realTime_;
    args.qualityLevel = settings_.qualityLevel;
    args.vmOptions = settings_.vmOptions;
    args.scheduler = settings_.scheduler;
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
