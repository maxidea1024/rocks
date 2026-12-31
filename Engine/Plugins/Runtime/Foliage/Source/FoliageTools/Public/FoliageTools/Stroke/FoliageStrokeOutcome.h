#pragma once

#include <Base/Types.h>

namespace rocks {

// 붓을 한 번 찍은 결과다. 다 하지 못한 까닭은 식생 모드가 사람에게 알린다.
struct FoliageStrokeOutcome {
    usize added = 0;
    usize removed = 0;
    // 다시 적용이 값을 고친 수다.
    usize changed = 0;
    // 읽기 전용 레벨의 것이라 놓거나 고치거나 지우지 않은 수다.
    usize refusedByLevel = 0;
    // 메시를 아직 읽는 중이라 정점 색을 볼 수 없어 놓거나 고치지 않은 수다.
    usize waitingForMesh = 0;
    // 붓이 너무 커서 후보를 다 뽑지 않았다(FoliageStroke::MaxCandidates).
    bool isTruncated = false;
};

} // namespace rocks
