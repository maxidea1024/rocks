// edit layer 기반 클래스의 질의와 값 검사(Docs/Design/Terrain 5.2절 TN2a 세부).
#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Core/Math/MathUtility.h>
#include <Terrain/EditLayers/TerrainEditLayer.h>

namespace rocks {

namespace {

// UE GetAlphaRangeForTargetType(LandscapeEditLayer.cpp:87–104)의 범위다.
constexpr float TerrainHeightAlphaMinimum = -1.0f;
constexpr float TerrainAlphaMinimum = 0.0f;
constexpr float TerrainAlphaMaximum = 1.0f;

#if ROCKS_WITH_EDITOR_DATA
// UE GetAlphaForTargetTypeRef의 기본값(LandscapeEditLayer.cpp:48–66)과 spline 재정의 값이다.
constexpr float TerrainUnsupportedAlpha = 1.0f;

bool TerrainAlphaInRange(float value, TerrainToolTargetType type) noexcept {
    const Interval<float> range = TerrainEditLayer::AlphaRange(type);
    return math::IsFinite(value) && value >= range.min && value <= range.max;
}
#endif

} // namespace

bool TerrainEditLayer::SupportsAlphaForTargetType(TerrainToolTargetType type) const noexcept {
    return type == TerrainToolTargetType::Heightmap || type == TerrainToolTargetType::Weightmap;
}

TerrainHeightBlendMode TerrainEditLayer::HeightBlendMode() const noexcept {
    return TerrainHeightBlendMode::Additive;
}

Interval<float> TerrainEditLayer::AlphaRange(TerrainToolTargetType type) noexcept {
    if (type == TerrainToolTargetType::Heightmap) {
        return Interval<float>(TerrainHeightAlphaMinimum, TerrainAlphaMaximum);
    }

    return Interval<float>(TerrainAlphaMinimum, TerrainAlphaMaximum);
}

#if ROCKS_WITH_EDITOR_DATA
float TerrainEditLayer::AlphaForTargetType(TerrainToolTargetType type) const noexcept {
    if (!SupportsAlphaForTargetType(type)) {
        return TerrainUnsupportedAlpha;
    }

    switch (type) {
    case TerrainToolTargetType::Heightmap:
        return heightAlpha;
    case TerrainToolTargetType::Weightmap:
        return weightAlpha;
    case TerrainToolTargetType::Visibility:
        break;
    }

    return TerrainUnsupportedAlpha;
}

Result<void> TerrainEditLayer::Validate() const noexcept {
    if (!TerrainAlphaInRange(heightAlpha, TerrainToolTargetType::Heightmap) ||
        !TerrainAlphaInRange(weightAlpha, TerrainToolTargetType::Weightmap)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < subtractiveLayers.Size(); ++index) {
        const SoftObjectRef<TerrainLayerInfo>& entry = subtractiveLayers[index];
        // 대표 에셋 참조만 받는다(경로가 있으면 하위 객체를 가리킨다).
        if (entry.asset.IsNull() || entry.objectPath.ByteCount() != 0) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (index > 0 && !GuidLess(subtractiveLayers[index - 1].asset.value, entry.asset.value)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return Result<void>::Success();
}
#endif

} // namespace rocks
