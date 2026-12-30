// Copy/Paste 도구 설정의 검사(Docs/Design/Terrain 8.9.7절).
#include <TerrainEditor/Tools/TerrainRegionToolValues.h>

namespace rocks {

namespace {

bool RegionKnowsPasteMode(TerrainPasteMode mode) noexcept {
    return mode <= TerrainPasteMode::Lower;
}

bool RegionKnowsSnap(TerrainRegionSnap snap) noexcept {
    return snap <= TerrainRegionSnap::Vertex;
}

} // namespace

bool TerrainRegionToolValues::IsValid() const noexcept {
    return RegionKnowsPasteMode(pasteMode) && RegionKnowsSnap(snap);
}

TerrainRegionToolValues TerrainRegionToolValues::Clamped() const noexcept {
    TerrainRegionToolValues clamped = *this;
    if (!RegionKnowsPasteMode(pasteMode)) {
        clamped.pasteMode = TerrainPasteMode::Both;
    }

    if (!RegionKnowsSnap(snap)) {
        clamped.snap = TerrainRegionSnap::None;
    }

    return clamped;
}

} // namespace rocks
