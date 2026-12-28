#include <Renderer/TerrainVirtualTexture.h>

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Shared/TerrainRecordLayout.h>

// 지형을 가상 텍스처의 페이지에 그리는 규칙이다(Docs/Design/VirtualTexture 6.4절과 8.3절).
namespace rocks::render {

namespace {

// 두 위쪽이 이보다 나란하면 높이를 100 m 고쳐도 화면의 자리가 1.5 mm 안에서 같다.
constexpr double MinParallelCosine = 1.0 - 1e-10;

} // namespace

TerrainVirtualTextureLods TerrainVirtualTextureLodsOf(const TerrainRenderDesc& desc,
                                                      bool readsHeightPerPixel) noexcept {
    TerrainVirtualTextureLods lods;
    lods.last = static_cast<uint32>(desc.lastLodIndex);
    if (readsHeightPerPixel || desc.forcedLod != NoTerrainForcedLod) {
        lods.first = lods.last;
        return lods;
    }

    const uint32 coarser = desc.virtualTextureNumLods;
    lods.first = lods.last > coarser ? lods.last - coarser : 0;
    return lods;
}

double TerrainVirtualTextureDiameter(const TerrainRenderDesc& desc) noexcept {
    const Vec3d x = desc.localToWorld.TransformVector(Vec3d::UnitX());
    const Vec3d y = desc.localToWorld.TransformVector(Vec3d::UnitY());
    return desc.componentSizeQuads * platform::PlatformMath::Sqrt(Dot(x, x) + Dot(y, y));
}

bool CanReadTerrainHeightPerPixel(const TerrainRenderDesc& desc, const Vec3d& volumeUp) noexcept {
    if (desc.virtualTextureHeight == RenderTerrainVirtualTextureHeight::Mesh) {
        return false;
    }

    const Vec3d up = desc.localToWorld.TransformVector(Vec3d::UnitZ());
    const double length = platform::PlatformMath::Sqrt(Dot(up, up));
    return length > 0.0 && math::Abs(Dot(up, volumeUp)) >= length * MinParallelCosine;
}

uint32 PackTerrainFixedLod(uint32 lod, RenderTerrainVirtualTextureHeight height) noexcept {
    ROCKS_ASSERT(lod <= TerrainFixedLodMask);
    switch (height) {
    case RenderTerrainVirtualTextureHeight::Mesh:
        return lod;
    case RenderTerrainVirtualTextureHeight::PixelBilinear:
        return lod | TerrainFixedLodPixelBilinear;
    case RenderTerrainVirtualTextureHeight::PixelTriangle:
        return lod | TerrainFixedLodPixelTriangle;
    }

    return lod;
}

TerrainVirtualTextureEditArea
TerrainVirtualTextureEditAreaOf(const TerrainRenderDesc& desc,
                                const RenderTerrainVirtualTextureEdit& edit,
                                bool readsHeightPerPixel, double lowest, double highest) noexcept {
    TerrainVirtualTextureEditArea area;
    // 필터가 옆 칸까지 읽는다.
    double reach = 1.0;
    if (edit.movesSurface && !readsHeightPerPixel) {
        const TerrainVirtualTextureLods lods = TerrainVirtualTextureLodsOf(desc, false);
        // LOD L의 격자 한 칸은 2^(L + 1)칸을 넘지 않고, 정점 하나가 움직이면 격자 두 칸까지 바뀐다.
        if (lods.first > 0) {
            reach = static_cast<double>(uint64{1} << (lods.first + 2));
        }

        // 더 거친 LOD는 물체가 페이지에서 작을 때만 고른다. 그 거리는 페이지 폭의 2^(lodBias + 2) x
        // 칸의 대각선 / component의 지름을 넘지 않고, 뒤의 둘을 나누면 1 / 칸 수다. 대각선으로
        // 재므로 지형이 볼륨에서 어느 쪽으로 돌아 있어도 모자라지 않는다.
        if (lods.first < lods.last) {
            area.pageMargin = platform::PlatformMath::Pow(
                                  2.0f, static_cast<float>(desc.virtualTexture.lodBias) + 2.0f) /
                              static_cast<float>(desc.componentSizeQuads);
        }
    }

    const double quads = desc.componentSizeQuads;
    const Vec3d low(math::Max(edit.min.x - reach, 0.0), math::Max(edit.min.y - reach, 0.0), lowest);
    const Vec3d high(math::Min(edit.max.x + reach, quads), math::Min(edit.max.y + reach, quads),
                     highest);
    area.box = Box<double>::Empty();
    for (uint32 corner = 0; corner < 8; ++corner) {
        area.box = area.box.ExpandedToInclude(desc.localToWorld.TransformPoint(
            Vec3d((corner & 1u) != 0 ? high.x : low.x, (corner & 2u) != 0 ? high.y : low.y,
                  (corner & 4u) != 0 ? high.z : low.z)));
    }

    return area;
}

} // namespace rocks::render
