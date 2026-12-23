#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Rect.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// changed(max는 들지 않는다)의 정점을 가진 component 가운데, 병합 결과나 고친 edit layer
// layerGuid에 layerInfo가 있거나 painted에 있는데 허용 목록에 없는 것의 목록에
// 더한다(Docs/Design/Terrain 8.10.2절). painted는 쓰기 전에 FindTerrainLayerPainted로 모은
// component다. 병합 결과만 보면 alpha가 0인 edit layer에 칠한 layer를, 쓴 뒤만 보면 한 번에 다 지운
// layer를 놓친다. 다 지운 뒤에도 다시 칠할 수 있게 하려고 칠 제한이 AllowList인 도구가 쓴 뒤,
// 병합하기 전에 부른다. 지형의 편집 묶음(TerrainWorldEdit)을 놓은 뒤여야 한다. 오류: 지형이 없으면
// NotFound, 할당 실패, 필드 편집의 오류.
Result<void> KeepTerrainLayerAllowed(World& world, const Guid& terrainGuid, const IntRect& changed,
                                     const Guid& layerGuid, const AssetId& layerInfo,
                                     Span<const ObjectHandle> painted) noexcept;

// rect(max는 들지 않는다)의 정점을 가진 component 가운데 edit layer layerGuid에 layerInfo의 평면이
// 있는 것을 out에 더한다. 편집 묶음을 열기 전에 부른다. 오류: 지형이 없으면 NotFound, 할당 실패.
Result<void> FindTerrainLayerPainted(World& world, const Guid& terrainGuid, const IntRect& rect,
                                     const Guid& layerGuid, const AssetId& layerInfo,
                                     Array<ObjectHandle>& out) noexcept;

// 지형의 모든 component의 허용 목록에서 from을 to로 바꾼다(8.10.4절 — 칠 layer를 지우거나 layer
// info를 바꿀 때). to가 null이면 뺀다. 목록에 from이 없는 component는 그대로다. 오류는
// KeepTerrainLayerAllowed와 같다.
Result<void> ReplaceTerrainLayerAllowed(World& world, const Guid& terrainGuid, const AssetId& from,
                                        const AssetId& to) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
