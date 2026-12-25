#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>
#include <TerrainTools/Spline/TerrainSplineMeshOutcome.h>

namespace rocks {

class TerrainChangeSink;
class TerrainSplineMeshBoxes;
class World;

// 지형 spline의 점과 segment가 만드는 메시 컴포넌트를 지금 spline에 맞춘다(Docs/Design/Terrain
// 8.13.6절 — UE ULandscapeSplineSegment::UpdateSplinePoints의 메시 몫과
// UWorldPartitionLandscapeSplineMeshesBuilder). 메시는 지형이 아니라 TerrainSplineMeshesActor에
// 만든다. 누가 언제 부르는지는 에디터의 TerrainEditorSplineMeshUpdate가 정한다.
//
// 사용 예:
//   TerrainSplineMeshOutcome outcome;
//   if (auto updated = TerrainSplineMeshUpdate::Process(world, terrainGuid, boxes, sink, outcome);
//       !updated) { /* 다시 부르면 남은 것을 마저 한다 */ }
struct ROCKS_TERRAINTOOLS_API TerrainSplineMeshUpdate {
    // 놓을 메시를 모두 계산한 뒤 지금 것과 견줘 달라진 것만 고친다. 같은 점이나 segment의 같은
    // 번호는 컴포넌트를 그대로 두고 값만 다시 넣는다. 지형에 주인이나 spline이 없으면 만든 것을
    // 모두 없앤다. 메시를 읽지 못한 segment의 것은 그대로 둔다(outcome.issues).
    //
    // 되돌리기에 남길 것이 아니다. sink는 만들기와 없애기를 기록하지 않는 것이어야 하고,
    // 에디터에서는 열린 Transaction 밖에서 부른다. 같은 종류의 일은 sink에 한 번에 넘긴다.
    //
    // 오류: 지형이 색인에 없음 NotFound, 역변환이 없는 지형 변환 InvalidArgument, 할당 실패, 객체를
    // 빌리거나 만들거나 없애지 못한 오류. 계산이나 읽기의 실패면 아무것도 바꾸지 않았고, 쓰다가
    // 실패했으면 outcome에 그때까지 바뀐 것이 있다. 다시 부르면 이어서 맞춘다.
    //
    // 스레드: World의 게임 스레드 전용이다.
    static Result<void> Process(World& world, const Guid& terrainGuid,
                                TerrainSplineMeshBoxes& boxes, TerrainChangeSink& sink,
                                TerrainSplineMeshOutcome& outcome) noexcept;

    // spline 말고 결과를 정하는 지형의 값(자리, region 격자, 스트리밍 값)의 해시다. 달라졌으면
    // 갱신을 요청한다. 이 실행 안에서만 뜻이 있고 저장하지 않는다. 주인이나 spline이 없으면 늘 같은
    // 값이다. 할당하지 않는다. 오류: 지형이 색인에 없음 NotFound, 객체를 빌리지 못함.
    static Result<ContentHash> OwnerKey(World& world, const Guid& terrainGuid) noexcept;

    // 이 지형에 할 일이 있을 수 있는지다. 주인과 spline이 있거나, 만들어 둔 Actor가 있으면 참이다.
    // 할당하지 않는다.
    static bool HasWork(World& world, const Guid& terrainGuid) noexcept;

    // 주인 없는 TerrainSplineMeshesActor가 있는지다: 그 지형이 색인에 없거나 주인이 없다. 지형을
    // 지우면 남는다. 할당하지 않는다.
    static bool HasOrphans(World& world) noexcept;

    // 주인 없는 것을 모두 없애고 없앤 Actor 수를 돌려준다. 지형을 만들거나 되살리는 도중에 부르지
    // 않는다. 오류: 할당 실패, 없애기의 오류.
    static Result<uint32> RemoveOrphans(World& world, TerrainChangeSink& sink) noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
