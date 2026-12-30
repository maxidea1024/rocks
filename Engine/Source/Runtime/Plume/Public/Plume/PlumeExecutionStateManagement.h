#pragma once

#include <Base/Types.h>

// 규모 판정(거리·가시성) 반응이다(UE ENiagaraExecutionStateManagement와 같은 값 —
// Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.24-EmitterState.ko.md). 앞의 넷은
// PlumeExecutionState의 같은 값으로 옮겨진다(UE도 1:1을 가정 — Emitter State가 KillImmediately와의
// 작은 값을 실행 상태로 바꾼다). 엔진 enum PlumeExecutionStateManagementTypeName(Emitter State
// 반응 입력의 타입)이 이 값을 쓴다.
namespace rocks {

enum class PlumeExecutionStateManagement : int32 {
    // 깨운다(Active).
    Awaken = 0,
    // 재우고 남은 입자는 끝까지 둔다(Inactive). 나이는 계속 늘고 다시 깨울 수 있다.
    SleepAndLetParticlesFinish = 1,
    // 재우고 남은 입자를 지운다(InactiveClear). 다시 깨울 수 있다.
    SleepAndClearParticles = 2,
    // 끝내고 남은 입자를 지운다(Complete). 다시 깨울 수 없다.
    KillImmediately = 3,
    // 재우고(Inactive) 입자가 다 죽으면 끝낸다(Complete). 입자가 남아 있으면 다시 깨울 수 없다.
    KillAfterParticlesFinish = 4
};

} // namespace rocks
