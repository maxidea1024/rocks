#pragma once

#include <Base/Types.h>
#include <ControlRig/RigNodeFailure.h>

namespace rocks {

// 이벤트를 한 번 실행한 결과다. 노드의 실패는 그 노드만 건너뛰므로 isComplete는 참으로 남는다.
struct RigExecuteResult {
    // 이어서 돈 것의 결과를 더한다. 처음 난 오류가 남고, isComplete는 next의 것이다.
    void Add(const RigExecuteResult& next) noexcept {
        if (failureCount == 0) {
            firstFailure = next.firstFailure;
        }

        isComplete = next.isComplete;
        isOutOfMemory = isOutOfMemory || next.isOutOfMemory;
        failureCount += next.failureCount;
        instructionCount += next.instructionCount;
    }

    // 거짓이면 명령의 한도에 걸려 중간에 멈췄다.
    bool isComplete = true;
    // 메모리가 모자라 일을 하지 못한 노드가 있다.
    bool isOutOfMemory = false;
    // 이번 실행에서 난 오류의 수다. 반복 안에서 차례마다 난 것도 센다.
    uint32 failureCount = 0;
    // 돈 명령의 수다. RigExecuteInput::maxInstructions를 여러 실행이 나눠 쓸 때 뺀다.
    uint64 instructionCount = 0;
    // failureCount가 0이 아니면 처음 난 오류다.
    RigNodeFailure firstFailure;
};

} // namespace rocks
