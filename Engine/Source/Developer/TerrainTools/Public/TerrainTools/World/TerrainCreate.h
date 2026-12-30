#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <TerrainTools/World/TerrainCreateParams.h>

namespace rocks {

class TerrainChangeSink;
class World;

// 새 지형을 만든다(Docs/Design/Terrain 8.5절 TN2d3 — UE 새 지형 화면 OnCreateButtonClicked·
// ALandscapeProxy::Import·ALandscape::CreateDefaultLayer). 지형 주인(Terrain) 하나에 한 변
// sizing.componentCountX·Y개 component(칸마다 같은 sectionBase의 TerrainCollisionComponent 짝 —
// 4.6절 5)와 기본 edit layer 하나("Layer" — TerrainStandardLayer, 보임·잠기지 않음·alpha 1)를
// 두고, 기본 layer 높이를 heights로, weight를 params.targetLayers의 weights로 채운 뒤 전체
// 병합(높이·weight)을 예약한다. 병합 처리는 에디터가 정한 시점에 한다(5.4절 — 높이를 병합하므로
// 충돌 데이터도 그때 채운다).
//
// 인자:
// - params: 크기·자리·Level·label·칠 layer 목록(TerrainCreateParams). Actor 위치는
// params.location에서
//   (−X·CSQ/2, −Y·CSQ/2, 0)을 회전·scale로 옮긴 자리다(지형 가운데가 location — UE Offset).
//   params.gridSizeInComponents가 0이 아니면 component는 칸마다 만든 region이 갖는다(9.8.3절).
// - heights: 지형 전체 정점 높이(행 우선, sizing.VertexCountX() × VertexCountY()개)이거나 비었다
//   (비면 모두 32768 — 로컬 0).
// - sink: 구조 함수 SpawnActor로 Actor를 만든다(에디터 sink는 한 생성 기록 — undo가 지형째
//   없앤다).
//
// 오류: 입력 오류(sizing.Validate 실패, 한 변 component 수가 min(256, ⌊8191 / component quad
// 수⌋)를 넘음, 0–256 밖의 격자 크기, heights 길이, 칠 layer weights의 길이·그 layerInfo가
// null이거나 겹침, 유한하지 않은 자리·단위가 아닌 회전·0 scale, None이거나 겹치는 칠 layer 이름,
// 너무 긴 label — 256 상한은 Validate가 먼저 본다)는 InvalidArgument와 Warning이고 아무것도 만들지
// 않는다. 이름 pool 없음(NotReady)·지형 색인 없음(NotFound)·GUID·할당·Spawn·준비 실패는 원인
// Error와 그 오류이고 Actor를 남기지 않는다. 색인이 주인과 모든 component를 받지 못하면(등록 hook
// 거부) Error와 InvalidArgument이고 Actor를 파괴 요청한다. 병합 예약 실패는 Error와 그 오류이고
// Actor는 남는다(호출자가 Transaction을 Cancel한다).
//
// 사용 예:
//   TerrainCreateParams params;
//   params.sizing.componentCountX = 2;
//   params.sizing.componentCountY = 2;
//   TerrainDiscardChangeSink sink;
//   auto terrain = CreateTerrain(world, params, Span<const uint16>(), sink);
//
// 수명: params.targetLayers·heights·sink는 호출 동안만 쓴다. 돌려준 handle은 World가 소유한다.
ROCKS_TERRAINTOOLS_API Result<ObjectHandle> CreateTerrain(World& world,
                                                          const TerrainCreateParams& params,
                                                          Span<const uint16> heights,
                                                          TerrainChangeSink& sink) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
