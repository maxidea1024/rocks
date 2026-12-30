#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>

namespace rocks {

// rig를 한 번 푼 결과다.
struct IkRigSolveResult {
    static constexpr uint32 NoSolver = NumericLimits<uint32>::Max();

    // pose가 바뀌었는지다.
    bool isChanged = false;
    // 유한하지 않은 결과를 버린 첫 솔버의, 에셋의 솔버 목록에서의 번호다. 나머지 솔버는 돌았다.
    uint32 rejectedSolver = NoSolver;
};

} // namespace rocks
