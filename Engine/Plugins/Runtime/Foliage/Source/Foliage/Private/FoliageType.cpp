// 식생 타입의 기본값과 값 검사(Docs/Design/Foliage 8.3절, 9.3절).
#include <Base/Compiler.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Foliage/FoliageType.h>

namespace rocks {

namespace {

// 식생은 고르기 전에는 충돌이 없다(UE UFoliageType 생성자).
constexpr StringView FoliageDefaultCollisionProfile = "NoCollision";

bool IsFoliageRange(int32 value, int32 last) noexcept {
    return value >= 0 && value <= last;
}

bool AreFoliageEnumsKnown(const FoliageType& type) noexcept {
    return static_cast<uint8>(type.mobility) <= static_cast<uint8>(ComponentMobility::Movable) &&
           static_cast<uint8>(type.customDepthStencilWriteMask) <=
               static_cast<uint8>(RendererStencilMask::Mask128) &&
           static_cast<uint8>(type.navigationGeometryExport) <=
               static_cast<uint8>(NavigationGeometryExport::Never) &&
           static_cast<uint8>(type.virtualTextureMainPass) <=
               static_cast<uint8>(VirtualTextureMainPass::Always);
}

#if ROCKS_WITH_EDITOR_DATA
// NaN은 거짓이다.
bool IsFoliageFraction(float value, float last) noexcept {
    return value >= 0.0f && value <= last;
}

bool IsFoliageScaleRange(const Interval<float>& range) noexcept {
    return range.IsValid() && range.min >= FoliageType::MinPlacementScale;
}

bool AreFoliageMasksValid(const FoliageVertexColorMasks& masks) noexcept {
    return IsFoliageFraction(masks.red.threshold, 1.0f) &&
           IsFoliageFraction(masks.green.threshold, 1.0f) &&
           IsFoliageFraction(masks.blue.threshold, 1.0f) &&
           IsFoliageFraction(masks.alpha.threshold, 1.0f);
}

// (0, first)에서 (1, last)로 가는 직선이다. 반만 들어가면 비운다.
void SetFoliageLine(TangentCurve& curve, float first, float last) noexcept {
    if (!curve.TryAddKey(0.0f, first) || !curve.TryAddKey(1.0f, last)) {
        curve.Reset();
    }
}

bool IsFoliagePaintingValid(const FoliageType& type) noexcept {
    return IsFoliageFraction(type.density, FoliageType::MaxDensity) &&
           IsFoliageFraction(type.densityAdjustmentFactor,
                             FoliageType::MaxDensityAdjustmentFactor) &&
           IsFoliageFraction(type.radius, FoliageType::MaxPlacementRadius) &&
           IsFoliageFraction(type.singleInstanceRadius, FoliageType::MaxPlacementRadius) &&
           static_cast<uint8>(type.scaling) <= static_cast<uint8>(FoliageScaling::LockYZ) &&
           IsFoliageScaleRange(type.scaleX) && IsFoliageScaleRange(type.scaleY) &&
           IsFoliageScaleRange(type.scaleZ) && AreFoliageMasksValid(type.vertexColorMasks);
}
#endif

} // namespace

FoliageType::FoliageType(Allocator& allocator) noexcept
    : virtualTextures(allocator), collisionProfileName(allocator), bodySettings(allocator)
#if ROCKS_WITH_EDITOR_DATA
      ,
      terrainLayers(allocator), exclusionTerrainLayers(allocator), scaleCurve(allocator),
      falloffCurve(allocator)
#endif
{
    (void)collisionProfileName.TryAssign(FoliageDefaultCollisionProfile);
#if ROCKS_WITH_EDITOR_DATA
    // 할당에 실패하면 커브가 비고, 빈 커브는 같은 직선으로 읽는다.
    SetFoliageLine(scaleCurve.curve, 0.0f, 1.0f);
    SetFoliageLine(falloffCurve.curve, 1.0f, 0.0f);
#endif
}

Result<void> FoliageType::ValidateValues() const noexcept {
    const bool distances = startCullDistance >= 0 && endCullDistance >= 0 &&
                           (endCullDistance == 0 || endCullDistance >= startCullDistance) &&
                           worldPositionOffsetDisableDistance >= 0;
    const bool valid = distances && virtualTextures.Size() <= MaxVirtualTextures &&
                       IsFoliageRange(virtualTextureCullMips, MaxVirtualTextureCullMips) &&
                       IsFoliageRange(customDepthStencilValue, MaxCustomDepthStencilValue) &&
                       !collisionProfileName.IsEmpty() && AreFoliageEnumsKnown(*this);
    return valid ? Result<void>::Success() : Result<void>::Failure(ErrorCode::InvalidArgument);
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> FoliageType::ValidatePlacement() const noexcept {
    const bool angles = IsFoliageFraction(alignMaxAngle, MaxPlacementAngle) &&
                        IsFoliageFraction(randomPitchAngle, MaxPlacementAngle) &&
                        groundSlopeAngle.IsValid() && groundSlopeAngle.min >= 0.0f &&
                        groundSlopeAngle.max <= MaxPlacementAngle;
    const bool surface =
        height.IsValid() && zOffset.IsValid() && IsFoliageFraction(minimumLayerWeight, 1.0f) &&
        IsFoliageFraction(minimumExclusionLayerWeight, 1.0f) && averageNormalSampleCount >= 1 &&
        averageNormalSampleCount <= MaxAverageNormalSamples;
    const bool collision = collisionScale.IsFinite() && collisionScale.x >= 0.0 &&
                           collisionScale.y >= 0.0 && collisionScale.z >= 0.0;
    const bool valid = IsFoliagePaintingValid(*this) && angles && surface && collision;
    return valid ? Result<void>::Success() : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> FoliageType::ValidateProcedural() const noexcept {
    const bool distances = IsFoliageFraction(collisionRadius, MaxProceduralDistance) &&
                           IsFoliageFraction(shadeRadius, MaxProceduralDistance) &&
                           IsFoliageFraction(averageSpreadDistance, MaxProceduralDistance) &&
                           IsFoliageFraction(spreadVariance, MaxProceduralDistance) &&
                           IsFoliageFraction(maxInitialSeedOffset, MaxProceduralDistance);
    const bool counts = IsFoliageRange(numSteps, MaxProceduralSteps) &&
                        IsFoliageRange(seedsPerStep, MaxProceduralSteps) &&
                        IsFoliageFraction(initialSeedDensity, MaxInitialSeedDensity);
    const bool growth = IsFoliageFraction(maxInitialAge, MaxProceduralAge) &&
                        IsFoliageFraction(maxAge, MaxProceduralAge) &&
                        math::IsFinite(overlapPriority) && IsFoliageScaleRange(proceduralScale);
    const bool valid = distances && counts && growth;
    return valid ? Result<void>::Success() : Result<void>::Failure(ErrorCode::InvalidArgument);
}
#endif

} // namespace rocks
