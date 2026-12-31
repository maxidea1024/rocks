#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <Terrain/EditLayers/TerrainToolTargetType.h>
#include <TerrainTools/World/TerrainEditLayerClearTargets.h>
#include <TerrainTools/World/TerrainEditLayerRefusal.h>

namespace rocks {

class TerrainChangeSink;
class TerrainPaintLayerSource;
class World;
struct TerrainSettings;

// edit layer 목록·속성 조작이다(Docs/Design/Terrain 5.5절 TN2d2 세부 — UE ALandscape·
// ULandscapeEditLayerBase의 조작 API와 Landscape 편집 모드 메뉴 규칙). 지형 주인(Terrain)의
// editLayers와 layer 객체 필드를 EditObjects(출처 Tool)로 바꿔 열린 Transaction이 기록하게 한다.
//
// 공통 규칙:
// - terrain은 World에 놓인 Terrain(지형 주인) handle이고, layer는 GUID로 가리킨다(번호는
//   Transaction 사이에 바뀐다). 주인이 아니면 World::With의 오류(TypeMismatch·StaleHandle), 없는
//   GUID는 NotFound다. editLayers의 null 항목(InvalidArgument)·읽을 수 없는 항목(그 읽기 오류)은
//   불변식 위반이라 Error 로그다.
// - 질의 함수(Can*)는 메뉴 규칙의 거부 값만 내고 로그를 남기지 않는다. 바꾸지 않는다.
// - 조작 함수는 같은 거부 값이면 InvalidArgument와 Warning 하나(UE 이유 글 — 5.5절 테이블)를 남기고
//   아무것도 바꾸지 않는다. 거부 값이 없는 입력 오류(범위 밖·유한하지 않은 alpha, Reorder의 같은
//   자리·범위 밖 자리)는 InvalidArgument와 Error 로그다.
// - 조작 함수의 결과는 값이 바뀌었는지다(이미 그 값이면 쓰지 않고 거짓 — 예약도 없다). 쓰기는
//   EditObjects 하나라 그 진입 오류(다른 형 hook의 거부 Unsupported, 진행 중 InteractiveEdit·열린
//   편집 Busy)는 바꾸기 전에 난다. 실패하면 호출자(편집 모드 — TN6)가 Transaction을 Cancel한다.
// - 결과에 영향을 주는 조작(보이기·alpha·빼기 마커·Show Only·Show All·Reorder)은 바꾼 뒤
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

// 만들기 메뉴 상태다(MaxLayersReached — layer 수가 settings.maxNumberOfLayers 이상, 그다음
// SingleLayerKindExists — 그 종류(IsA)인 첫 layer가 SupportsMultiple 거짓. UE CreateLayer·편집
// layer 목록 만들기 단추). kind가 등록되지 않았거나 TerrainEditLayer 파생이 아니거나 추상이면 로그
// 없이 InvalidArgument다.
ROCKS_TERRAINTOOLS_API Result<TerrainEditLayerRefusal>
CanCreateTerrainEditLayer(World& world, ObjectHandle terrain, TypeId kind,
                          const TerrainSettings& settings) noexcept;

// kind 종류의 edit layer를 맨 위(editLayers 끝)에 만들고 새 layer GUID를 돌려준다(UE CreateLayer —
// 5.5절 TN2d2a3). 이름은 UE GenerateUniqueLayerName이다: name이 None이 아니고 같은 이름(대소문자
// 무시)이 없으면 그대로, 아니면 base(None이면 "Layer", 아니면 name의 글)에 1부터 번호를 구분자
// 없이 붙인 첫 빈 이름("Layer1"·"Layer2"…). name이 비면(NullOpt) 종류의 DefaultName()을 받은 것과
// 같다(메뉴). 객체는 sink.CreateSubobject로 주인 아래 `<형 이름>_<n>`(n은 0부터 빈 첫 수)으로
// 만들고, component마다 중립 항목(높이 32768·평면 없음)을 sink에 Added(자리 = 끝, added null)로
// 기록한 뒤 넣고, 주인 editLayers 끝에 EditObjects(출처 Tool)로 잇는다. 병합 예약은 없다(새 layer는
// 결과를 바꾸지 않는다).
// 오류: 종류 입력 오류는 InvalidArgument와 Error, 거부는 InvalidArgument와 Warning(UE 이유 글),
// 진행 중 편집 Busy, 주인 타입 hook 거부 Unsupported와 Warning, 이름 pool 없음 NotReady와 Error,
// 편집 소스 묶음 열기·이미 새 GUID 항목이 있는 component(불변식 위반)는 Error와 그 오류다(모두
// 아무것도 바꾸지 않는다). 객체 만들기·sink 기록·항목 넣기·목록 넣기 실패는 원인을 적은 Error와
// 그 오류이고 넣은 항목을 빼고 객체를 없앤 뒤 돌려준다(기록은 남을 수 있어 호출자가 Transaction을
// Cancel한다). 예:
//   auto created = CreateTerrainEditLayer(world, terrain,
//                                         ObjectTypeIdOf<TerrainStandardLayer>(), Name{},
//                                         settings, sink);   // "Layer1"…
ROCKS_TERRAINTOOLS_API Result<Guid> CreateTerrainEditLayer(World& world, ObjectHandle terrain,
                                                           TypeId kind, const Optional<Name>& name,
                                                           const TerrainSettings& settings,
                                                           TerrainChangeSink& sink) noexcept;

// 지우기 메뉴 상태다(LastLayer·Locked — UE CanDeleteLayer).
ROCKS_TERRAINTOOLS_API Result<TerrainEditLayerRefusal>
CanDeleteTerrainEditLayer(World& world, ObjectHandle terrain, const Guid& layer) noexcept;

// layer를 지운다(UE DeleteLayer — 5.5절 TN2d2a3). component마다 그 항목 전체를 sink에
// Removed로 기록하고(기록 byte가 sink.SnapshotBudgetBytes()를 넘으면 기록이 모두 성공한 뒤
// Warning), 주인 editLayers에서 EditObjects(출처 Tool)로 뺀 뒤 항목을 빼고 sink.DestroySubobjects로
// layer 객체를 없앤다. 그다음 전체 병합(높이·weight)을 예약한다. 선택 layer 번호는 편집 모드(TN6)
// 몫이다.
// 오류: 거부(LastLayer·Locked)는 InvalidArgument와 Warning, 진행 중 편집 Busy, 주인 타입 hook 거부
// Unsupported와 Warning, 편집 소스 묶음 열기·그 GUID 항목이 없는 component는 Error와 그 오류, sink
// 기록·목록 빼기 실패는 원인을 적은 Error와 그 오류다(여기까지 아무것도 바꾸지 않는다 — 받은
// Removed 기록은 되돌려도 결과가 같다). 객체 없애기·병합 예약 실패는 Error와 그 오류이고 목록과
// 항목은 이미 바뀌었다(호출자가 Transaction을 Cancel한다). 예:
//   if (auto deleted = DeleteTerrainEditLayer(world, terrain, layerGuid, sink); !deleted) {
//       (void)scope.Cancel();
//   }
ROCKS_TERRAINTOOLS_API Result<void> DeleteTerrainEditLayer(World& world, ObjectHandle terrain,
                                                           const Guid& layer,
                                                           TerrainChangeSink& sink) noexcept;

// 끌어 순서 바꾸기 상태다(옮기는 layer가 잠기면 Locked — UE 끌기 시작 조건).
ROCKS_TERRAINTOOLS_API Result<TerrainEditLayerRefusal>
CanReorderTerrainEditLayer(World& world, ObjectHandle terrain, const Guid& layer) noexcept;

// 이름 바꾸기 상태다(Locked, 그다음 newName과 같은 이름(대소문자 무시)인 다른 layer가 있으면
// NameExists. UE CanRenameLayer·IsLayerNameUnique. UE는 자기 자신도 센다).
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
// CannotBeCollapsedAway·TopLocked·BottomLocked·TopHasBrushes·BottomHasBrushes 순 — UE
// CanCollapseLayer).
ROCKS_TERRAINTOOLS_API Result<TerrainEditLayerRefusal>
CanCollapseTerrainEditLayer(World& world, ObjectHandle terrain, const Guid& layer) noexcept;

// 모든 layer를 첫 layer로 합치기 상태다(NotEnoughLayers·첫 layer의 CannotBeCollapsedAway·잠긴
// layer가 있으면 Locked — UE CanCollapseAllLayers). 스크립트 brush의 결과가 없거나 낡았으면
// BrushesUpdating이다(18.9절).
ROCKS_TERRAINTOOLS_API Result<TerrainEditLayerRefusal>
CanCollapseAllTerrainEditLayers(World& world, ObjectHandle terrain) noexcept;

// layer를 editLayers의 newIndex 자리로 옮긴다(아래가 0번 — UE ReorderLayer). 사이 원소를 한 칸씩
// 미는 원소 쓰기라 할당하지 않는다. 편집 소스는 GUID로 이어 그대로다. 거부: Locked. 같은 자리·범위
// 밖 자리는 InvalidArgument와 Error다.
ROCKS_TERRAINTOOLS_API Result<bool> ReorderTerrainEditLayer(World& world, ObjectHandle terrain,
                                                            const Guid& layer,
                                                            usize newIndex) noexcept;

// layer 이름을 바꾼다(UE SetName). newName은 World 이름 pool의 토큰이다(None도 받는다 — UE와
// 같다). 대소문자만 바꿔도 바뀐 것이고, 글자까지 같으면 바뀌지 않는다. 거부: Locked, NameExists.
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

// 지우기 메뉴 상태다(UE CanEditLayer — Hidden, Locked, ReservedForSplines, EditingUnsupported
// 순. 대상 마커와 무관하다).
ROCKS_TERRAINTOOLS_API Result<TerrainEditLayerRefusal>
CanClearTerrainEditLayer(World& world, ObjectHandle terrain, const Guid& layer) noexcept;

// 칠 layer 하나 지우기 상태다(위 검사 뒤 null layerInfo면 NoLayerInfo — UE CanEditTargetLayer).
ROCKS_TERRAINTOOLS_API Result<TerrainEditLayerRefusal>
CanClearTerrainEditLayerPaintLayer(World& world, ObjectHandle terrain, const Guid& layer,
                                   const AssetId& layerInfo) noexcept;

// layer의 targets 데이터를 지형 전체 component에서 지운다(UE ClearEditLayer — 5.5절 TN2d2b1).
// Heightmap은 높이를 모두 32768로, Weightmap은 구멍 layer가 아닌 weight 평면을, Visibility는 구멍
// layer 평면을 뺀다(alpha 평면 포함, 다른 layer 보정 없음). 바뀌는 component마다 sink에 항목
// 바꿔 넣기(Removed 원래 항목, Added 지운 항목)를 기록한 뒤 바꾸고, 기록 byte가
// sink.SnapshotBudgetBytes()를 넘으면(기록이 모두 성공한 뒤) Warning이다. 바뀌면 전체
// 병합(높이·weight)을 예약한다.
// 오류: 빈·모르는 대상 마커는 InvalidArgument와 Error, 거부는 InvalidArgument와 Warning, 진행 중
// 편집 Busy, 편집 소스 묶음 열기 오류, 할당 실패 OutOfMemory, sink 기록 실패는 그 오류다(모두
// 아무것도 바꾸지 않는다). 바꾼 뒤 병합 예약 실패는 그 오류와 Error이고 바뀐 항목과 기록은
// 남는다(공통 규칙). 실패하면 호출자는 Transaction을 Cancel해 기록으로 되돌린다. 예:
//   auto cleared = ClearTerrainEditLayer(world, terrain, layerGuid,
//                                        TerrainEditLayerClearTargets::Heightmap, sink);
ROCKS_TERRAINTOOLS_API Result<bool> ClearTerrainEditLayer(World& world, ObjectHandle terrain,
                                                          const Guid& layer,
                                                          TerrainEditLayerClearTargets targets,
                                                          TerrainChangeSink& sink) noexcept;

// layer에서 칠 layer 하나(layerInfo — 구멍 layer도 된다)의 weight 평면을 지형 전체 component에서
// 뺀다(UE ClearPaintLayer). 기록·오류는 ClearTerrainEditLayer와 같고, 바뀌면 weight 병합만
// 예약한다. null layerInfo는 NoLayerInfo 거부다. 예:
//   auto cleared = ClearTerrainEditLayerPaintLayer(world, terrain, layerGuid, grass, sink);
ROCKS_TERRAINTOOLS_API Result<bool>
ClearTerrainEditLayerPaintLayer(World& world, ObjectHandle terrain, const Guid& layer,
                                const AssetId& layerInfo, TerrainChangeSink& sink) noexcept;

// layer에서 칠 layer 하나(layerInfo)의 weight를 지형 전체에서 255로 쓴다(UE FillLayer). 다른 칠
// layer와 칠 제한은 보지 않는다. 바뀌는 component마다 쓰기 전 평면을 sink에 기록한 뒤 바꾸고,
// 바뀌면 weight 병합을 예약한다. 이미 모두 255인 component는 건너뛴다. 결과는 바뀌었는지다. 오류는
// ClearTerrainEditLayerPaintLayer와 같다. 예:
//   auto filled = FillTerrainEditLayerPaintLayer(world, terrain, layerGuid, grass, sink);
ROCKS_TERRAINTOOLS_API Result<bool>
FillTerrainEditLayerPaintLayer(World& world, ObjectHandle terrain, const Guid& layer,
                               const AssetId& layerInfo, TerrainChangeSink& sink) noexcept;

// layer(i)를 바로 아래 layer(i−1)로 합친다(UE CollapseLayer — 5.5절 TN2d2b2). component마다 두
// layer만 보이게 켜서(숨김도) 섞은 높이와 칠 layer weight(최종 정규화 뒤 16 bit 값의 내림 8 bit —
// TerrainMerge::MergeIntermediateWeights)를 i−1 항목에 쓰고(있던 weight 평면은 제자리, 없던 칠
// layer는 0이 아닐 때 끝에 더하기, 모두 0인 평면 빼기 — UE SetAlphaData), i를 지운다. i−1의
// alpha·섞기 방식·빼기 마커는 그대로다(UE와 같다 — 1이 아닌 alpha는 합친 값에 한 번 더 곱해진다).
// 칠 layer 섞기 값은 paintLayers에서 찾는다(병합 처리와 같은 소스). paintLayers·sink는 호출 동안만
// 쓴다(붙잡지 않는다).
//
// 기록: component마다 i−1 바꿔 넣기(Removed 원래 항목·Added 결과), 그다음 component마다 i Removed.
// 기록 byte가 sink.SnapshotBudgetBytes()를 넘으면(기록이 모두 성공한 뒤) Warning이다. 그 뒤
// editLayers에서 i를 빼고(EditObjects — 출처 Tool), 항목을 맞바꾸고 i 항목을 빼고, sink 구조
// 함수로 i 객체를 없앤 뒤 전체 병합(높이·weight)을 예약한다.
//
// 오류: 없는 layer는 NotFound, 거부(CanCollapseTerrainEditLayer — 이유 글은 UE 그대로)는
// InvalidArgument와 Warning, 진행 중 편집은 Busy, 주인이 editLayers 바꾸기를 거부하면 Unsupported와
// Warning, 묶음 열기·불변식 위반(항목 없음, 묶음의 layer 순서가 지형 목록과 다름)·섞기 값 없음·병합
// 입력 오류·할당 실패·sink 기록 실패· editLayers 쓰기 실패는 그 오류와 원인 Error다(모두 아무것도
// 바꾸지 않는다). 목록을 바꾼 뒤의 실패(불변식 위반·객체 없애기·병합 예약)는 그 오류와 Error이고
// 바뀐 것과 기록은 남는다(호출자가 Transaction을 Cancel해 되돌린다). 예:
//   auto collapsed = CollapseTerrainEditLayer(world, terrain, upperGuid, paintLayers, sink);
ROCKS_TERRAINTOOLS_API Result<void> CollapseTerrainEditLayer(World& world, ObjectHandle terrain,
                                                             const Guid& layer,
                                                             TerrainPaintLayerSource& paintLayers,
                                                             TerrainChangeSink& sink) noexcept;

// 모든 layer를 첫 layer(0번)로 합친다(UE CollapseAllEditLayers — 5.5절 TN2d2b2). component마다 모든
// layer를 그 보임·alpha대로 최종 병합한 높이와 0이 아닌 최종 칠 layer weight(병합 처리와 같은 식 —
// 숨긴 layer 데이터는 버려진다)를 0번 항목으로 바꿔 넣고, 1번부터 끝까지 지운다. 0번의 height alpha
// 평면·보임·alpha·빼기 마커는 그대로다(UE와 같다 — 0번이 숨김이면 결과도 숨은 채다).
// paintLayers·sink는 호출 동안만 쓴다(붙잡지 않는다).
//
// 기록: component마다 0번 바꿔 넣기, 그다음 위 layer부터 layer마다 component마다 Removed(그때
// 자리). 예산 Warning·목록 빼기(EditObjects 한 번)·맞바꾸기·항목 빼기·객체 없애기(DestroySubobjects
// 한 번, 위 layer부터)·전체 병합 예약 순서와 오류는 CollapseTerrainEditLayer와 같다(거부는
// CanCollapseAllTerrainEditLayers — 잠김 글은 잠긴 layer 이름 목록). 예:
//   auto collapsed = CollapseAllTerrainEditLayers(world, terrain, paintLayers, sink);
ROCKS_TERRAINTOOLS_API Result<void>
CollapseAllTerrainEditLayers(World& world, ObjectHandle terrain,
                             TerrainPaintLayerSource& paintLayers,
                             TerrainChangeSink& sink) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
