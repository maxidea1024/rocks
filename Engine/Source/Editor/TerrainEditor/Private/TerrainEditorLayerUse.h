#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

// 지형이 쓰는 칠 layer info를 보는 함수다(Docs/Design/Terrain 5.7절 TN2d4c1·14.7.1절). 병합
// 처리기(TerrainEditorMerge)가 weight 병합을 예약할지 정하는 데 쓴다.
namespace rocks {

class TerrainInfo;
class TerrainPaintLayerSource;
class World;

// info의 지형이 packages 중 하나를 칠 layer로 쓰는지다. 칠 layer 사용 테이블과 component의
// weightmap 배치를 함께 본다: 목록에서 뺀 layer도 칠이 남아 있으면 배치에 있다. packages가 비면 칠
// layer를 하나라도 쓰는지다("모름"). 오류: 할당 실패.
Result<bool> TerrainEditorUsesLayerInfo(World& world, const TerrainInfo& info,
                                        Span<const AssetId> packages) noexcept;

// 배치에 적힌 layer 이름이 지금 layer info의 이름과 다른 component가 있는지다. 레벨이 닫힌 동안
// layer info의 이름을 바꿨거나, 이름을 적기 전의 도구로 저장한 레벨이면 다르다. 읽지 못하는 layer
// info는 보지 않는다(맞출 이름을 모른다). 오류: 할당 실패.
Result<bool> TerrainEditorHasStaleLayerNames(World& world, const TerrainInfo& info,
                                             TerrainPaintLayerSource& paintLayers) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
