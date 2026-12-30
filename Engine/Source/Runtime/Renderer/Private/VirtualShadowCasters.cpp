#include <Renderer/VirtualShadowCasters.h>

#include <Core/Math/MathUtility.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/GpuScene.h>
#include <Renderer/InstanceVisibility.h>
#include <Renderer/Renderer.h>
#include <Renderer/RenderScene.h>
#include <Renderer/ShadowCasterLists.h>
#include <Renderer/VirtualShadowMapList.h>
#include <Shared/PolyteCullLayout.h>

#include "RowInstances.h"

namespace rocks::render {

namespace virtual_shadow_casters {

// 상자와 구를 셰이더의 float로 옮기며 생기는 오차를 덮는다(cm).
constexpr double Slack = 1.0;

bool Touches(const VirtualShadowMap& map, const Vec3d& center, double radius) noexcept {
    const VirtualShadowProjection& projection = map.projection;
    const Vec3d local = center - projection.origin;
    const double x = math::Abs(Dot(local, projection.axisX));
    const double y = math::Abs(Dot(local, projection.axisY));
    const double z = Dot(local, projection.axisZ);
    const double reach = radius + Slack;
    if (projection.orthographic) {
        const double half = 1.0 / projection.scale + reach;
        return x <= half && y <= half && z <= projection.depthRange + reach;
    }

    const double range = map.radius + reach;
    if (Dot(local, local) > range * range || z < -reach) {
        return false;
    }

    // 옆 평면 넷까지의 부호 거리다.
    const double norm = math::Sqrt(projection.scale * projection.scale + 1.0);
    return (projection.scale * x - z) / norm <= reach && (projection.scale * y - z) / norm <= reach;
}

} // namespace virtual_shadow_casters

uint32 VirtualShadowMapsTouching(Span<const VirtualShadowMap> maps, const Vec3d& center,
                                 double radius) noexcept {
    uint32 touched = 0;
    for (usize index = 0; index < maps.Size(); ++index) {
        touched |= virtual_shadow_casters::Touches(maps[index], center, radius) ? 1u << index : 0u;
    }

    return touched;
}

VirtualShadowCasters::VirtualShadowCasters(Allocator& allocator, const RenderScene& scene,
                                           const PolyteRowSource& polyte) noexcept
    : allocator_(&allocator), scene_(&scene), source_(&polyte), polyteRows_(allocator),
      groupRows_(allocator), meshRows_(allocator), chunks_(allocator), chunkMaps_(allocator),
      polyteCasters_(allocator) {
}

Result<void> VirtualShadowCasters::SelectRows(Span<const VirtualShadowMap> maps,
                                              const VirtualShadowCasterRules& rules,
                                              Span<const uint32> rows) noexcept {
    for (const uint32 row : rows) {
        const uint32 flags = scene_->Flags(row);
        if ((flags & rules.excludedFlags) != 0 ||
            !CanCastShadow(flags, rules.casters, rules.unbuilt)) {
            continue;
        }

        const BoxSphereBounds<double>& bounds = scene_->WorldBounds(row);
        const uint32 touched = VirtualShadowMapsTouching(maps, bounds.origin, bounds.sphereRadius);
        if (touched == 0 || !ShadowCasterInDrawDistance(bounds.origin, scene_->DrawDistance(row),
                                                        rules.distanceViews)) {
            continue;
        }

        if (!source_->IsActive() || !source_->Draws(row)) {
            if (auto pushed = meshRows_.TryPushBack(row); !pushed) {
                return pushed;
            }

            continue;
        }

        if (auto pushed = polyteRows_.TryPushBack(Row{row, touched}); !pushed) {
            return pushed;
        }

        if (scene_->InstanceGroup(row) != nullptr) {
            if (auto pushed = groupRows_.TryPushBack(row); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> VirtualShadowCasters::AppendPolyte(const Row& entry) noexcept {
    const uint32 row = entry.row;
    const RowInstances drawn(*scene_, source_->GetGpuScene(), &chunks_, row, 0, false);
    if (auto reserved = polyteCasters_.TryEnsureCapacity(polyteCasters_.Size() +
                                                         drawn.Count(InstanceFacing::Any));
        !reserved) {
        return reserved;
    }

    // GPU 행을 기다리는 물체는 다음 프레임에 나타난다. 정적 층에 담으면 빠진 채로 남는다.
    const bool still = !ShadowCasterOftenMoving(*scene_, row) && source_->HasAllGpuRows(row);
    // 그림자만 양면으로 드리우는 물체는 섹션의 단면을 무시한다(ShadowCasterLists와 같다).
    const bool twoSided = (scene_->Flags(row) & RenderInstanceCastShadowTwoSided) != 0;
    const uint32 flags =
        (twoSided ? polyte_layout::PolyteDrawsTwoSided : 0u) |
        (scene_->HasUnboundedWorldOffset(row) ? polyte_layout::PolyteAlwaysVisible : 0u) |
        (still ? polyte_layout::PolyteDrawsStatic : 0u);
    const VisibleInstanceGroup* const group = chunks_.Find(row);
    if (group == nullptr) {
        drawn.ForEach([&](uint32 gpuRow, bool) noexcept {
            (void)polyteCasters_.TryPushBack(VirtualShadowCaster{gpuRow | flags, entry.maps});
        });
        return Result<void>::Success();
    }

    // 인스턴스는 chunk 번호의 차례로 온다.
    usize at = group->firstChunk;
    drawn.ForEach([&](uint32 gpuRow, bool) noexcept {
        const uint32 chunk = (gpuRow - drawn.FirstRow()) / InstanceChunkSlots;
        while (chunks_.chunks[at].chunk != chunk) {
            ++at;
        }

        (void)polyteCasters_.TryPushBack(VirtualShadowCaster{gpuRow | flags, chunkMaps_[at]});
    });
    return Result<void>::Success();
}

Result<void> VirtualShadowCasters::Collect(Span<const VirtualShadowMap> maps,
                                           const VirtualShadowCasterRules& rules,
                                           Span<const uint32> rows,
                                           WorkerScheduler& scheduler) noexcept {
    polyteRows_.Clear();
    groupRows_.Clear();
    meshRows_.Clear();
    polyteCasters_.Clear();
    Result<void> status = SelectRows(maps, rules, rows);
    if (status) {
        status = SelectVirtualShadowInstances(*scene_, maps, rules.distanceViews, groupRows_.View(),
                                              scheduler, *allocator_, chunks_, chunkMaps_);
    }

    for (usize index = 0; index < polyteRows_.Size() && status; ++index) {
        status = AppendPolyte(polyteRows_[index]);
    }

    if (!status) {
        meshRows_.Clear();
        polyteCasters_.Clear();
    }

    return status;
}

} // namespace rocks::render
