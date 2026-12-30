#include "BakeShadowContext.h"

#include <Core/Math/MathUtility.h>
#include <IgnisCore/Estimate/BakeRayOffset.h>

namespace rocks::ignis {

BakeShadowContext::BakeShadowContext(const BakeScene& scene, const BakeTileTriangles& tiles,
                                     BakeBackend& backend, BakeWorkSplitter& splitter,
                                     const CancelToken& cancel, Allocator& allocator) noexcept
    : scene_(&scene), tiles_(&tiles), backend_(&backend), splitter_(&splitter), cancel_(&cancel),
      allocator_(&allocator), trace_(&backend.TraceScene()),
      instanceIndex_(scene.allocations[tiles.Allocation()].instance),
      instance_(&scene.instances[instanceIndex_]),
      resolution_(scene.allocations[tiles.Allocation()].resolution),
      tilesPerSide_((resolution_ + BakeTileSize - 1) / BakeTileSize),
      component_(trace_->ComponentOf(instanceIndex_)),
      maker_(scene.meshes[instance_->mesh], *instance_, resolution_) {
}

BakeTexelRect BakeShadowContext::TileAt(usize tile) const noexcept {
    const uint32 x = static_cast<uint32>(tile % tilesPerSide_) * BakeTileSize;
    const uint32 y = static_cast<uint32>(tile / tilesPerSide_) * BakeTileSize;
    return BakeTexelRect{x, y, math::Min(BakeTileSize, resolution_ - x),
                         math::Min(BakeTileSize, resolution_ - y)};
}

uint32 BakeShadowContext::SeedAt(usize texel) const noexcept {
    constexpr uint32 FrontHemisphere = 0;
    return BakeTexelSeed(scene_->settings.seed, instance_->key, instance_->subIndex, instance_->lod,
                         static_cast<uint32>(texel), FrontHemisphere);
}

BakeRay BakeShadowContext::RayTo(const BakeShadowPoint& point, bool isTwoSided,
                                 const BakeLightTarget& target) const noexcept {
    const Vec3d toTarget = target.isDirection ? target.value : target.value - Vec3d(point.position);
    const bool isBehind = Dot(toTarget, Vec3d(point.normal)) < 0.0;
    const Vec3 side = isTwoSided && isBehind ? -point.normal : point.normal;
    BakeRay ray;
    ray.origin = OffsetBakeRayOrigin(point.position, 0.0f, side);
    ray.component = component_;
    ray.lod = instance_->lod;
    ray.maxDistance = trace_->MaxDistance();
    if (target.isDirection) {
        ray.direction = Vec3(target.value);
        return ray;
    }

    const Vec3d along = target.value - Vec3d(ray.origin);
    ray.direction = Vec3(along.NormalizedOr(Vec3d(side)));
    ray.maxDistance = math::Min(ray.maxDistance, static_cast<float>(along.Length()));
    return ray;
}

} // namespace rocks::ignis
