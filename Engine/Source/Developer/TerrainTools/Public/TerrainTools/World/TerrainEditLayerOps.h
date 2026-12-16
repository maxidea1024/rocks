#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <Terrain/EditLayers/TerrainToolTargetType.h>
#include <TerrainTools/World/TerrainEditLayerRefusal.h>

namespace rocks {

class World;

// edit layer 목록·속성 조작이다(Docs/Design/Terrain 5.5절 TN2d2 세부 — UE ALandscape·
// ULandscapeEditLayerBase의 조작 API와 Landscape 편집 모드 메뉴 규칙). 지형 주인(Terrain)의
// editLayers와 layer 객체 필드를 EditObjects(출처 Tool)로 바꿔 열린 Transaction이 기록하게 한다.
//
// 공통 규칙:
// - terrain은 World에 놓인 Terrain(지형 주인) handle이고, layer는 GUID로 가리킨다(번호는
//   Transaction 사이에 바뀐다). 주인이 아니면 World::With의 오류(TypeMismatch·StaleHandle), 없는
//   GUID는 NotFound, editLayers의 null 항목은 InvalidArgument와 Error 로그다.
// - 질의 함수(Can*)는 메뉴 규칙의 거부 값만 내고 로그를 남기지 않는다. 바꾸지 않는다.
// - 조작 함수는 같은 거부 값이면 InvalidArgument와 Warning 하나(UE 이유 글 — 5.5절 표)를 남기고
//   아무것도 바꾸지 않는다. 거부 값이 없는 입력 오류(범위 밖·유한하지 않은 alpha, Reorder의 같은
//   자리·범위 밖 자리)는 InvalidArgument와 Error 로그다.
// - 조작 함수의 결과는 값이 바뀌었는지다(이미 그 값이면 쓰지 않고 거짓 — 예약도 없다). 쓰기는
//   EditObjects 하나라 그 진입 오류(다른 형 hook의 거부 Unsupported, 진행 중 InteractiveEdit·열린
//   편집 Busy)는 바꾸기 전에 난다. 실패하면 호출자(편집 모드 — TN6)가 Transaction을 Cancel한다.
// - 결과에 영향을 주는 조작(보이기·alpha·빼기 표지·Show Only·Show All·Reorder)은 바꾼 뒤
//   TerrainWorldSubsystem::RequestFullMerge(Heightmap·Weightmap)로 지형 전체 병합을 예약한다.
//   Rename·잠그기는 예약하지 않는다. 예약 실패는 그 오류이고(값은 이미 바뀌었다) Error 로그다.
// - 잠긴 layer: Inspector 편집은 TerrainEditLayer::CanEdit(출처 User)이 막는다. 조작 함수는 출처
//   Tool로 쓰고 이 메뉴 규칙을 스스로 본다(UE API도 잠금 hook을 거치지 않는다).
//
// 사용 예(메뉴 "Show Only Selected"):
//   TransactionScope scope(editing.History(), "Show Only Selected Layer");
//   if (auto shown = ShowOnlyTerrainEditLayer(world, terrain, selected); !shown) {
//       (void)scope.Cancel();
//   }
//
// 스레드: World 게임 스레드 전용이다. 에디터 데이터 빌드에만 있다.

// 지우기 메뉴 상태다(LastLayer·Locked — UE CanDeleteLayer).
ROCKS_TERRAINTOOLS_API Result<TerrainEditLayerRefusal>
CanDeleteTerrainEditLayer(World& world, ObjectHandle terrain, const Guid& layer) noexcept;

// 끌어 순서 바꾸기 상태다(옮기는 layer가 잠기면 Locked — UE 끌기 시작 조건).
ROCKS_TERRAINTOOLS_API Result<TerrainEditLayerRefusal>
CanReorderTerrainEditLayer(World& world, ObjectHandle terrain, const Guid& layer) noexcept;

// 이름 바꾸기 상태다(Locked, 그다음 newName과 같은 이름(대소문자 무시)인 layer가 있으면 —
// 자기 자신도 센다 — NameExists. UE CanRenameLayer·IsLayerNameUnique).
ROCKS_TERRAINTOOLS_API Result<TerrainEditLayerRefusal>
CanRenameTerrainEditLayer(World& world, ObjectHandle terrain, const Guid& layer,
                          Name newName) noexcept;

// 보임 바꾸기 상태다(Locked — UE CanToggleVisibility).
ROCKS_TERRAINTOOLS_API Result<TerrainEditLayerRefusal>
CanSetTerrainEditLayerVisibility(World& world, ObjectHandle terrain, const Guid& layer) noexcept;

// type 대상 alpha 바꾸기 상태다(AlphaUnsupported, 그다음 Locked — UE CanSetLayerAlpha 순서).
ROCKS_TERRAINTOOLS_API Result<TerrainEditLayerRefusal>
CanSetTerrainEditLayerAlpha(World& world, ObjectHandle terrain, const Guid& layer,
                            TerrainToolTargetType type) noexcept;

// layer를 바로 아래 layer로 합치기 상태다(NotEnoughLayers·FirstLayer·CannotCollapseTo·
// CannotBeCollapsedAway·TopLocked·BottomLocked 순 — UE CanCollapseLayer. brush 검사는 TN15).
ROCKS_TERRAINTOOLS_API Result<TerrainEditLayerRefusal>
CanCollapseTerrainEditLayer(World& world, ObjectHandle terrain, const Guid& layer) noexcept;

// 모든 layer를 첫 layer로 합치기 상태다(NotEnoughLayers·첫 layer의 CannotBeCollapsedAway·잠긴
// layer가 있으면 Locked — UE CanCollapseAllLayers).
ROCKS_TERRAINTOOLS_API Result<TerrainEditLayerRefusal>
CanCollapseAllTerrainEditLayers(World& world, ObjectHandle terrain) noexcept;

// layer를 editLayers의 newIndex 자리로 옮긴다(아래가 0번 — UE ReorderLayer). 사이 원소를 한 칸씩
// 미는 원소 쓰기라 할당하지 않는다. 편집 원천은 GUID로 이어 그대로다. 거부: Locked. 같은 자리·범위
// 밖 자리는 InvalidArgument와 Error다.
ROCKS_TERRAINTOOLS_API Result<bool> ReorderTerrainEditLayer(World& world, ObjectHandle terrain,
                                                            const Guid& layer,
                                                            usize newIndex) noexcept;

// layer 이름을 바꾼다(UE SetName). newName은 World 이름 pool의 토큰이다(None도 받는다 — UE와
// 같다). 거부: Locked, NameExists(같은 이름으로 바꾸기도 — UE 그대로).
ROCKS_TERRAINTOOLS_API Result<bool> RenameTerrainEditLayer(World& world, ObjectHandle terrain,
                                                           const Guid& layer,
                                                           Name newName) noexcept;

// layer 보임을 바꾼다(UE SetVisible). 거부: Locked.
ROCKS_TERRAINTOOLS_API Result<bool> SetTerrainEditLayerVisible(World& world, ObjectHandle terrain,
                                                               const Guid& layer,
                                                               bool visible) noexcept;

// layer 잠금을 바꾼다(UE SetLocked — 거부 없음).
ROCKS_TERRAINTOOLS_API Result<bool> SetTerrainEditLayerLocked(World& world, ObjectHandle terrain,
                                                              const Guid& layer,
                                                              bool locked) noexcept;

// type 대상 alpha를 바꾼다(UE SetAlphaForTargetType — Committed 편집만, 끌기는 편집 모드가
// InteractiveEdit로 한다). alpha는 TerrainEditLayer::AlphaRange(type) 안의 유한 값이어야
// 한다(자르지 않는다 — 어기면 InvalidArgument와 Error). 거부: AlphaUnsupported, Locked.
ROCKS_TERRAINTOOLS_API Result<bool> SetTerrainEditLayerAlpha(World& world, ObjectHandle terrain,
                                                             const Guid& layer,
                                                             TerrainToolTargetType type,
                                                             float alpha) noexcept;

// 칠 layer(layerInfo — 대표 에셋 id)를 이 edit layer에서 빼기로 섞을지 정한다(UE
// WeightmapLayerAllocationBlend — 거부 없음). subtractiveLayers의 asset id 정렬 자리에 넣거나
// 뺀다. null layerInfo는 InvalidArgument와 Error다.
ROCKS_TERRAINTOOLS_API Result<bool>
SetTerrainEditLayerSubtractive(World& world, ObjectHandle terrain, const Guid& layer,
                               const AssetId& layerInfo, bool subtractive) noexcept;

// layer만 보이고 나머지는 숨긴다(UE ShowOnlySelectedLayer — 잠긴 layer도 바꾼다, 거부 없음).
// 바뀌는 layer만 쓴다.
ROCKS_TERRAINTOOLS_API Result<bool> ShowOnlyTerrainEditLayer(World& world, ObjectHandle terrain,
                                                             const Guid& layer) noexcept;

// 모든 layer를 보인다(UE ShowAllLayers — 잠긴 layer도 바꾼다, 거부 없음).
ROCKS_TERRAINTOOLS_API Result<bool> ShowAllTerrainEditLayers(World& world,
                                                             ObjectHandle terrain) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
