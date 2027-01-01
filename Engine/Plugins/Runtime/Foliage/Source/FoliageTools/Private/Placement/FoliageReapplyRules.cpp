#include <FoliageTools/Placement/FoliageReapplyRules.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Foliage/FoliageScaling.h>
#include <Foliage/FoliageType.h>

namespace rocks {

FoliageReapplyRules FoliageReapplyRules::Of(const FoliageType& type) noexcept {
    FoliageReapplyRules rules;
    rules.density = type.reapplyDensity;
    rules.densityFactor = type.densityAdjustmentFactor;
    rules.radius = type.reapplyRadius;
    rules.alignToNormal = type.reapplyAlignToNormal;
    rules.randomYaw = type.reapplyRandomYaw;
    rules.randomPitch = type.reapplyRandomPitchAngle;
    rules.zOffset = type.reapplyZOffset;
    rules.groundSlope = type.reapplyGroundSlope;
    rules.height = type.reapplyHeight;
    rules.terrainLayers = type.reapplyTerrainLayers;
    rules.vertexColor = type.reapplyVertexColorMask;
    rules.collision = type.reapplyCollisionWithWorld && type.collisionWithWorld;

    const bool x = type.reapplyScaling && type.reapplyScaleX;
    const bool y = type.reapplyScaling && type.reapplyScaleY;
    const bool z = type.reapplyScaling && type.reapplyScaleZ;
    const bool linksXY =
        type.scaling == FoliageScaling::Uniform || type.scaling == FoliageScaling::LockXY;
    const bool linksXZ =
        type.scaling == FoliageScaling::Uniform || type.scaling == FoliageScaling::LockXZ;
    const bool linksYZ =
        type.scaling == FoliageScaling::Uniform || type.scaling == FoliageScaling::LockYZ;
    rules.scaleX = x || (linksXY && y) || (linksXZ && z);
    rules.scaleY = y || (linksXY && x) || (linksYZ && z);
    rules.scaleZ = z || (linksXZ && x) || (linksYZ && y);
    return rules;
}

bool FoliageReapplyRules::ChangesInstances() const noexcept {
    return radius || alignToNormal || randomYaw || randomPitch || scaleX || scaleY || scaleZ ||
           zOffset || groundSlope || height || terrainLayers || vertexColor || collision;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
