// 붓이 놓이는 지형의 자리(Docs/Design/Terrain 8.9.4절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/MathUtility.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/World/TerrainBrushSpace.h>

namespace rocks {

Optional<TerrainBrushSpace> TerrainBrushSpace::Of(TerrainWorldSubsystem& subsystem,
                                                  const Guid& terrainGuid) noexcept {
    const Optional<Transform> toWorld = subsystem.TerrainToWorld(terrainGuid);
    const TerrainInfo* info = subsystem.FindInfo(terrainGuid);
    IntVec2 first;
    IntVec2 last;
    if (info == nullptr || !toWorld.HasValue() || !info->ComponentBounds(first, last)) {
        return NullOpt;
    }

    TerrainBrushSpace space;
    space.info = info;
    space.toWorld = *toWorld;
    space.quads = info->ComponentSizeQuads();
    // 등록이 좌표를 int32 안으로 지킨다.
    space.extent = IntRect(IntVec2(first.x * space.quads, first.y * space.quads),
                           IntVec2((last.x + 1) * space.quads + 1, (last.y + 1) * space.quads + 1));
    return space;
}

double TerrainBrushSpace::VertexSpacing() const noexcept {
    return math::Abs(toWorld.scale.x);
}

Optional<TerrainFileSize> TerrainBrushSpace::VertexSize() const noexcept {
    const int64 width = static_cast<int64>(extent.max.x) - extent.min.x;
    const int64 height = static_cast<int64>(extent.max.y) - extent.min.y;
    if (width > TerrainFileSize::MaxSide || height > TerrainFileSize::MaxSide) {
        return NullOpt;
    }

    return TerrainFileSize{.width = static_cast<int32>(width),
                           .height = static_cast<int32>(height)};
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
