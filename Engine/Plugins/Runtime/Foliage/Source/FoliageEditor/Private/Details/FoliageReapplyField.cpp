#include "FoliageReapplyField.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks {

namespace {

constexpr FoliageReapplyField ReapplyFields[] = {
    {"densityAdjustmentFactor", "reapplyDensity", &FoliageType::reapplyDensity},
    {"radius", "reapplyRadius", &FoliageType::reapplyRadius},
    {"scaling", "reapplyScaling", &FoliageType::reapplyScaling},
    {"scaleX", "reapplyScaleX", &FoliageType::reapplyScaleX, true, true},
    {"scaleY", "reapplyScaleY", &FoliageType::reapplyScaleY, true, true},
    {"scaleZ", "reapplyScaleZ", &FoliageType::reapplyScaleZ, true, true},
    {"vertexColorMasks", "reapplyVertexColorMask", &FoliageType::reapplyVertexColorMask},
    {"zOffset", "reapplyZOffset", &FoliageType::reapplyZOffset},
    {"alignToNormal", "reapplyAlignToNormal", &FoliageType::reapplyAlignToNormal},
    {"alignMaxAngle", "reapplyAlignToNormal", &FoliageType::reapplyAlignToNormal, false},
    {"randomYaw", "reapplyRandomYaw", &FoliageType::reapplyRandomYaw},
    {"randomPitchAngle", "reapplyRandomPitchAngle", &FoliageType::reapplyRandomPitchAngle},
    {"groundSlopeAngle", "reapplyGroundSlope", &FoliageType::reapplyGroundSlope},
    {"height", "reapplyHeight", &FoliageType::reapplyHeight},
    {"terrainLayers", "reapplyTerrainLayers", &FoliageType::reapplyTerrainLayers},
    {"minimumLayerWeight", "reapplyTerrainLayers", &FoliageType::reapplyTerrainLayers, false},
    {"exclusionTerrainLayers", "reapplyTerrainLayers", &FoliageType::reapplyTerrainLayers},
    {"minimumExclusionLayerWeight", "reapplyTerrainLayers", &FoliageType::reapplyTerrainLayers,
     false},
    {"collisionWithWorld", "reapplyCollisionWithWorld", &FoliageType::reapplyCollisionWithWorld},
    {"collisionScale", "reapplyCollisionWithWorld", &FoliageType::reapplyCollisionWithWorld,
     false}};

constexpr StringView PaintOnlyFields[] = {
    "density",       "overrideSingleInstanceRadius", "singleInstanceRadius",
    "averageNormal", "averageNormalSingleComponent", "averageNormalSampleCount"};

} // namespace

Span<const FoliageReapplyField> FoliageReapplyFields() noexcept {
    return ReapplyFields;
}

Span<const StringView> FoliagePaintOnlyFields() noexcept {
    return PaintOnlyFields;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
