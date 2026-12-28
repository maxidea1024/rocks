#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks {

class TerrainWorldEdit;

// edit가 빌린 component들에 weight가 있는 칠 layer를 모은다(구멍 layer도 든다). isMerged면 모든
// edit layer를 병합한 weight, 아니면 layerGuid의 weight를 본다. 처음 만난 차례이고 겹치지 않는다.
// 오류: 할당 실패.
Result<void> CollectTerrainPaintedLayers(const TerrainWorldEdit& edit, const Guid& layerGuid,
                                         bool isMerged, Array<AssetId>& out) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
