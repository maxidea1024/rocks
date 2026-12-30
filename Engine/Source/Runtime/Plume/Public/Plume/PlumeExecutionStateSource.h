#pragma once

#include <Base/Types.h>

// 실행 상태를 누가 정했는가다(UE ENiagaraExecutionStateSource와 같은 값 —
// Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.24-EmitterState.ko.md). 값이 클수록 우선한다:
// Emitter Change State는 지금 출처가 새 출처보다 크면 상태를 바꾸지 않는다. 엔진 enum
// PlumeExecutionStateSourceTypeName(System.·Emitter.ExecutionStateSource 속성의 타입)이 이 값을
// 쓴다.
namespace rocks {

enum class PlumeExecutionStateSource : int32 {
    // 규모 판정(거리·가시성)이 정한 상태다. 가장 낮다.
    Scalability = 0,
    // 내부 상태다(예: 정한 반복을 마쳐 Inactive가 됨).
    Internal = 1,
    // 소유자(컴포넌트)가 요청한 상태다. 내부 완료 말고는 모두 이긴다.
    Owner = 2,
    // 내부 완료다. 완료가 반드시 일어나도록 가장 높다.
    InternalCompletion = 3
};

} // namespace rocks
