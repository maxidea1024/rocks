#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>

namespace rocks {

// 지형 바닥이 바뀐 알림(TerrainWorldSubsystem::OnHeightsChanged)이 온
// 때다(Docs/Design/Terrain 6.7절).
//
// 사용 예:
//   if (change.kind == TerrainHeightsChangeKind::Restored) {
//       return;   // 지형과 같은 Transaction에서 고친 것은 이미 돌아왔다
//   }
//
// 에디터 데이터 빌드에만 있다.
enum class TerrainHeightsChangeKind : uint8 {
    // 지형을 고친 Transaction을 닫기 직전이다. 여기서 고친 것은 그 Transaction에 들어가 undo 한
    // 번으로 지형과 함께 돌아온다.
    Edited,
    // undo, redo, Cancel이 지형을 되돌렸다. 같은 Transaction에서 고친 것도 이미 되돌아갔으므로 다시
    // 고치지 않는다. 기록하지 않은 값만 맞춘다. 기록 없는 편집 구간 안이다.
    Restored,
    // Transaction 밖에서 바뀌었다(프레임, 저장 전, 스크립트 brush의 늦은 결과). 기록 없는 편집
    // 구간 안이라 여기서 고친 것은 undo에 들지 않는다.
    Unrecorded,
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
