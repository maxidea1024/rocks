#pragma once

#include <Base/Types.h>

// 시스템·이미터 실행 상태다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.4절 읽기 규칙 4,
// UE ENiagaraExecutionState와 같은 값). 엔진 상수 Engine.Owner.ExecutionState의 enum 타입
// (PlumeExecutionStateTypeName)이 이 값들을 쓴다.
namespace rocks {

enum class PlumeExecutionState : int32 {
    // 모든 스크립트를 돌리고 생성한다.
    Active = 0,
    // 모든 스크립트를 돌리되 새 생성을 막는다.
    Inactive = 1,
    // 있는 입자를 지우고 Inactive로 간다.
    InactiveClear = 2,
    // 끝남. 시스템이나 모든 이미터가 끝나면 효과가 끝난 것이다.
    Complete = 3,
    // 이미터만. 시스템을 다시 초기화할 때까지 돌지도 그리지도 않는다.
    Disabled = 4
};

} // namespace rocks
