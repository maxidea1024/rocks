// 지형 격자 한 칸 Actor(Docs/Design/Terrain 2.2절 TN2b 세부 — UE ALandscapeStreamingProxy).
#include <Terrain/Actors/TerrainRegion.generated.h>

namespace rocks {

TerrainRegion::TerrainRegion(Allocator& allocator) noexcept
    : TerrainProxy(allocator), terrain(allocator), overriddenSharedProperties(allocator) {
}

TerrainRegion::~TerrainRegion() noexcept = default;

} // namespace rocks
