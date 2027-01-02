#include "PlantBoneNode.h"

#include "PlantNodeWorks.h"

#include <Core/Move.h>
#include <PlantGraphTools/Bones/PlantBoneBuilding.h>

namespace rocks::plant {

Result<PlantValue> RunBoneReduction(const PlantBoneReductionSettings& settings,
                                    PlantNodeCall& call) noexcept {
    const PlantValue& plant = *call.Find(0);
    PlantBones bones(call.allocator);
    if (auto built = BuildPlantBones(settings, plant.Body(), plant.BodyTree(), bones); !built) {
        call.fault = FaultOfPlantWork(built.Error());
        return Result<PlantValue>::Failure(built.Error());
    }

    return plant.WithBones(call.allocator, Move(bones));
}

} // namespace rocks::plant
