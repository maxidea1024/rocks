#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class TerrainChangeSink;
class TerrainComponent;
class World;

// component마다 칠할 수 있는 칠 layer의 목록이다(Docs/Design/Terrain 8.10.2절 — UE
// ULandscapeComponent::LayerAllowList). 칠 제한 TerrainPaintingRestriction::AllowList만 읽는다.

// layerInfo를 component에 칠해도 되는지다. TerrainComponent::layerAllowList에 있거나, 병합 결과에
// 이미 보이면 참이다.
ROCKS_TERRAINTOOLS_API bool IsTerrainLayerAllowed(const TerrainComponent& component,
                                                  const AssetId& layerInfo) noexcept;

// components의 목록에 layerInfo를 더하거나(isAllowed) 뺀다. 뺄 때는 edit layer layerGuid에 칠한
// 그 layer도 지우고 weight 병합을 예약한다. 다른 edit layer가 그 layer를 보이고 있으면 뺀 뒤에도
// 칠할 수 있다. 더할 때는 layerGuid를 보지 않는다.
//
// 목록은 편집(EditObjects, 출처 Tool)으로 바꾸고 weight는 sink가 기록하므로, 둘 다 열린
// Transaction 하나에 담긴다. 결과는 목록이 바뀐 component의 수다. 이미 그대로인 component의 목록은
// 건드리지 않는다. 오류:
// - null layerInfo, 이 지형의 것이 아닌 component InvalidArgument
// - 지형이나 layer가 없으면 NotFound, 고칠 수 없는 edit layer PermissionDenied
// - World의 다른 편집이 진행 중이면 Busy
// - 할당 실패 OutOfMemory, 필드 편집과 쓰기의 오류(Error 로그)
// 실패하면 일부만 바뀌었을 수 있으므로 부르는 쪽이 Transaction을 되돌린다.
//
// 사용 예:
//   auto changed = ChangeTerrainLayerAllowList(world, terrainGuid, components.View(), grass, true,
//                                              Guid{}, sink);
ROCKS_TERRAINTOOLS_API Result<usize>
ChangeTerrainLayerAllowList(World& world, const Guid& terrainGuid,
                            Span<const ObjectHandle> components, const AssetId& layerInfo,
                            bool isAllowed, const Guid& layerGuid,
                            TerrainChangeSink& sink) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
