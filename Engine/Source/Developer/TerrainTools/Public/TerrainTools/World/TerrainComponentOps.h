#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Rect.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class TerrainChangeSink;
class World;

// 지형 component 더하기와 지우기다(Docs/Design/Terrain 7.9.3절 — UE Add·Delete 도구의
// FLandscapeToolStrokeAddComponent·ULandscapeInfo::DeleteLandscapeComponents). 쓰기는 sink의 구조
// 함수로 하므로 에디터 sink를 넘기면 undo할 수 있다.

// 빈 칸 keys에 TerrainComponent와 충돌 짝을 만든다. 격자가 있는 지형이면 칸의 region에
// 붙이고(없으면 region을 만든다, 9.8.3절), 아니면 주인 Actor에 붙인다. 이미 component가 있는 칸은
// 건너뛴다. 새 component는 주인의 edit layer마다 항목을 갖는다. 도구로 편집할 수 있는 layer의
// 높이는 이웃에서 이어 받고(TerrainMissingHeights) 나머지는 32768이며, 칠한 weight는 없다. 끝에
// 새 component의 높이와 weight 병합을 예약한다.
//
// 만드는 순서는 행 우선이되, 이웃이 있는 칸부터다. 뒤에 만드는 칸은 앞에 만든 칸의 높이도 이어
// 받는다. added에는 만든 TerrainComponent를 그 순서로 담는다(먼저 비운다).
//
// 오류:
// - InvalidArgument와 Warning(아무것도 바꾸지 않는다): 지형이나 주인이 색인에 없음, 겹치는 칸,
//   기존 component에서 이어지지 않는 칸, 더한 뒤 한 변이 TerrainSizing::MaxComponentCount를 넘음.
// - 편집 소스를 만들다 난 오류(Error 로그, 아무것도 바꾸지 않는다): 이웃의 편집 소스가 없으면
//   InvalidArgument, 할당 실패는 OutOfMemory.
// - sink의 오류, 색인이 새 component를 받지 않음(InvalidArgument), 병합 예약의 오류. 모두 Error
//   로그다. 실패한 sink 호출이 만든 것은 남지 않지만 앞 호출의 것은 남는다(added에 있다). 부르는
//   쪽이 Transaction을 취소한다.
//
// 사용 예:
//   TransactionScope scope(history, "Add Terrain Components");
//   const IntVec2 keys[] = {{8, 3}};
//   Array<ObjectHandle> added(TerrainAllocator());
//   if (!AddTerrainComponents(world, terrainGuid, keys, sink, added)) { scope.Cancel(); }
ROCKS_TERRAINTOOLS_API Result<void> AddTerrainComponents(World& world, const Guid& terrainGuid,
                                                         Span<const IntVec2> keys,
                                                         TerrainChangeSink& sink,
                                                         Array<ObjectHandle>& added) noexcept;

// components와 그 충돌 짝을 없애고, 남은 여덟 이웃의 높이 병합을 예약한다(경계 법선은 이웃 높이로
// 계산한다). 마지막 component를 지운 region은 region Actor도 없앤다. 마지막 component까지 지울 수
// 있고 주인 Actor는 남는다. 빈 목록은 아무것도 하지 않는다.
// 지운 편집 소스가 sink의 기록 예산(SnapshotBudgetBytes)을 넘으면 되돌릴 수 없으므로 Warning을
// 남긴다.
//
// 오류: 지형이 색인에 없거나, 이 지형의 component가 아니거나, 겹치면 InvalidArgument와
// Warning이고 아무것도 바꾸지 않는다. 목록 할당 실패는 OutOfMemory(바꾸지 않는다), sink와 병합
// 예약의 오류는 그 오류다(모두 Error 로그).
//
// 사용 예:
//   if (!RemoveTerrainComponents(world, terrainGuid, selected.View(), sink)) { scope.Cancel(); }
ROCKS_TERRAINTOOLS_API Result<void> RemoveTerrainComponents(World& world, const Guid& terrainGuid,
                                                            Span<const ObjectHandle> components,
                                                            TerrainChangeSink& sink) noexcept;

// component 붓이 덮는 칸이다(UE FLandscapeBrushComponent). 첫 칸은 floor(position / quad 수 −
// (size − 1) / 2)이고 한 변 size칸이다. position은 지형 좌표(quad), max는 빼고 센다. position이
// 유한하지 않거나 칸이 int32를 벗어나거나 componentSizeQuads나 size가 1보다 작으면 빈 사각형이다.
//
// 예: TerrainComponentBrushKeys(Vec2d(100.0, 20.0), 63, 1) == {(1, 0), (2, 1)}.
ROCKS_TERRAINTOOLS_API IntRect TerrainComponentBrushKeys(const Vec2d& position,
                                                         int32 componentSizeQuads,
                                                         int32 size) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
