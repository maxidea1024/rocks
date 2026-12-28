#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Optional.h>
#include <TerrainEditor/Tools/TerrainRegionToolValues.h>
#include <TerrainTools/Region/TerrainRegionBox.h>
#include <TerrainTools/Region/TerrainRegionHeightFit.h>

namespace rocks {

class TerrainToolDocument;

// 도구 설정에서 읽은 Copy/Paste 도구의 지금 값이다(Docs/Design/Terrain 8.9.7절).
//
// 사용 예:
//   const Optional<TerrainRegionToolState> state = TerrainRegionToolState::Read(document);
//   if (state && state->isPlaced) { ... state->box ... }
struct TerrainRegionToolState {
    // 상자 크기의 최소(cm)다. 0에 가까우면 gizmo로 다시 키울 수 없다.
    static constexpr double MinSize = 1.0;

    // 높이는 늘 MinSize 이상이다. 놓지 않았으면 쓰지 않는다.
    TerrainRegionBox box;
    TerrainRegionHeightFit heights;
    TerrainRegionToolValues values;
    // 상자를 놓았는지다.
    bool isPlaced = false;

    // 문서를 읽지 못하면 Error 로그를 남기고 빈 값이다.
    static Optional<TerrainRegionToolState> Read(const TerrainToolDocument& document) noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
