#include <Renderer/TerrainVoxels.h>

#include <Core/Math/MathUtility.h>
#include <Renderer/RenderTerrainTable.h>
#include <Renderer/TerrainLod.h>

// 지형 voxel LOD와 점유다(Docs/Design/Renderer 45.2.12절 TNR1d3b).
namespace rocks::render {

namespace {

// LOD 그룹 하나의 voxel LOD 입력이다.
struct TerrainVoxelGroup {
    double quadSize = 0.0;
    uint32 lastLod = 0;
    bool found = false;
};

// 변환의 local x·y 축 길이 가운데 작은 값(cm — 칸 한 변)이다.
double TerrainQuadSize(const Mat4d& localToWorld) noexcept {
    const double* m = localToWorld.m;
    const double x = m[0] * m[0] + m[1] * m[1] + m[2] * m[2];
    const double y = m[4] * m[4] + m[5] * m[5] + m[6] * m[6];
    return math::Sqrt(math::Min(x, y));
}

// local 상자를 world 축 정렬 상자로 옮긴다.
VoxelBounds TransformTerrainBox(const Mat4d& localToWorld, const Vec3d& min,
                                const Vec3d& max) noexcept {
    const double lower[3] = {min.x, min.y, min.z};
    const double upper[3] = {max.x, max.y, max.z};
    double worldMin[3] = {};
    double worldMax[3] = {};
    for (uint32 axis = 0; axis < 3; ++axis) {
        worldMin[axis] = localToWorld.m[12 + axis];
        worldMax[axis] = localToWorld.m[12 + axis];
        for (uint32 row = 0; row < 3; ++row) {
            const double a = lower[row] * localToWorld.m[row * 4 + axis];
            const double b = upper[row] * localToWorld.m[row * 4 + axis];
            worldMin[axis] += math::Min(a, b);
            worldMax[axis] += math::Max(a, b);
        }
    }

    return VoxelBounds{Vec3d(worldMin[0], worldMin[1], worldMin[2]),
                       Vec3d(worldMax[0], worldMax[1], worldMax[2])};
}

// 페이지 번호로 바꾼 뒤 창 [0, side)로 자른 범위다(first > last면 창 밖이다).
struct TerrainPageRange {
    int32 first = 0;
    int32 last = -1;
};

TerrainPageRange ClampPageRange(double min, double max, double pageSize, int32 origin,
                                int32 side) noexcept {
    // 창에서 아주 먼 좌표도 int32로 넘치지 않게 double에서 자른다.
    const double first = math::Floor(min / pageSize) - origin;
    const double last = math::Floor(max / pageSize) - origin;
    if (!(first <= last) || first >= side || last < 0.0) {
        return {};
    }

    return TerrainPageRange{static_cast<int32>(math::Max(first, 0.0)),
                            static_cast<int32>(math::Min(last, static_cast<double>(side - 1)))};
}

} // namespace

uint32 TerrainVoxelLod(double voxelSize, double quadSize, uint32 lastLod) noexcept {
    if (!(quadSize > 0.0)) {
        return lastLod;
    }

    uint32 lod = 0;
    double next = quadSize * 2.0;
    while (lod < lastLod && next <= voxelSize) {
        ++lod;
        next *= 2.0;
    }

    return lod;
}

Result<void> FillTerrainVoxelLods(const RenderTerrainTable& table,
                                  const VoxelConeTracingSettings& settings, Allocator& scratch,
                                  Array<float>& out) noexcept {
    out.Clear();
    const usize cells = table.LodCellCount();
    Array<TerrainVoxelGroup> groups(scratch);
    if (auto sized = groups.TryResize(table.LodGroups().Size()); !sized) {
        return sized;
    }

    if (auto sized = out.TryResize(cells * settings.levels); !sized) {
        return sized;
    }

    for (float& cell : out) {
        cell = TerrainMissingLod;
    }

    for (uint32 row = 0; row < table.RowCount(); ++row) {
        if (table.LodCell(row) == NoTerrainLodCell) {
            continue;
        }

        const TerrainRenderDesc& desc = table.Desc(row);
        const uint32 lastLod = static_cast<uint32>(math::Max(desc.lastLodIndex, 0));
        TerrainVoxelGroup& group = groups[table.LodGroupOf(row)];
        if (!group.found) {
            group = TerrainVoxelGroup{TerrainQuadSize(desc.localToWorld), lastLod, true};
        } else {
            group.lastLod = math::Min(group.lastLod, lastLod);
        }
    }

    for (uint32 level = 0; level < settings.levels; ++level) {
        const double voxelSize = VoxelSizeOfLevel(settings, level);
        for (uint32 row = 0; row < table.RowCount(); ++row) {
            const uint32 cell = table.LodCell(row);
            if (cell == NoTerrainLodCell) {
                continue;
            }

            const TerrainVoxelGroup& group = groups[table.LodGroupOf(row)];
            out[level * cells + cell] =
                static_cast<float>(TerrainVoxelLod(voxelSize, group.quadSize, group.lastLod));
        }
    }

    return Result<void>::Success();
}

Result<void> AppendTerrainVoxelBounds(const TerrainRenderDesc& desc, uint32 lod,
                                      Array<VoxelBounds>& out) noexcept {
    const int32 side = static_cast<int32>(TerrainHeightBlocksPerSide(desc.componentSizeQuads));
    if (desc.heightBlocks.IsEmpty() ||
        desc.heightBlocks.Size() != TerrainHeightBlockCount(desc.componentSizeQuads)) {
        return out.TryPushBack(VoxelBounds{desc.bounds.origin - desc.bounds.boxExtent,
                                           desc.bounds.origin + desc.bounds.boxExtent});
    }

    // 상자 하나가 합치는 묶음 수와, 그 밖에서 높이를 읽을 수 있는 묶음 수다. LOD L의 한 점은 그
    // 점에서 2^(L + 1) − 1칸 안의 texel만 읽는다(정점 texel 평균 폭 + subsection에 맞춘 늘어남).
    constexpr int32 BlockQuads = static_cast<int32>(TerrainHeightBlockQuads);
    const int32 lodQuads = 1 << lod;
    const int32 merged = math::Max(1, lodQuads / BlockQuads);
    const int32 reach = lod == 0 ? 0 : (lodQuads * 2 - 1 + BlockQuads - 1) / BlockQuads;
    const int32 quads = static_cast<int32>(desc.componentSizeQuads);
    for (int32 y = 0; y < side; y += merged) {
        for (int32 x = 0; x < side; x += merged) {
            const int32 firstX = math::Max(x - reach, 0);
            const int32 firstY = math::Max(y - reach, 0);
            const int32 lastX = math::Min(x + merged - 1 + reach, side - 1);
            const int32 lastY = math::Min(y + merged - 1 + reach, side - 1);
            Vec2 range = desc.heightBlocks[static_cast<usize>(firstY * side + firstX)];
            for (int32 blockY = firstY; blockY <= lastY; ++blockY) {
                for (int32 blockX = firstX; blockX <= lastX; ++blockX) {
                    const Vec2& block =
                        desc.heightBlocks[static_cast<usize>(blockY * side + blockX)];
                    range.x = math::Min(range.x, block.x);
                    range.y = math::Max(range.y, block.y);
                }
            }

            const Vec3d min(x * BlockQuads, y * BlockQuads, range.x);
            const Vec3d max(math::Min((x + merged) * BlockQuads, quads),
                            math::Min((y + merged) * BlockQuads, quads), range.y);
            if (auto pushed = out.TryPushBack(TransformTerrainBox(desc.localToWorld, min, max));
                !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

void MarkTerrainVoxelPages(const VoxelConeTracingSettings& settings, uint32 level,
                           const IntVec3& windowOrigin, Span<const VoxelBounds> bounds,
                           Span<uint8> levelPages) noexcept {
    const int32 side = static_cast<int32>(settings.pagesPerAxis);
    if (levelPages.Size() != static_cast<usize>(side) * side * side) {
        return;
    }

    const double pageSize = VoxelPageSizeOfLevel(settings, level);
    for (const VoxelBounds& box : bounds) {
        const TerrainPageRange xs =
            ClampPageRange(box.min.x, box.max.x, pageSize, windowOrigin.x, side);
        const TerrainPageRange ys =
            ClampPageRange(box.min.y, box.max.y, pageSize, windowOrigin.y, side);
        const TerrainPageRange zs =
            ClampPageRange(box.min.z, box.max.z, pageSize, windowOrigin.z, side);
        for (int32 z = zs.first; z <= zs.last; ++z) {
            for (int32 y = ys.first; y <= ys.last; ++y) {
                for (int32 x = xs.first; x <= xs.last; ++x) {
                    levelPages[static_cast<usize>((z * side + y) * side + x)] = 1;
                }
            }
        }
    }
}

} // namespace rocks::render
