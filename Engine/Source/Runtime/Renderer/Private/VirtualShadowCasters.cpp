#include <Renderer/VirtualShadowCasters.h>

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/GpuScene.h>
#include <Renderer/InstanceVisibility.h>
#include <Renderer/Renderer.h>
#include <Renderer/RenderScene.h>
#include <Renderer/RenderTerrainTable.h>
#include <Renderer/ShadowCasterLists.h>
#include <Renderer/TerrainDraws.h>
#include <Renderer/VirtualShadowMapList.h>
#include <Renderer/VirtualShadowSceneState.h>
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

void Count(VirtualShadowCasterTally& tally, uint32 flags, uint64 slots) noexcept {
    const uint64 count = static_cast<uint64>(platform::PlatformMath::PopCount64(slots));
    if ((flags & polyte_layout::PolyteOffsetByDistance) != 0) {
        tally.offsetByDistance += count;
    } else if ((flags & polyte_layout::PolyteDeforms) != 0) {
        tally.deforming += count;
    } else if ((flags & polyte_layout::PolyteDrawsStatic) != 0) {
        tally.still += count;
    } else {
        tally.moving += count;
    }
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

uint32 VirtualShadowRowInMap(uint32 row, float disableDistanceSquared,
                             const VirtualShadowMap& map) noexcept {
    if ((row & polyte_layout::PolyteOffsetByDistance) == 0) {
        return row;
    }

    // 맵 자료에 들어가는 값과 견준다.
    const bool stops = disableDistanceSquared > 0.0f &&
                       disableDistanceSquared < static_cast<float>(map.worldOffsetRange);
    const uint32 wrong = stops ? polyte_layout::PolyteDeforms | polyte_layout::PolyteAlwaysVisible
                               : polyte_layout::PolyteDrawsStatic;
    return row & ~(polyte_layout::PolyteOffsetByDistance | wrong);
}

VirtualShadowCasters::VirtualShadowCasters(Allocator& allocator, const RenderScene& scene,
                                           const PolyteRowSource& polyte,
                                           const VirtualShadowSceneState& state) noexcept
    : allocator_(&allocator), scene_(&scene), source_(&polyte), state_(&state), rows_(allocator),
      groupRows_(allocator), chunks_(allocator), chunkMaps_(allocator), polyteRows_(allocator),
      polyteChunks_(allocator), meshRows_(allocator), meshChunks_(allocator),
      terrainRows_(allocator) {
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

        const bool polyte = source_->IsActive() && source_->Draws(row);
        if (auto pushed = rows_.TryPushBack(Row{row, touched, polyte}); !pushed) {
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

Result<void> VirtualShadowCasters::Append(const Row& entry) noexcept {
    const uint32 row = entry.row;
    const RowInstances drawn(*scene_, source_->GetGpuScene(), &chunks_, row, 0, false);
    // 그림자만 양면으로 드리우는 물체는 섹션의 단면을 무시한다(ShadowCasterLists와 같다). 보통
    // 메시는 컬 방향이 그리기에 있다.
    const bool twoSided =
        entry.polyte && (scene_->Flags(row) & RenderInstanceCastShadowTwoSided) != 0;
    const uint32 flags =
        (entry.polyte ? polyte_layout::PolyteDrawsShadow : 0u) |
        (twoSided ? polyte_layout::PolyteDrawsTwoSided : 0u) |
        (scene_->HasUnboundedWorldOffset(row) ? polyte_layout::PolyteAlwaysVisible : 0u) |
        (state_->IsStatic(row) ? polyte_layout::PolyteDrawsStatic : 0u) |
        (state_->Deforms(row) ? polyte_layout::PolyteDeforms : 0u) |
        (state_->IsOffsetByDistance(row) ? polyte_layout::PolyteOffsetByDistance : 0u);
    return entry.polyte ? AppendPolyte(entry, drawn, flags) : AppendMesh(entry, drawn, flags);
}

template <typename Body>
void VirtualShadowCasters::ForEachChunk(const Row& entry, const RowInstances& drawn,
                                        Body&& body) const noexcept {
    // 낱개 행은 행의 답을 그대로 쓴다. 묶음은 두 목록 모두 chunk 번호의 차례다.
    const VisibleInstanceGroup* const group = chunks_.Find(entry.row);
    usize at = group != nullptr ? group->firstChunk : 0;
    drawn.ForEachChunk(
        [&](uint32 chunk, uint32 firstGpuRow, uint64 upright, uint64 mirrored) noexcept {
            uint32 maps = entry.maps;
            if (group != nullptr) {
                while (chunks_.chunks[at].chunk != chunk) {
                    ++at;
                }

                maps = chunkMaps_[at];
            }

            body(chunk, firstGpuRow, maps, upright, mirrored);
        });
}

Result<void> VirtualShadowCasters::AppendPolyte(const Row& entry, const RowInstances& drawn,
                                                uint32 flags) noexcept {
    const usize first = polyteChunks_.Size();
    Result<void> status = Result<void>::Success();
    ForEachChunk(
        entry, drawn,
        [&](uint32, uint32 firstGpuRow, uint32 maps, uint64 upright, uint64 mirrored) noexcept {
            if (status) {
                status = polyteChunks_.TryPushBack(
                    VirtualShadowPolyteChunk{firstGpuRow, flags, maps, upright | mirrored});
            }
        });
    if (!status || polyteChunks_.Size() == first) {
        return status;
    }

    hasDeforming_ = hasDeforming_ || (flags & polyte_layout::PolyteDeforms) != 0;
    return polyteRows_.TryPushBack(entry.row);
}

Result<void> VirtualShadowCasters::AppendMesh(const Row& entry, const RowInstances& drawn,
                                              uint32 flags) noexcept {
    const usize first = meshChunks_.Size();
    Result<void> status = Result<void>::Success();
    ForEachChunk(entry, drawn,
                 [&](uint32 chunk, uint32 firstGpuRow, uint32 maps, uint64 upright,
                     uint64 mirrored) noexcept {
                     if (status) {
                         status = meshChunks_.TryPushBack(
                             VirtualShadowMeshChunk{firstGpuRow, chunk, maps, upright, mirrored});
                     }
                 });
    const usize count = meshChunks_.Size() - first;
    if (!status || count == 0) {
        return status;
    }

    hasDeforming_ = hasDeforming_ || (flags & polyte_layout::PolyteDeforms) != 0;
    return meshRows_.TryPushBack(VirtualShadowMeshRow{entry.row, flags, static_cast<uint32>(first),
                                                      static_cast<uint32>(count)});
}

Result<void> VirtualShadowCasters::SelectTerrain(Span<const VirtualShadowMap> maps,
                                                 const VirtualShadowCasterRules& rules) noexcept {
    if (!rules.terrain || rules.casters == ShadowCasterSet::Baked ||
        rules.unbuilt != UnbuiltCasterRule::Draw) {
        return Result<void>::Success();
    }

    const RenderTerrainTable& table = scene_->Terrains();
    for (uint32 row = 0; row < table.RowCount(); ++row) {
        if (!TerrainRowCastsShadow(table, row, rules.terrainPolyte)) {
            continue;
        }

        const BoxSphereBounds<double>& bounds = table.Desc(row).bounds;
        // 정점이 상자의 구석에서 축마다 이만큼까지 옮겨진다.
        const double reach = double{table.WorldOffsetExtent(row)} * math::Sqrt(3.0);
        const uint32 touched =
            VirtualShadowMapsTouching(maps, bounds.origin, bounds.sphereRadius + reach);
        if (touched == 0) {
            continue;
        }

        const uint32 flags =
            (table.HasUnboundedWorldOffset(row) ? polyte_layout::PolyteAlwaysVisible : 0u) |
            (table.ShapeChanges(row) ? polyte_layout::PolyteDeforms
                                     : polyte_layout::PolyteDrawsStatic);
        if (auto pushed = terrainRows_.TryPushBack(
                VirtualShadowTerrainRow{row, {table.GpuRow(row) | flags, touched}});
            !pushed) {
            return pushed;
        }

        hasDeforming_ = hasDeforming_ || (flags & polyte_layout::PolyteDeforms) != 0;
    }

    return Result<void>::Success();
}

VirtualShadowCasterTally VirtualShadowCasters::Tally() const noexcept {
    VirtualShadowCasterTally tally;
    for (const VirtualShadowPolyteChunk& chunk : polyteChunks_) {
        virtual_shadow_casters::Count(tally, chunk.flags, chunk.slots);
    }

    for (const VirtualShadowMeshRow& row : meshRows_) {
        for (const VirtualShadowMeshChunk& chunk :
             meshChunks_.View().Slice(row.firstChunk, row.chunkCount)) {
            virtual_shadow_casters::Count(tally, row.flags, chunk.upright | chunk.mirrored);
        }
    }

    return tally;
}

Result<void> VirtualShadowCasters::Collect(Span<const VirtualShadowMap> maps,
                                           const VirtualShadowCasterRules& rules,
                                           Span<const uint32> rows,
                                           WorkerScheduler& scheduler) noexcept {
    rows_.Clear();
    groupRows_.Clear();
    polyteRows_.Clear();
    polyteChunks_.Clear();
    meshRows_.Clear();
    meshChunks_.Clear();
    terrainRows_.Clear();
    hasDeforming_ = false;
    Result<void> status = SelectRows(maps, rules, rows);
    if (status) {
        status = SelectVirtualShadowInstances(*scene_, maps, rules.distanceViews, groupRows_.View(),
                                              scheduler, *allocator_, chunks_, chunkMaps_);
    }

    for (usize index = 0; index < rows_.Size() && status; ++index) {
        status = Append(rows_[index]);
    }

    if (status) {
        status = SelectTerrain(maps, rules);
    }

    if (!status) {
        polyteRows_.Clear();
        polyteChunks_.Clear();
        meshRows_.Clear();
        meshChunks_.Clear();
        terrainRows_.Clear();
    }

    return status;
}

} // namespace rocks::render
