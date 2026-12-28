#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <TerrainTools/Paint/TerrainPaintingRestriction.h>

namespace rocks {

class World;

// components에서, restriction이 edit layer layerGuid에 칠 layer layerInfo를 칠하지 못하게 막는
// component를 뺀다(Docs/Design/Terrain 8.10.2절). 남은 것의 차례는 그대로다. 붓을 그릴 때 어디에
// 칠해지는지 알리는 데 쓴다. 칠하기 자체는 막힌 component를 스스로 건너뛰므로 먼저 부를 필요가
// 없다. 오류: 지형 component가 아니거나 사라진 handle은 World의 오류다. 그때 components는 일부만
// 걸러졌을 수 있다.
//
// 사용 예:
//   auto kept = KeepTerrainPaintable(world, layerGuid, grass, paint.restriction, components);
//   const bool canPaint = kept && !components.IsEmpty();
ROCKS_TERRAINTOOLS_API Result<void> KeepTerrainPaintable(World& world, const Guid& layerGuid,
                                                         const AssetId& layerInfo,
                                                         TerrainPaintingRestriction restriction,
                                                         Array<ObjectHandle>& components) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
