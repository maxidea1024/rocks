#pragma once

#include "PlumeEmitterStateExpected.h"

// PU4f5d 시스템 상태 기대 함수다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.25-SystemState.ko.md "System State 1.0 판독"): System Change State 1.0 식과 System State
// 1.0의 한 프레임을 UE 그래프 연산 차례(VM 규칙 — 7.12절)대로 계산한다. 엔진 값은 시험이 프레임마다
// 넘긴다. 반복 enum 값·길이 하한·실행 상태 구조체는 Emitter State 기대 함수와 같은 것을 쓴다.
//
// 사용 예:
//   SystemStateValues values;
//   const SystemStateProbe probe = SystemStateStep(call, engine, values);
namespace rocks::plume_cook_test {

// 라이브러리 enum PlumeSystemInactiveMode 값이다(표 차례).
inline constexpr int32 SystemInactiveComplete = 0;
inline constexpr int32 SystemInactiveKill = 1;

// System Change State 1.0이다: Condition ∧ 지금 출처 ≤ 새 출처면 새 상태와 새 출처, 아니면
// 그대로(끝난 상태를 따로 막지 않고 InactiveClear도 줄이지 않는다).
inline EmitterExecution SystemChangeStateStep(EmitterExecution current, int32 newState,
                                              bool condition, int32 newSource) noexcept {
    if (!(condition && current.source <= newSource)) {
        return current;
    }

    EmitterExecution out;
    out.state = newState;
    out.source = newSource;
    return out;
}

// System State 호출 입력이다(static 셋 — 기본은 첫 항목, 모듈 입력 — UE 기본값).
struct SystemStateCall {
    int32 loopBehavior = EmitterLoopInfinite;
    int32 inactiveResponse = SystemInactiveComplete;
    bool useLoopDelay = false;
    float loopDuration = 5.0f;
    int32 loopCount = 1;
    float loopDelay = 0.0f;
    bool delayFirstLoopOnly = false;
    bool recalculateDuration = false;
};

// 한 프레임의 엔진 값과 규모 판정 값이다(소유자 요청 상태 — UE Engine.Owner.ExecutionState,
// Transient.ScalabilityExecutionState — UE에서는 앞의 System Scalability 모듈이 쓰고, 없으면 읽기
// 기본값 Active).
struct SystemStateEngine {
    float deltaTime = 0.0f;
    int32 ownerState = static_cast<int32>(PlumeExecutionState::Active);
    int32 scalabilityState = static_cast<int32>(PlumeExecutionState::Active);
};

// 프레임 사이에 남는 System. 값이다(처음은 시스템 생성 커밋 기본값 0).
struct SystemStateValues {
    float age = 0.0f;
    float loopedAge = 0.0f;
    float normalizedLoopAge = 0.0f;
    int32 loopCount = 0;
    float currentLoopDuration = 0.0f;
    float currentLoopDelay = 0.0f;
    EmitterExecution execution;
    bool completeOnInactive = false;
};

// 한 프레임의 probe 값이다(Transient·Local — 호출 뒤 사슬이 옮긴다).
struct SystemStateProbe {
    bool firstFrame = false;
    bool loopCountIncreased = false;
};

// 나이 진행(판독 2–4)이다. 반환은 LoopCountIncreased.
inline bool SystemLifeCycle(const SystemStateCall& call, float deltaTime,
                            SystemStateValues& values) noexcept {
    if (values.age == 0.0f) {
        values.currentLoopDuration = VmMax(call.loopDuration, EmitterMinLoopDuration);
        if (call.useLoopDelay) {
            values.loopedAge = -call.loopDelay;
            values.currentLoopDelay = call.loopDelay;
        }
    }

    const float advanced = deltaTime + values.loopedAge;
    const float duration = values.currentLoopDuration;
    bool increased = false;
    if (call.loopBehavior != EmitterLoopOnce || call.useLoopDelay) {
        const int32 truncated = VmF2i(VmDiv(advanced, duration));
        const int32 loops = truncated > 0 ? truncated : 0;
        values.age = values.age + deltaTime;
        values.loopedAge = advanced - static_cast<float>(loops) * duration;
        increased = loops > 0;
        values.loopCount = loops + values.loopCount;
    } else {
        values.age = values.age + deltaTime;
        values.loopedAge = advanced;
        increased = advanced >= duration;
        values.loopCount = 0;
    }

    // 반복 뒤처리는 하한 없이 Loop Duration을 그대로 쓴다(하한은 첫 프레임에만 — UE 그래프).
    if (increased) {
        if (call.loopBehavior == EmitterLoopOnce) {
            values.currentLoopDuration = call.loopDuration;
            values.loopedAge = 0.0f;
        } else {
            if (call.recalculateDuration) {
                values.currentLoopDuration = call.loopDuration;
            }

            if (call.useLoopDelay) {
                const float delay = call.delayFirstLoopOnly ? 0.0f : call.loopDelay;
                values.currentLoopDelay = delay;
                values.loopedAge = values.loopedAge - delay;
            }
        }
    }

    values.normalizedLoopAge = VmDiv(values.loopedAge, values.currentLoopDuration);
    return increased;
}

// System State 1.0 한 프레임이다(판독 1–5). values는 앞 프레임 값 → 이 프레임 값이다.
inline SystemStateProbe SystemStateStep(const SystemStateCall& call,
                                        const SystemStateEngine& engine,
                                        SystemStateValues& values) noexcept {
    const int32 active = static_cast<int32>(PlumeExecutionState::Active);
    const int32 inactive = static_cast<int32>(PlumeExecutionState::Inactive);
    const int32 complete = static_cast<int32>(PlumeExecutionState::Complete);
    const int32 scalability = static_cast<int32>(PlumeExecutionStateSource::Scalability);
    const int32 internal = static_cast<int32>(PlumeExecutionStateSource::Internal);
    const int32 owner = static_cast<int32>(PlumeExecutionStateSource::Owner);
    const int32 completion = static_cast<int32>(PlumeExecutionStateSource::InternalCompletion);
    SystemStateProbe probe;
    probe.firstFrame = values.age == 0.0f;
    const bool increased = SystemLifeCycle(call, engine.deltaTime, values);

    // 규모 판정: Transient.ScalabilityExecutionState(앞 모듈이 쓰지 않으면 Active)를 따른다.
    EmitterExecution& execution = values.execution;
    execution = SystemChangeStateStep(execution, engine.scalabilityState, true, scalability);
    if (call.loopBehavior == EmitterLoopOnce) {
        execution = SystemChangeStateStep(execution, inactive, increased, internal);
    } else if (call.loopBehavior == EmitterLoopMultiple) {
        execution = SystemChangeStateStep(execution, inactive, values.loopCount >= call.loopCount,
                                          internal);
    }

    const bool kill = call.inactiveResponse == SystemInactiveKill;
    const bool completeNow = kill && execution.state != active && execution.source != scalability;
    execution = SystemChangeStateStep(execution, complete, completeNow, completion);
    values.completeOnInactive = call.inactiveResponse == SystemInactiveComplete;
    execution =
        SystemChangeStateStep(execution, engine.ownerState, engine.ownerState != active, owner);
    probe.loopCountIncreased = increased;
    return probe;
}

// System State 값을 Emitter State(System 수명 주기)가 읽는 System. 값으로 옮긴다(사슬 golden).
inline EmitterStateSystem SystemStateForEmitter(const SystemStateValues& values) noexcept {
    EmitterStateSystem system;
    system.execution = values.execution;
    system.age = values.age;
    system.loopedAge = values.loopedAge;
    system.normalizedLoopAge = values.normalizedLoopAge;
    system.loopCount = values.loopCount;
    system.currentLoopDelay = values.currentLoopDelay;
    system.currentLoopDuration = values.currentLoopDuration;
    system.completeOnInactive = values.completeOnInactive;
    return system;
}

} // namespace rocks::plume_cook_test
