#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Result.h>
#include <TerrainTools/World/TerrainEditLayerRefusal.h>

namespace rocks {

class World;

// 도구가 지형의 edit layer 하나를 고칠 수 있는지 본다(Docs/Design/Terrain 8.9.2절 — UE
// FEdModeLandscape::CanEditLayer와 같은 순서: 숨김, 잠김, spline 전용, 도구로 못 고치는 종류).
// 까닭이 여럿이면 앞의 것을 준다.
//
// 사용 예:
//   auto refusal = CheckTerrainToolLayer(world, terrainGuid, layerGuid);
//   const bool canSculpt = refusal && refusal.Value() == TerrainEditLayerRefusal::None;
//
// 오류: 지형, 주인 Actor, 그 GUID의 layer가 없으면 NotFound, layer를 읽지 못하면 그 오류다. 게임
// 스레드 전용이다.
ROCKS_TERRAINTOOLS_API Result<TerrainEditLayerRefusal>
CheckTerrainToolLayer(World& world, const Guid& terrainGuid, const Guid& layerGuid) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
