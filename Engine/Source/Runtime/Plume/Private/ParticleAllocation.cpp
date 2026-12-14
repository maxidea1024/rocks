#include <Plume/ParticleAllocation.h>

namespace rocks {

namespace {

int32 NonNegative(int32 value) noexcept {
    return value < 0 ? 0 : value;
}

int32 LargerCount(int32 left, int32 right) noexcept {
    return left > right ? left : right;
}

int32 SmallerCount(int32 left, int32 right) noexcept {
    return left < right ? left : right;
}

} // namespace

ParticleAllocation ComputeParticleAllocation(ParticleAllocationMode mode, int32 preAllocationCount,
                                             int32 estimate, int32 required) noexcept {
    const int32 preAllocation = NonNegative(preAllocationCount);
    const int32 need = NonNegative(required);
    int32 allocation = 0;
    int32 capacity = PlumeMaxCpuParticlesPerEmitter;
    switch (mode) {
    case ParticleAllocationMode::AutomaticEstimate:
        allocation = LargerCount(NonNegative(estimate), need);
        break;
    case ParticleAllocationMode::ManualEstimate:
        allocation = LargerCount(preAllocation, need);
        break;
    case ParticleAllocationMode::FixedCount:
        allocation = preAllocation;
        capacity = SmallerCount(capacity, preAllocation);
        break;
    }

    ParticleAllocation plan;
    plan.allocation = SmallerCount(allocation, PlumeMaxCpuParticlesPerEmitter);
    // 미리 잡은 여유(추정·preAllocation)만 잘렸으면 버리는 입자는 없다.
    plan.dropped = need > capacity ? need - capacity : 0;
    plan.overLimit = need > PlumeMaxCpuParticlesPerEmitter;
    return plan;
}

} // namespace rocks
