// 텍스처 패치가 지형에 놓인 자리(Docs/Design/Terrain 15.5절 — UE LandscapeTexturePatch.cpp
// GetPatchToWorldTransform, GetCommonShaderParams).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainTexturePatchPlacement.h"

#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Terrain/Patches/TerrainTexturePatch.h>
#include <Terrain/TerrainHeightCodec.h>

namespace rocks {

namespace {

bool PatchPlacementIsFinite(const TerrainPatchUvMapping& uv) noexcept {
    return uv.origin.IsFinite() && uv.stepX.IsFinite() && uv.stepY.IsFinite();
}

} // namespace

Result<TerrainTexturePatchPlacement>
TerrainTexturePatchPlacement::Of(const TerrainTexturePatch& patch,
                                 const Transform& frame) noexcept {
    using PlacementResult = Result<TerrainTexturePatchPlacement>;
    TerrainTexturePatchPlacement made;
    made.scale_ = patch.WorldScale3D();
    made.coverage_ = patch.UnscaledCoverage();
    auto ground = Rotator<double>::TryFromQuaternion(frame.rotation);
    auto own = Rotator<double>::TryFromQuaternion(patch.WorldQuaternion());
    if (!ground || !own) {
        return PlacementResult::Failure(ErrorCode::InvalidArgument);
    }

    // scale Z는 자리에 들지 않으므로 1로 둔다: 0이어도 된다.
    const Rotator<double> rotation(ground.Value().pitch, own.Value().yaw, ground.Value().roll);
    const Transform patchToWorld(rotation.ToQuaternion(), patch.WorldLocation(),
                                 Vec3d(made.scale_.x, made.scale_.y, 1.0));
    const Vec3d origin = frame.TransformPoint(Vec3d::Zero());
    const Vec3d stepX = frame.TransformVector(Vec3d(1.0, 0.0, 0.0));
    const Vec3d stepY = frame.TransformVector(Vec3d(0.0, 1.0, 0.0));
    const auto localOrigin = patchToWorld.TryInverseTransformPoint(origin);
    const auto localX = patchToWorld.TryInverseTransformVector(stepX);
    const auto localY = patchToWorld.TryInverseTransformVector(stepY);
    if (!localOrigin || !localX || !localY) {
        return PlacementResult::Failure(ErrorCode::InvalidArgument);
    }

    made.world_ = TerrainPatchUvMapping{Vec2d(origin.x, origin.y), Vec2d(stepX.x, stepX.y),
                                        Vec2d(stepY.x, stepY.y)};
    made.local_ = TerrainPatchUvMapping{Vec2d(localOrigin.Value().x, localOrigin.Value().y),
                                        Vec2d(localX.Value().x, localX.Value().y),
                                        Vec2d(localY.Value().x, localY.Value().y)};
    made.falloff_ = static_cast<double>(patch.Falloff()) /
                    math::Min(math::Abs(made.scale_.x), math::Abs(made.scale_.y));
    made.isRectangle_ = patch.FalloffMode() == TerrainPatchFalloffMode::RoundedRectangle;
    return PatchPlacementIsFinite(made.world_) && PatchPlacementIsFinite(made.local_)
               ? PlacementResult::Success(made)
               : PlacementResult::Failure(ErrorCode::InvalidArgument);
}

TerrainTexturePatchShape TerrainTexturePatchPlacement::Shape(IntVec2 resolution) const noexcept {
    const Vec2d texels(static_cast<double>(resolution.x), static_cast<double>(resolution.y));
    const Vec2d spans(math::Max(texels.x - 1.0, 1.0), math::Max(texels.y - 1.0, 1.0));
    TerrainTexturePatchShape shape;
    shape.size = coverage_ / spans * texels;
    shape.uv = TerrainPatchUvMapping{local_.origin / shape.size + Vec2d(0.5, 0.5),
                                     local_.stepX / shape.size, local_.stepY / shape.size};
    shape.border = Vec2d(0.5, 0.5) / texels;
    shape.falloff = falloff_;
    shape.isRectangle = isRectangle_;
    return shape;
}

Result<double> TerrainTexturePatchPlacement::ZeroHeight(const TerrainTexturePatch& patch,
                                                        const Transform& frame) noexcept {
    if (patch.ZeroHeightMeaning() == TerrainPatchZeroHeight::TerrainZ) {
        return Result<double>::Success(0.0);
    }

    const auto local = frame.TryInverseTransformPoint(
        patch.ZeroHeightMeaning() == TerrainPatchZeroHeight::PatchZ ? patch.WorldLocation()
                                                                    : Vec3d::Zero());
    return local ? Result<double>::Success(local.Value().z * TerrainHeightCodec::InverseHeightScale)
                 : Result<double>::Failure(local.Error());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
