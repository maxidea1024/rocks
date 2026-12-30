#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <Terrain/TerrainSizing.h>
#include <TerrainTools/World/TerrainResizeRefusal.h>

namespace rocks {

struct Guid;
class TerrainChangeSink;
class TerrainInfo;
struct TerrainResize;
class World;

// 지형의 component 크기 바꾸기다(Docs/Design/Terrain 8.9.8절 TN7g1, UE
// FEdModeLandscape::ChangeComponentSetting). World의 게임 스레드에서 부른다.

// 지형의 지금 크기다. component 수는 빈 칸까지 센 칸 범위의 크기이고, component가 없으면 0이다.
ROCKS_TERRAINTOOLS_API TerrainSizing CurrentTerrainSizing(const TerrainInfo& info) noexcept;

// 바꿀 수 있는지 본다. 아무것도 바꾸지 않고 로그도 남기지 않는다. 오류: 지형이 없으면 NotFound,
// 할당 실패 OutOfMemory. 예:
//   auto refusal = CheckTerrainResize(world, terrainGuid, resize);
//   applyEnabled = refusal && refusal.Value() == TerrainResizeRefusal::None;
ROCKS_TERRAINTOOLS_API Result<TerrainResizeRefusal>
CheckTerrainResize(World& world, const Guid& terrainGuid, const TerrainResize& resize) noexcept;

// component의 크기를 바꾼 새 지형을 만들어 자료를 옮기고 옛 지형을 지운다. 결과는 새 주인 Terrain의
// handle이다. 새 지형은 새 GUID를 갖고, 공유 속성, 표시 이름, edit layer의 종류와 속성은 옛 것과
// 같으며, 옛 component가 있던 곳에만 component가 있다. spline은 World의 같은 자리에 새 객체로
// 옮긴다. 옛 지형에 붙은 패치(TerrainPatchComponent)는 새 지형의 같은 layer에 붙는다. region이 있는
// 지형은 옛 region을 모두 지우고 새 격자로 다시 나눈다(9.8.3절). component와 region마다의 덮어쓰기
// 값, 선택 영역은 옮기지 않는다. 전체 병합을 예약한다.
//
// sink의 구조 함수로 만들고 지운다. 에디터 sink면 둘 다 열린 Transaction에 남아 undo 하나가
// 되돌린다. 오류면 부른 쪽이 그 Transaction을 취소한다.
//
// 오류:
// - CheckTerrainResize가 거부하면 Warning과 InvalidArgument이고 아무것도 바뀌지 않는다.
// - 지형이나 주인이 없으면 NotFound다.
// - 옛 자료 읽기, 새 지형 만들기, spline과 패치 옮기기, 옛 지형 지우기, 병합 예약의 실패는 원인
//   Error와 그 오류다. spline이나 패치를 옮기지 못하거나 옛 지형을 지우지 못하면 새 지형을 없앤다.
//
// 사용 예:
//   auto resized = ResizeTerrain(world, terrainGuid, resize, sink);
//   if (!resized) { return transaction.Cancel(); }
ROCKS_TERRAINTOOLS_API Result<ObjectHandle> ResizeTerrain(World& world, const Guid& terrainGuid,
                                                          const TerrainResize& resize,
                                                          TerrainChangeSink& sink) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
