// 지형 주인 Actor(Docs/Design/Terrain 2.2절 TN2b 세부 — UE ALandscape).
#include <Terrain/Actors/Terrain.generated.h>

#include <Base/Compiler.h>

namespace rocks {

Terrain::Terrain(Allocator& allocator) noexcept
    : TerrainProxy(allocator)
#if ROCKS_WITH_EDITOR_DATA
      ,
      editLayers(allocator), targetLayerCustomOrder(allocator)
#endif
{
    SetDefaultSpatiallyLoaded(false);
}

Terrain::~Terrain() noexcept = default;

} // namespace rocks
