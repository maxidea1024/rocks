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
    (void)batches_.TryPushBack(Move(created.Value())); // 위에서 자리를 잡았다
    return BatchResult::Success(batch);
}

Result<void> PlumeSimulationHost::RemoveSystem(PlumeSystemBatch* batch) noexcept {
    for (usize index = 0; index < batches_.Size(); ++index) {
        if (batches_[index].Get() == batch && batch != nullptr) {
            return batches_.TryRemoveAt(index);
        }
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

Result<void> PlumeSimulationHost::Tick(float deltaTime) noexcept {
    if (!math::IsFinite(deltaTime) || deltaTime < 0.0f) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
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
    for (UniquePtr<PlumeSystemBatch>& batch : batches_) {
        if (auto ticked = batch->Tick(args); !ticked) {
            return ticked;
        }
    }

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
