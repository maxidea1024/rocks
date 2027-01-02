// Mesh Builder 노드(Docs/Design/Foliage 17장).
#include "PlantMeshBuilderNode.h"

#include <Core/Move.h>
#include <PlantGraphTools/Body/PlantBodyBuilding.h>

namespace rocks::plant {

Result<PlantValue> RunMeshBuilder(const PlantMeshBuilderSettings& settings,
                                  PlantNodeCall& call) noexcept {
    PlantMeshBuilderSettings applied(call.allocator);
    auto done = applied.TryCopyFrom(settings);
    const PlantSkeleton* skeleton = nullptr;
    for (const PlantNodeInput& input : call.inputs) {
        if (input.value.Is(PlantPinType::Skeleton)) {
            skeleton = &input.value.Skeleton();
        } else if (done) {
            done = input.value.BodyLayer().ApplyTo(applied);
        }
    }

    PlantBody body(call.allocator);
    if (done) {
        done = BuildPlantBody(applied, *skeleton, call.scheduler, body, call.cancel);
        call.fault = done ? PlantSkeletonFault::None : FaultOfPlantWork(done.Error());
    }

    return done ? PlantValue::FromBody(call.allocator, Move(body), call.fault)
                : Result<PlantValue>::Failure(done.Error());
}

Result<void> ApplyPlantLayer(const PlantMeshDetailSettings& from,
                             PlantMeshBuilderSettings& to) noexcept {
    return to.details.TryCopyFrom(from);
}

Result<void> ApplyPlantLayer(const PlantBranchRadiusSettings& from,
                             PlantMeshBuilderSettings& to) noexcept {
    return to.radius.TryCopyFrom(from);
}

Result<void> ApplyPlantLayer(const PlantShapingSettings& from,
                             PlantMeshBuilderSettings& to) noexcept {
    return to.shaping.TryCopyFrom(from);
}

} // namespace rocks::plant
