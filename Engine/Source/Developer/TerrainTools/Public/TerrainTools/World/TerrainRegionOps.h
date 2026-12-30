#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Result.h>

namespace rocks {

struct Guid;
class TerrainChangeSink;
class World;

// 지형을 나누는 region 격자를 바꾼다(Docs/Design/Terrain 9.8.3절, UE
// FLandscapeConfigHelper::ChangeGridSize). 값은 region 하나의 한 변이 갖는 component 수이고, 0이면
// region을 없애고 주인 Terrain이 component를 모두 갖는다.
//
// component를 모두 새 region(0이면 주인) 아래에 다시 만들고 옛 region을 지운다. 값이 같으면 자리가
// 맞지 않는 component만 옮기고, 맞는 region은 다시 쓴다. 편집 소스, component의 편집 필드, 보이는
// 머티리얼, component 선택은 그대로다. 옮긴 component의 handle은 바뀐다. 끝에 전체 병합을 예약한다.
//
// sink의 구조 함수로 만들고 지운다. 에디터 sink면 열린 Transaction에 남아 undo 하나가 되돌린다.
// sink는 선택을 기록하지 않으므로, undo에서 선택까지 되살리려면 부르는 쪽이 앞뒤의 선택을
// 기록한다(Delete 도구의 TerrainSelectionStep). 지운 편집 소스가 sink의 기록 예산을 넘으면 되돌릴
// 수 없으므로 Warning을 남긴다.
//
// 결과: 무엇이든 바꿨으면 참이다. 값이 같고 모든 component가 이미 맞는 자리에 있으면 거짓이고
// 기록도 없다.
// 오류:
// - 지형이나 주인이 없거나 0–256 밖의 값이면 InvalidArgument와 Warning이고 아무것도 바꾸지 않는다.
// - 편집 소스와 필드의 복사 실패는 Error와 그 오류이고 아무것도 바꾸지 않는다.
// - 지우기, 만들기, 병합 예약의 실패는 Error와 그 오류이고 앞에 바꾼 것이 남는다. 부르는 쪽이
//   Transaction을 취소한다.
//
// 스레드: World의 게임 스레드에서 부른다.
//
// 사용 예:
//   TransactionScope scope(history, "Change Terrain Region Grid");
//   auto changed = ChangeTerrainGridSize(world, terrainGuid, 4, sink);
//   if (!changed) { scope.Cancel(); }
ROCKS_TERRAINTOOLS_API Result<bool> ChangeTerrainGridSize(World& world, const Guid& terrainGuid,
                                                          int32 gridSizeInComponents,
                                                          TerrainChangeSink& sink) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
