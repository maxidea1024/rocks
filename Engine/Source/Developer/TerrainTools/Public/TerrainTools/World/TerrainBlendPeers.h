#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks {

class TerrainInfo;
class TerrainPaintLayerSource;

// 지형의 칠 layer 가운데 layerInfo와 같은 섞기 묶음인 다른 layer를 목록 순서로 out에 담는다(먼저
// 비운다. Docs/Design/Terrain 8.10.2절 — UE ALandscape::GetTargetLayerBlendGroups). 묶음은 섞기
// 방식과 묶음 이름이 같은 것이다. layerInfo가 구멍 layer이거나 섞기 방식이 None이면 묶음이 없다.
// 섞기 값을 읽지 못한 layer는 Warning을 남기고 뺀다. 오류: 할당 실패(out은 빈다).
//
// 사용 예:
//   Array<AssetId> peers(TerrainAllocator());
//   auto found = CollectTerrainBlendPeers(*info, paintLayers, grass, peers);
//   auto kept = stroke.SetPeers(peers.View());
ROCKS_TERRAINTOOLS_API Result<void> CollectTerrainBlendPeers(const TerrainInfo& info,
                                                             TerrainPaintLayerSource& source,
                                                             const AssetId& layerInfo,
                                                             Array<AssetId>& out) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
