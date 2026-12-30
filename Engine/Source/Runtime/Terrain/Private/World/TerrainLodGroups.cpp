// LOD 그룹의 공동 격자(Docs/Design/Terrain 3.10.2절 — UE FLandscapeRenderSystem,
// L/Private/LandscapeRender.cpp:725–773).
#include <Terrain/World/TerrainLodGroups.h>

#include "../TerrainLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <RenderData/RenderTerrainDesc.h>

namespace rocks {

namespace {

bool TerrainLodGroupAxisDiffers(const Vec3d& left, const Vec3d& right) noexcept {
    const Vec3d difference = left - right;
    return math::Abs(difference.x) > TerrainLodGroups::AxisTolerance ||
           math::Abs(difference.y) > TerrainLodGroups::AxisTolerance ||
           math::Abs(difference.z) > TerrainLodGroups::AxisTolerance;
}

// delta를 축에 투영한 칸 번호다. 렌더 한계 밖이거나 유한하지 않으면 거짓이다.
bool TerrainLodGroupCell(const Vec3d& delta, const Vec3d& axis, int32& out) noexcept {
    const double cell = math::Floor(Dot(delta, axis) / Dot(axis, axis) + 0.5);
    if (!math::IsFinite(cell) ||
        math::Abs(cell) > static_cast<double>(render::TerrainMaxGridCoord)) {
        return false;
    }

    out = static_cast<int32>(cell);
    return true;
}

} // namespace

usize TerrainLodGroups::IndexOf(uint32 key) const noexcept {
    usize index = 0;
    while (index < groups_.Size() && groups_[index].key != key) {
        ++index;
    }

    return index;
}

Result<IntVec2> TerrainLodGroups::Join(uint32 key,
                                       const TerrainLodGroupPlacement& placement) noexcept {
    if (key == 0) {
        return Result<IntVec2>::Failure(ErrorCode::InvalidArgument);
    }

    const usize index = IndexOf(key);
    if (index == groups_.Size()) {
        // 원점이 될 component도 같은 식으로 검사한다(축 길이 0이면 뒤 component가 나눌 수 없다).
        IntVec2 origin{};
        if (!TerrainLodGroupCell(Vec3d(), placement.axisX, origin.x) ||
            !TerrainLodGroupCell(Vec3d(), placement.axisY, origin.y)) {
            return Result<IntVec2>::Failure(ErrorCode::InvalidArgument);
        }

        Group group;
        group.key = key;
        group.origin = placement;
        group.components = 1;
        if (auto added = groups_.TryPushBack(group); !added) {
            return Result<IntVec2>::Failure(added.Error());
        }

        return Result<IntVec2>::Success(origin);
    }

    Group& group = groups_[index];
    const Vec3d delta = placement.center - group.origin.center;
    IntVec2 coord{};
    if (!TerrainLodGroupCell(delta, group.origin.axisX, coord.x) ||
        !TerrainLodGroupCell(delta, group.origin.axisY, coord.y)) {
        return Result<IntVec2>::Failure(ErrorCode::InvalidArgument);
    }

    if (!group.mismatchReported &&
        (placement.resolution != group.origin.resolution ||
         TerrainLodGroupAxisDiffers(placement.axisX, group.origin.axisX) ||
         TerrainLodGroupAxisDiffers(placement.axisY, group.origin.axisY))) {
        group.mismatchReported = true;
        Log::Warning(terrain::LogTerrain,
                     "Terrains in LOD group {Key} do not have matching resolution ({Resolution} "
                     "and {GroupResolution} vertices), scale or rotation; seams may appear "
                     "between them",
                     key, placement.resolution, group.origin.resolution);
    }

    ++group.components;
    return Result<IntVec2>::Success(coord);
}

void TerrainLodGroups::Leave(uint32 key) noexcept {
    const usize index = IndexOf(key);
    if (index == groups_.Size()) {
        return;
    }

    --groups_[index].components;
    if (groups_[index].components == 0) {
        (void)groups_.TryRemoveAt(index);
    }
}

uint32 TerrainLodGroups::ComponentCount(uint32 key) const noexcept {
    const usize index = IndexOf(key);
    return index == groups_.Size() ? 0 : groups_[index].components;
}

} // namespace rocks
