// 칠 layer 정의 에셋의 값 검사, 병합 입력 값 변환, 새 layer info 기본(Docs/Design/Terrain 2.6절
// TN2a 세부).
#include <Base/Compiler.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Math/MathUtility.h>
#include <Terrain/Layers/TerrainLayerInfo.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/TerrainSettings.h>

namespace rocks {

namespace {

// UE ClampMin·ClampMax(LandscapeLayerInfoObject.h:72·77)의 범위다.
constexpr float TerrainLayerUnitMinimum = 0.0f;
constexpr float TerrainLayerUnitMaximum = 1.0f;

// 사용 표시 색 한 채널의 byte 최대값이다(UE Hash[i] / 255).
constexpr float TerrainDebugColorByteMaximum = 255.0f;

// 사용 표시 색의 alpha다(UE GenerateLayerUsageDebugColor의 불투명 alpha).
constexpr float TerrainDebugColorAlpha = 1.0f;

bool TerrainLayerUnitRange(float value) noexcept {
    return math::IsFinite(value) && value >= TerrainLayerUnitMinimum &&
           value <= TerrainLayerUnitMaximum;
}

#if ROCKS_WITH_EDITOR_DATA
// UE ClampMin(LandscapeLayerInfoObject.h:93·97·101)이다. spline 변조는 에디터 데이터에만 있다.
constexpr float TerrainSplineModulationMinimumTiling = 0.01f;
constexpr float TerrainSplineModulationMinimum = 0.0f;

bool TerrainLayerAtLeast(float value, float minimum) noexcept {
    return math::IsFinite(value) && value >= minimum;
}
#endif

} // namespace

Result<void> TerrainLayerInfo::Validate() const noexcept {
    const bool knownBlendMethod =
        static_cast<uint8>(blendMethod) <=
        static_cast<uint8>(TerrainLayerBlendMethod::PremultipliedAlphaBlending);
    if (!TerrainLayerUnitRange(hardness) || !knownBlendMethod) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

#if ROCKS_WITH_EDITOR_DATA
    const bool knownColorMask = static_cast<uint8>(splineFalloffModulationColorMask) <=
                                static_cast<uint8>(TerrainSplineModulationColorMask::Alpha);
    if (!TerrainLayerUnitRange(minimumCollisionRelevanceWeight) || !knownColorMask ||
        !TerrainLayerAtLeast(splineFalloffModulationTiling, TerrainSplineModulationMinimumTiling) ||
        !TerrainLayerAtLeast(splineFalloffModulationBias, TerrainSplineModulationMinimum) ||
        !TerrainLayerAtLeast(splineFalloffModulationScale, TerrainSplineModulationMinimum)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }
#endif

    return Result<void>::Success();
}

Result<void> TerrainLayerInfo::MakePaintLayerBlend(TerrainPaintLayerBlend& out) const noexcept {
    if (auto valid = Validate(); !valid) {
        return valid;
    }

    const AssetId id = Id();
    if (id.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    out.layerInfo = id;
    out.layerName = layerName;
    out.blendMethod = blendMethod;
    // UE GetBlendGroup(LandscapeLayerInfoObject.cpp:56–59): 묶음은 Premultiplied 방식에서만 뜻이
    // 있다.
    out.blendGroup =
        blendMethod == TerrainLayerBlendMethod::PremultipliedAlphaBlending ? blendGroup : Name();
    out.hole = id == EngineTerrainHoleLayerId;
    return Result<void>::Success();
}

LinearColor TerrainLayerInfo::MakeUsageDebugColor(StringView packagePath) noexcept {
    const ContentHash digest = ContentHasher::Hash(Span<const uint8>(
        reinterpret_cast<const uint8*>(packagePath.Data()), packagePath.ByteCount()));
    return LinearColor(static_cast<float>(digest.bytes[0]) / TerrainDebugColorByteMaximum,
                       static_cast<float>(digest.bytes[1]) / TerrainDebugColorByteMaximum,
                       static_cast<float>(digest.bytes[2]) / TerrainDebugColorByteMaximum,
                       TerrainDebugColorAlpha);
}

void TerrainLayerInfo::ApplyNewLayerInfoDefaults(const TerrainSettings& settings,
                                                 StringView packagePath) noexcept {
    layerUsageDebugColor = MakeUsageDebugColor(packagePath);
    blendMethod = settings.targetLayerDefaultBlendMethod;
}

void TerrainLayerInfo::ApplyCopiedLayerInfoDefaults(StringView packagePath) noexcept {
    layerUsageDebugColor = MakeUsageDebugColor(packagePath);
}

} // namespace rocks
