#include "PlantGrowthNodes.h"

#include <PlantGraphTools/Growth/PlantGrowing.h>
#include <PlantGraphTools/Seeds/PlantSeeding.h>

// Grower와 그 설정 노드의 계산이다(Docs/Design/Foliage 16.7절).
namespace rocks::plant {

namespace {

// 아무것도 잇지 않은 Grower의 식물이다. 원점의 씨앗 하나다.
Result<void> StartPlantAtOrigin(PlantSkeleton& skeleton, const CancelToken& cancel) noexcept {
    PlantSeeds seeds(skeleton.points.GetAllocator());
    PlantSeedPoint seed;
    seed.radius = PlantPointScatterSettings().seedRadius.min;
    if (auto added = seeds.points.TryPushBack(seed); !added) {
        return added;
    }

    return PlantSeedStems(PlantSeedSettings(), seeds, skeleton, cancel);
}

// 키우기의 오류를 뼈대가 어긴 규칙으로 바꾼다. 설정과 뼈대는 이미 검사했으므로 InvalidArgument는
// 값이 유한하지 않게 된 것이다.
PlantSkeletonFault FaultOfGrowing(ErrorCode error) noexcept {
    switch (error) {
    case ErrorCode::CapacityExceeded:
        return PlantSkeletonFault::TooLarge;
    case ErrorCode::InvalidArgument:
        return PlantSkeletonFault::BadValue;
    default:
        return PlantSkeletonFault::None;
    }
}

} // namespace

Result<void> ApplyPlantLayer(const PlantGrowthSettings& from, PlantGrowerSettings& to) noexcept {
    return to.growth.TryCopyFrom(from);
}

Result<void> ApplyPlantLayer(const PlantPhyllotaxyNodeSettings& from,
                             PlantGrowerSettings& to) noexcept {
    to.isBranchPhyllotaxySame = false;
    to.isLeafPhyllotaxySame = false;
    if (from.isOnTrunk) {
        to.trunkPhyllotaxy = from.settings;
    }

    if (from.isOnBranches) {
        to.branchPhyllotaxy = from.settings;
    }

    if (from.isOnLeaves) {
        to.leafPhyllotaxy = from.settings;
    }

    return Result<void>::Success();
}

Result<void> ApplyPlantLayer(const PlantBifurcationNodeSettings& from,
                             PlantGrowerSettings& to) noexcept {
    if (from.isOnTrunk) {
        to.trunkBifurcation = from.settings;
    }

    if (from.isOnBranches) {
        to.branchBifurcation = from.settings;
    }

    return Result<void>::Success();
}

Result<void> ApplyPlantLayer(const PlantAuxinNodeSettings& from, PlantGrowerSettings& to) noexcept {
    to.isBranchAuxinSame = false;
    if (from.isOnTrunk) {
        to.trunkAuxin = from.settings;
    }

    if (from.isOnBranches) {
        to.branchAuxin = from.settings;
    }

    return Result<void>::Success();
}

Result<void> ApplyPlantLayer(const PlantPhototropismNodeSettings& from,
                             PlantGrowerSettings& to) noexcept {
    to.isBranchPhototropismSame = false;
    if (from.isOnTrunk) {
        to.trunkPhototropism = from.settings;
    }

    if (from.isOnBranches) {
        to.branchPhototropism = from.settings;
    }

    return Result<void>::Success();
}

Result<void> ApplyPlantLayer(const PlantDirectionalNodeSettings& from,
                             PlantGrowerSettings& to) noexcept {
    to.isBranchDirectionalSame = false;
    if (from.isOnTrunk) {
        to.trunkDirectional = from.settings;
    }

    if (from.isOnBranches) {
        to.branchDirectional = from.settings;
    }

    return Result<void>::Success();
}

Result<void> ApplyPlantLayer(const PlantGrowthGravitySettings& from,
                             PlantGrowerSettings& to) noexcept {
    to.gravity = from;
    return Result<void>::Success();
}

Result<void> ApplyPlantLayer(const PlantFoliageSettings& from, PlantGrowerSettings& to) noexcept {
    to.foliage = from;
    return Result<void>::Success();
}

Result<void> ApplyPlantLayer(const PlantAgeSenescenceSettings& from,
                             PlantGrowerSettings& to) noexcept {
    to.ageSenescence = from;
    return Result<void>::Success();
}

Result<void> ApplyPlantLayer(const PlantLightSenescenceSettings& from,
                             PlantGrowerSettings& to) noexcept {
    to.lightSenescence = from;
    return Result<void>::Success();
}

Result<PlantValue> RunPlantGrower(const PlantGrowerSettings& settings,
                                  PlantNodeCall& call) noexcept {
    using Grown = Result<PlantValue>;
    PlantGrowerSettings applied(call.allocator);
    if (auto copied = applied.TryCopyFrom(settings); !copied) {
        return Grown::Failure(copied.Error());
    }

    PlantSkeleton skeleton(call.allocator);
    auto started = Result<void>::Success();
    bool isGiven = false;
    for (const PlantNodeInput& input : call.inputs) {
        if (started && input.value.Is(PlantPinType::Skeleton)) {
            isGiven = true;
            started = skeleton.CopyFrom(input.value.Skeleton());
        } else if (started) {
            started = input.value.Layer().ApplyTo(applied);
        }
    }

    if (started && !isGiven) {
        started = StartPlantAtOrigin(skeleton, call.cancel);
    }

    if (!started) {
        return Grown::Failure(started.Error());
    }

    if (!skeleton.HasGrowth()) {
        return Grown::Failure(ErrorCode::NotReady);
    }

    PlantGrowthInputs inputs;
    inputs.scheduler = call.scheduler;
    if (auto grown = GrowPlants(applied, inputs, skeleton, call.cancel); !grown) {
        call.fault = FaultOfGrowing(grown.Error());
        return Grown::Failure(grown.Error());
    }

    return PlantValue::FromSkeleton(call.allocator, Move(skeleton), call.fault);
}

} // namespace rocks::plant
