// 새 식생의 자세(Docs/Design/Foliage 9.7.1절).
#include "FoliagePlantPose.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Foliage/Cells/FoliageInstance.h>
#include <FoliageTools/Placement/FoliagePaintType.h>
#include <FoliageTools/Surface/FoliageFitCheck.h>
#include <FoliageTools/Surface/FoliageSurfaceHit.h>

namespace rocks {

void OrientFoliagePlant(const FoliagePlacementRules& rules, const Vec3d& normal,
                        FoliageInstance& plant) noexcept {
    plant.rotation = plant.preAlignRotation;
    plant.flags = rules.UsesRandomYaw() ? 0 : FoliageInstance::NoRandomYaw;
    if (rules.AlignsToNormal()) {
        plant.rotation = rules.AlignedRotation(plant.preAlignRotation, normal);
        plant.flags |= FoliageInstance::AlignToNormal;
    }
}

Result<bool> DoesFoliagePlantFit(FoliageSurfaceTracer& tracer, const FoliagePaintType& type,
                                 const FoliageSurfaceHit& hit, const FoliageInstance& plant,
                                 const HashSet<FoliageRowKey>* ignoredVolumes) noexcept {
    if (!type.ChecksCollision()) {
        return Result<bool>::Success(true);
    }

    FoliageFitPose pose;
    pose.ground = hit.position;
    pose.rotation = plant.rotation;
    pose.scale = plant.scale;
    pose.zOffset = plant.zOffset;
    pose.alignToNormal = type.Rules().AlignsToNormal();
    pose.ignoredVolumes = ignoredVolumes;
    return DoesFoliageFit(tracer, hit, type.Shape(), pose);
}

Vec3d RaisedFoliagePosition(const Vec3d& ground, const FoliageInstance& plant) noexcept {
    const Transform place(Quatd(plant.rotation), ground, Vec3d(plant.scale));
    return place.TransformPoint(Vec3d(0.0, 0.0, static_cast<double>(plant.zOffset)));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
