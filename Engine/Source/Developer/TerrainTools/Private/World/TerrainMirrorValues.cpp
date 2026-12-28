// Mirror 도구 설정의 검사(Docs/Design/Terrain 8.9.7절).
#include <Core/Math/MathUtility.h>
#include <TerrainTools/World/TerrainMirrorValues.h>

namespace rocks {

namespace {

bool MirrorKnowsOperation(TerrainMirrorOperation operation) noexcept {
    return operation <= TerrainMirrorOperation::RotatePlusYToMinusY;
}

} // namespace

bool TerrainMirrorValues::IsValid() const noexcept {
    return MirrorKnowsOperation(operation) && smoothingWidth >= 0 &&
           smoothingWidth <= MaxSmoothingWidth;
}

TerrainMirrorValues TerrainMirrorValues::Clamped() const noexcept {
    TerrainMirrorValues clamped = *this;
    clamped.smoothingWidth = math::Clamp(smoothingWidth, 0, MaxSmoothingWidth);
    if (!MirrorKnowsOperation(operation)) {
        clamped.operation = TerrainMirrorOperation::MinusXToPlusX;
    }

    return clamped;
}

} // namespace rocks
