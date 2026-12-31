#include "TerrainRayReference.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Shared/RaySceneLayout.h>

namespace sandbox {

using namespace rocks;

namespace {

// component 하나를 LOD의 삼각형으로 편다. 높이는 heightmap의 그 mip에서 읽는다.
bool BuildTerrainRayReference(uint32 cx, uint32 cy, uint32 lod, RayTestMesh& out) noexcept {
    SystemAllocator allocator;
    Array<uint8> pixels(allocator);
    if (!FillTerrainSceneHeightmap(cx, cy, pixels)) {
        return false;
    }

    const uint32 side = (TerrainSceneSubsectionQuads + 1) >> lod;
    const uint32 width = side * TerrainSceneSubsections;
    usize mipBytes = 0;
    for (uint32 mip = 0; mip < lod; ++mip) {
        const usize mipWidth = width << (lod - mip);
        mipBytes += mipWidth * mipWidth * 4;
    }

    const double spacing = static_cast<double>(TerrainSceneSubsectionQuads) / (side - 1);
    for (uint32 y = 0; y < width; ++y) {
        for (uint32 x = 0; x < width; ++x) {
            const uint8* const texel = pixels.Data() + mipBytes + (usize{y} * width + x) * 4;
            const double height = ((texel[2] << 8) + texel[1] - 32768.0) / 128.0;
            const double px = x / side * TerrainSceneSubsectionQuads + x % side * spacing;
            const double py = y / side * TerrainSceneSubsectionQuads + y % side * spacing;
            if (!out.positions.TryPushBack(Vec3(static_cast<float>(px), static_cast<float>(py),
                                                static_cast<float>(height)))) {
                return false;
            }
        }
    }

    for (uint32 y = 0; y + 1 < width; ++y) {
        for (uint32 x = 0; x + 1 < width; ++x) {
            // subsection 사이의 정점은 같은 자리에 둘이라 사각형이 없다.
            if ((x + 1) % side == 0 || (y + 1) % side == 0) {
                continue;
            }

            const uint32 i00 = y * width + x;
            const uint32 i11 = i00 + width + 1;
            const uint32 corners[] = {i00, i11, i00 + 1, i00, i00 + width, i11};
            if (!out.indices.TryAppend(Span<const uint32>(corners))) {
                return false;
            }
        }
    }

    const render::RenderMeshSection section{0, static_cast<uint32>(out.indices.Size())};
    return out.sections.TryPushBack(section).IsOk();
}

} // namespace

TerrainRayReference::TerrainRayReference(Allocator& allocator) noexcept
    : meshes_{RayTestMesh(allocator), RayTestMesh(allocator), RayTestMesh(allocator),
              RayTestMesh(allocator)} {
}

bool TerrainRayReference::Build(uint32 lod) noexcept {
    for (uint32 index = 0; index < Components; ++index) {
        const uint32 cx = index % TerrainSceneComponentGrid;
        const uint32 cy = index / TerrainSceneComponentGrid;
        if (!BuildTerrainRayReference(cx, cy, lod, meshes_[index])) {
            return false;
        }

        instances_[index].mesh = &meshes_[index];
        instances_[index].localToWorld =
            TerrainSceneDesc(cx, cy, render::RenderHandle{}, {}, {}).localToWorld;
        instances_[index].sectionFlags[0] = render::RayGeometryCastShadow;
    }

    return true;
}

RayTestHit TerrainRayReference::Trace(const Vec3d& start, const Vec3d& direction) const noexcept {
    RayTestRay ray;
    ray.start = start;
    ray.direction = direction.NormalizedOr(Vec3d(1.0, 0.0, 0.0));
    ray.maximum = 1.0e5;
    ray.mask = render::RayMaskOpaque;
    return TraceRayTestScene(instances_, ray);
}

Vec2d TerrainRayReference::GridOf(const Vec3d& world) noexcept {
    const Vec3d grid = (world - TerrainSceneOrigin) / TerrainSceneQuadSize;
    return Vec2d(grid.x, grid.y);
}

} // namespace sandbox
