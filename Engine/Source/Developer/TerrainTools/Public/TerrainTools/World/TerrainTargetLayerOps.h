#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <TerrainTools/World/TerrainCreateTargetLayer.h>
#include <TerrainTools/World/TerrainTargetLayerOrdering.h>
#include <TerrainTools/World/TerrainTargetLayerRefusal.h>

namespace rocks {

class TerrainChangeSink;
class World;

// 지형의 칠 layer 목록(주인 Terrain의 targetLayers) 조작이다(Docs/Design/Terrain 8.10.4절 — UE
// Target Layers 목록과 ULandscapeInfo::DeleteLayer·ReplaceLayer).
//
// 공통 규칙:
// - terrain은 World에 놓인 지형 주인(Terrain)의 handle이다. 아니면 World::With의 오류다. 목록에
//   없는 이름은 NotFound다.
// - 목록과 표시는 EditObjects(출처 Tool)로 바꾸고 weight는 sink가 기록하므로, 모두 열린 Transaction
//   하나에 담긴다. 실패하면 일부만 바뀌었을 수 있으므로 부르는 쪽이 Transaction을 되돌린다.
// - 거부 값(TerrainTargetLayerRefusal)이 있는 입력은 InvalidArgument와 Warning 하나이고 아무것도
//   바꾸지 않는다. World의 다른 편집이 진행 중이면 Busy, 지형 타입이 목록 바꾸기를 막으면
//   Unsupported다. 이 셋은 칠을 건드리기 전에 본다.
// - 스트리밍으로 내려간 구역의 component는 보지 않는다. 그 칠은 옛 layer info로 남는다(UE와 같다).
// - weight를 바꾸는 조작은 모든 edit layer에 미친다. 숨기거나 잠근 edit layer도 바꾼다(UE). 바뀌면
//   지형 전체의 weight 병합을 예약한다.
//
// 사용 예:
//   TransactionScope scope(history, "Delete Layer");
//   if (auto removed = RemoveTerrainTargetLayer(world, terrain, grass, sink); !removed) {
//       (void)scope.Cancel();
//   }
//
// 스레드: World 게임 스레드 전용이다. 에디터 데이터 빌드에만 있다.

// text를 칠 layer 이름으로 쓸 수 있는지다. 이름을 pool에 넣지 않으므로 글자를 칠 때마다 불러도
// 된다. current는 이름을 바꾸는 layer다 — 그 이름 그대로(대소문자만 바꾸는 것 포함)는 받는다. 새
// layer면 Name{}이다. 오류: World에 이름 pool이 없으면 NotFound, UTF-8이 아닌 text는
// NamePool::TryFind의 오류.
ROCKS_TERRAINTOOLS_API Result<TerrainTargetLayerRefusal>
CheckTerrainTargetLayerName(World& world, ObjectHandle terrain, StringView text,
                            Name current) noexcept;

// layerInfo를 name의 layer info로 쓸 수 있는지다(null은 늘 된다). SetTerrainTargetLayerInfo가
// 거부하는 까닭과 같다. 오류: 목록에 없는 이름은 NotFound, 할당 실패.
ROCKS_TERRAINTOOLS_API Result<TerrainTargetLayerRefusal>
CheckTerrainTargetLayerInfo(World& world, ObjectHandle terrain, Name name,
                            const AssetId& layerInfo) noexcept;

// 새 칠 layer의 기본 이름이다. `Layer_<수>`이고 수는 목록의 개수부터 안 쓰는 첫 수다(UE
// GenerateUniqueTargetLayerName). 오류: 이름 pool이 없으면 NotFound, 할당 실패.
ROCKS_TERRAINTOOLS_API Result<Name> MakeTerrainTargetLayerName(World& world,
                                                               ObjectHandle terrain) noexcept;

// layers를 목록 끝에 받은 순서로 더한다. layerInfo는 null이어도 된다(이름만 있는 layer). layers가
// 비면 아무것도 하지 않는다. 거부: 빈 이름, 구멍 layer의 이름이나 layer info, 이미 있거나 layers
// 안에서 겹치는 이름과 layer info.
//
// 사용 예(머티리얼의 layer 이름으로):
//   const TerrainCreateTargetLayer made[] = {{grassName, AssetId{}}, {rockName, AssetId{}}};
//   auto added = AddTerrainTargetLayers(world, terrain, made);
ROCKS_TERRAINTOOLS_API Result<void>
AddTerrainTargetLayers(World& world, ObjectHandle terrain,
                       Span<const TerrainCreateTargetLayer> layers) noexcept;

// 목록에서 name을 빼고 그 layer info의 칠을 모두 지운다: 모든 edit layer의 weight 평면, 빼기 표시,
// component의 허용 목록. 다른 칠 layer가 같은 layer info를 쓰면 목록에서만 뺀다. 거부: 구멍 layer의
// 이름.
ROCKS_TERRAINTOOLS_API Result<void> RemoveTerrainTargetLayer(World& world, ObjectHandle terrain,
                                                             Name name,
                                                             TerrainChangeSink& sink) noexcept;

// name의 layer info를 layerInfo로 바꾼다. 결과는 바뀌었는지다.
//
// - 옛 layer info의 칠은 새 layer info로 옮긴다: weight 평면, 빼기 표시, 허용 목록. 옮길 자리에
// 이미
//   새 layer info의 평면이 있으면 두 weight를 더해 255에서 자른다(UE ReplaceLayer). 그 평면의
//   alpha는 그대로 둔다.
// - 빼기 표시는 edit layer마다 옮긴 칠을 따른다. 새 layer info의 칠이 이미 있던 edit layer에서는 둘
//   가운데 하나라도 빼기면 빼기다.
// - layerInfo가 null이면 옛 layer info의 칠을 모두 지운다. 목록에는 이름만 남는다.
// - 지금 layer info가 없으면 목록의 칸만 채운다. 그 layer info로 칠한 값이 지형에 남아 있으면 다시
//   이 layer의 것이 된다.
//
// layer info 안의 이름이 name과 같은지는 보지 않는다. TerrainTools는 에셋을 열지 않으므로 고르는
// 쪽(편집기)이 확인한다. 거부: 구멍 layer의 이름이나 layer info, 다른 칠 layer가 쓰는 layer info.
//
// 사용 예:
//   auto changed = SetTerrainTargetLayerInfo(world, terrain, grass, grassInfoId, sink);
ROCKS_TERRAINTOOLS_API Result<bool> SetTerrainTargetLayerInfo(World& world, ObjectHandle terrain,
                                                              Name name, const AssetId& layerInfo,
                                                              TerrainChangeSink& sink) noexcept;

// name을 newName으로 바꾼다. 목록의 자리는 그대로다. 같은 이름이면 아무것도 하지 않는다. 결과는
// 바뀌었는지다.
//
// layer info는 자기 이름을 가지므로 떼어 낸다(UE). 대소문자만 바꾸면 떼지 않는다. 떼어 낸 layer
// info로 칠한 값은 지형에 남아 계속 보인다. 그 layer info를 다시 고르면 이어진다. 거부: 빈 이름,
// 구멍 layer의 이름, 이미 있는 이름.
ROCKS_TERRAINTOOLS_API Result<bool> RenameTerrainTargetLayer(World& world, ObjectHandle terrain,
                                                             Name name, Name newName) noexcept;

// 목록을 보이는 차례(8.10.5절)를 out에 읽는다. 오류: 할당 실패.
ROCKS_TERRAINTOOLS_API Result<void>
ReadTerrainTargetLayerOrdering(World& world, ObjectHandle terrain,
                               TerrainTargetLayerOrdering& out) noexcept;

// 목록을 보이는 차례를 바꾼다. 결과는 바뀌었는지다. 칠과 목록은 그대로다. 이름 바꾸기와 지우기는
// names를 스스로 맞춘다.
ROCKS_TERRAINTOOLS_API Result<bool>
SetTerrainTargetLayerOrdering(World& world, ObjectHandle terrain,
                              const TerrainTargetLayerOrdering& ordering) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
