#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Terrain/World/TerrainHeightsArea.h>
#include <Terrain/World/TerrainHeightsChangeKind.h>

namespace rocks {

// 지형 하나의 바닥(높이나 구멍)이 바뀐 알림이다(Docs/Design/Terrain 6.7절 — UE
// MarkAreaForSnapFoliageInstances와 SnapFoliageInstances). 받는 법은
// TerrainWorldSubsystem::OnHeightsChanged에 있다.
//
// - terrainGuid: 바뀐 지형이다.
// - kind: 알림이 온 때다. 고친 것이 undo에 드는지가 이것으로 정해진다.
// - areas: 바뀐 component마다 하나인 정점 사각형이다. 비어 있지 않다. 알림 동안만 유효하다.
//
// 에디터 데이터 빌드에만 있다.
struct TerrainHeightsChange {
    Guid terrainGuid{};
    TerrainHeightsChangeKind kind = TerrainHeightsChangeKind::Unrecorded;
    Span<const TerrainHeightsArea> areas{};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
