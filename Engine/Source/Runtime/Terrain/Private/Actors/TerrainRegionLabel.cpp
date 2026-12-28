// 도구가 만든 region의 표시 이름(Docs/Design/Terrain 9.8.2절).
#include <Terrain/Actors/TerrainRegionLabel.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Text/StringBuilder.h>
#include <Terrain/TerrainAllocator.h>
#include <World/Actor.h>

namespace rocks {

namespace {

// 이름의 칸 부분이 들 자리다. 넘으면 할당한다.
constexpr usize RegionLabelSuffixBytes = 48;

} // namespace

Result<void> TerrainRegionLabel::Make(StringView terrainLabel, IntVec2 cell, String& out) noexcept {
    StringBuilder<RegionLabelSuffixBytes> suffix(TerrainAllocator());
    if (auto made = suffix.TryAppendFormat("Region_X{}_Y{}", cell.x, cell.y); !made) {
        return made;
    }

    if (terrainLabel.IsEmpty() ||
        terrainLabel.ByteCount() + 1 + suffix.View().ByteCount() > Actor::MaxLabelBytes) {
        return out.TryAssign(suffix.View());
    }

    StringBuilder<Actor::MaxLabelBytes> label(TerrainAllocator());
    if (auto made = label.TryAppendFormat("{}_{}", terrainLabel, suffix.View()); !made) {
        return made;
    }

    return out.TryAssign(label.View());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
