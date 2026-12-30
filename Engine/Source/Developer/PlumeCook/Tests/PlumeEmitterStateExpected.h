#pragma once

#include "PlumeFunctionBench.h"

#include <Plume/PlumeExecutionState.h>
#include <Plume/PlumeExecutionStateManagement.h>
#include <Plume/PlumeExecutionStateSource.h>

// PU4f5c 이미터 상태 기대 함수다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.24-EmitterState.ko.md "Emitter State 1.0 판독"): Emitter Change State 1.0 식과 Emitter
// State 1.0의 한 프레임을 UE 그래프 연산 차례(VM 규칙 — 7.12절)대로 계산한다. 시스템 값(System
// State 대신)과 엔진 값은 시험이 프레임마다 넘긴다.
//
// 사용 예:
//   EmitterStateValues values;
//   const EmitterStateProbe probe = EmitterStateStep(call, system, engine, values);
namespace rocks::plume_cook_test {

// 라이브러리 enum 값이다(Plume 라이브러리 enum 표 차례).
inline constexpr int32 EmitterLoopInfinite = 0;
inline constexpr int32 EmitterLoopOnce = 1;
inline constexpr int32 EmitterLoopMultiple = 2;
inline constexpr int32 EmitterInactiveComplete = 0;
inline constexpr int32 EmitterInactiveKill = 1;
inline constexpr int32 EmitterInactiveContinue = 2;

// 그래프 리터럴이다(Loop Duration 하한, Infinite 길이, 최대 거리 없음, 거리 비율 상한, 이동 거리
// fmod 주기).
inline constexpr float EmitterMinLoopDuration = 0.016667f;
inline constexpr float EmitterInfiniteLoopDuration = 65500.0f;
inline constexpr float EmitterNoMaxDistance = 999999995904.0f;
inline constexpr float EmitterDistanceFractionLimit = 1.0001f;
inline constexpr float EmitterDistanceWrap = 100000000.0f;

// 실행 상태와 출처다(Emitter.ExecutionState·Emitter.ExecutionStateSource 값).
struct EmitterExecution {
    int32 state = static_cast<int32>(PlumeExecutionState::Active);
    int32 source = static_cast<int32>(PlumeExecutionStateSource::Scalability);
};

// Emitter Change State 1.0이다: Condition ∧ 끝나지 않음(Complete·Disabled 아님) ∧ 지금 출처 ≤ 새
// 출처면 새 상태(이미 잠든 상태에 InactiveClear면 Inactive)와 새 출처, 아니면 그대로.
inline EmitterExecution EmitterChangeStateStep(EmitterExecution current, int32 newState,
                                               bool condition, int32 newSource) noexcept {
    const int32 complete = static_cast<int32>(PlumeExecutionState::Complete);
    const int32 disabled = static_cast<int32>(PlumeExecutionState::Disabled);
    const int32 inactive = static_cast<int32>(PlumeExecutionState::Inactive);
    const int32 inactiveClear = static_cast<int32>(PlumeExecutionState::InactiveClear);
    const bool open = current.state != complete && current.state != disabled;
    if (!(condition && open && current.source <= newSource)) {
        return current;
    }

    const bool sleeping = current.state == inactive || current.state == inactiveClear;
    EmitterExecution out;
    out.state = newState == inactiveClear && sleeping ? inactive : newState;
    out.source = newSource;
    return out;
}

// Change State 전수 축의 값 수다(실행 상태 다섯 — Disabled 포함, 출처 넷, 조건 둘). Emitter·System
// Change State 전수 시험이 같이 쓴다.
inline constexpr usize ExecutionStateCount = 5;
inline constexpr usize ExecutionSourceCount = 4;
inline constexpr usize ExecutionConditionCount = 2;
inline constexpr usize ExecutionChangeRows = ExecutionStateCount * ExecutionSourceCount *
                                             ExecutionStateCount * ExecutionSourceCount *
                                             ExecutionConditionCount;

// Change State 전수 한 행이다(지금 상태·출처와 함수 입력 셋).
struct ExecutionChangeRow {
    EmitterExecution current;
    int32 newState = 0;
    bool condition = false;
    int32 newSource = 0;
};

// 행 번호의 입력이다(조건 → 새 출처 → 새 상태 → 출처 → 상태 차례로 자리 올림).
inline ExecutionChangeRow ExecutionChangeRowOf(usize index) noexcept {
    ExecutionChangeRow row;
    usize rest = index;
    row.condition = rest % ExecutionConditionCount != 0;
    rest /= ExecutionConditionCount;
    row.newSource = static_cast<int32>(rest % ExecutionSourceCount);
    rest /= ExecutionSourceCount;
    row.newState = static_cast<int32>(rest % ExecutionStateCount);
    rest /= ExecutionStateCount;
    row.current.source = static_cast<int32>(rest % ExecutionSourceCount);
    rest /= ExecutionSourceCount;
    row.current.state = static_cast<int32>(rest);
    return row;
}

// Emitter State 호출 입력이다(static 아홉 — 기본은 첫 항목, 모듈 입력 — UE 기본값).
struct EmitterStateCall {
    bool lifeCycleSelf = false;
    bool scalabilitySelf = false;
    int32 loopBehavior = EmitterLoopInfinite;
    bool infiniteDuration = false;
    int32 inactiveResponse = EmitterInactiveComplete;
    bool useLoopDelay = false;
    bool distanceCulling = false;
    bool visibilityCulling = false;
    bool scaleSpawnCount = false;
    float loopDuration = 5.0f;
    int32 loopCount = 1;
    float loopDelay = 0.0f;
    bool delayFirstLoopOnly = false;
    bool recalculateDuration = false;
    bool resetAgeOnAwaken = false;
    bool useMinDistance = false;
    float minDistance = 0.0f;
    bool useMaxDistance = false;
    float maxDistance = 5000.0f;
    int32 minResponse = static_cast<int32>(PlumeExecutionStateManagement::Awaken);
    int32 maxResponse =
        static_cast<int32>(PlumeExecutionStateManagement::SleepAndLetParticlesFinish);
    int32 visibilityResponse =
        static_cast<int32>(PlumeExecutionStateManagement::SleepAndLetParticlesFinish);
    float visibilityDelay = 1.0f;
    float spawnCountScale = 1.0f;
    // bApplySpawnCountScaleByDistance와 그 참일 때 곱하는 커브 표본 SampleCurve(Spawn Count Scale
    // By Distance, f)다(PU8e3b golden이 모듈 기본값 LUT로 준다).
    bool applyByDistance = false;
    float distanceScale = 1.0f;
};

// 한 프레임의 System. 값이다(System State 대신 시험이 준다).
struct EmitterStateSystem {
    EmitterExecution execution;
    float age = 0.0f;
    float loopedAge = 0.0f;
    float normalizedLoopAge = 0.0f;
    int32 loopCount = 0;
    float currentLoopDelay = 0.0f;
    float currentLoopDuration = 0.0f;
    bool completeOnInactive = false;
};

// 한 프레임의 엔진 값이다.
struct EmitterStateEngine {
    float deltaTime = 0.0f;
    int32 numParticles = 0;
    float lodDistance = 0.0f;
    float lodDistanceFraction = 0.0f;
    float timeSinceRendered = 0.0f;
    VmVec3 velocity;
};

// 프레임 사이에 남는 Emitter. 값이다(처음은 시스템 생성 커밋 기본값 0).
struct EmitterStateValues {
    float age = 0.0f;
    float loopedAge = 0.0f;
    float normalizedLoopAge = 0.0f;
    int32 loopCount = 0;
    float currentLoopDuration = 0.0f;
    float currentLoopDelay = 0.0f;
    EmitterExecution execution;
    float distanceFraction = 0.0f;
    float distanceTraveled = 0.0f;
};

// 한 프레임의 probe 값이다(Transient·Local — 호출 뒤 사슬이 옮긴다). 모듈은 Transient 생성 수
// 배율을 Self ∧ 거리 판정일 때만 쓴다(그 밖에는 시험이 옮기지 않는다).
struct EmitterStateProbe {
    bool firstFrame = false;
    int32 scalabilityState = static_cast<int32>(PlumeExecutionState::Active);
    float spawnCountScale = 1.0f;
    bool loopCountIncreased = false;
};

// 규모 판정 반응을 실행 상태로 바꾼다(min(반응, KillImmediately) 뒤 같은 값).
inline int32 EmitterResponseState(int32 response) noexcept {
    const int32 kill = static_cast<int32>(PlumeExecutionStateManagement::KillImmediately);
    return response < kill ? response : kill;
}

// 수명 주기 Self의 나이 진행(판독 3–6)이다. 반환은 LoopCountIncreased.
inline bool EmitterSelfLifeCycle(const EmitterStateCall& call, float deltaTime,
                                 EmitterStateValues& values) noexcept {
    const bool onceInfinite = call.loopBehavior == EmitterLoopOnce && call.infiniteDuration;
    const float length = onceInfinite ? EmitterInfiniteLoopDuration
                                      : VmMax(call.loopDuration, EmitterMinLoopDuration);
    if (values.age == 0.0f) {
        values.currentLoopDuration = length;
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

    if (onceInfinite) {
        increased = false;
        values.loopCount = 0;
    }

    if (increased) {
        if (call.loopBehavior == EmitterLoopOnce) {
            values.currentLoopDuration = length;
            values.loopedAge = 0.0f;
        } else {
            if (call.recalculateDuration) {
                values.currentLoopDuration = length;
            }

            if (call.useLoopDelay) {
                const float delay = call.delayFirstLoopOnly ? 0.0f : call.loopDelay;
                values.currentLoopDelay = delay;
                values.loopedAge = values.loopedAge - delay;
            }
        }
    }

    values.normalizedLoopAge =
        onceInfinite ? 0.0f : VmDiv(values.loopedAge, values.currentLoopDuration);
    return increased;
}

// 수명 주기 System의 복사다(판독 2).
inline void EmitterSystemLifeCycle(const EmitterStateSystem& system,
                                   EmitterStateValues& values) noexcept {
    values.age = system.age;
    values.loopedAge = system.loopedAge;
    values.normalizedLoopAge = system.normalizedLoopAge;
    values.loopCount = system.loopCount;
    values.currentLoopDelay = system.currentLoopDelay;
    values.currentLoopDuration = system.currentLoopDuration;
}

// 규모 판정(판독 7)이다: probe의 상태·배율과 KillOnComplete를 낸다.
inline bool EmitterScalability(const EmitterStateCall& call, const EmitterStateEngine& engine,
                               EmitterStateValues& values, EmitterStateProbe& probe) noexcept {
    const int32 killAfter =
        static_cast<int32>(PlumeExecutionStateManagement::KillAfterParticlesFinish);
    int32 state = static_cast<int32>(PlumeExecutionState::Active);
    bool killOnComplete = false;
    if (!call.scalabilitySelf) {
        values.distanceFraction =
            VmClamp(engine.lodDistanceFraction, 0.0f, EmitterDistanceFractionLimit);
    } else if (call.distanceCulling) {
        const float low = call.useMinDistance ? call.minDistance : 0.0f;
        const float high = call.useMaxDistance ? call.maxDistance : EmitterNoMaxDistance;
        const float fraction = VmDiv(engine.lodDistance - low, high - low);
        values.distanceFraction = fraction;
        if (fraction < 0.0f && call.useMinDistance) {
            state = EmitterResponseState(call.minResponse);
        }

        if (fraction > 1.0f && call.useMaxDistance) {
            state = EmitterResponseState(call.maxResponse);
        }

        killOnComplete = call.minResponse == killAfter || call.maxResponse == killAfter;
    }

    if (call.scalabilitySelf && call.visibilityCulling &&
        engine.timeSinceRendered > call.visibilityDelay) {
        state = EmitterResponseState(call.visibilityResponse);
    }

    if (call.scalabilitySelf && call.distanceCulling) {
        const float distance = call.applyByDistance ? call.distanceScale : 1.0f;
        probe.spawnCountScale = call.scaleSpawnCount ? call.spawnCountScale * distance : 1.0f;
    }

    probe.scalabilityState = state;
    return killOnComplete;
}

// Emitter State 1.0 한 프레임이다(판독 1–10). values는 앞 프레임 값 → 이 프레임 값이다.
inline EmitterStateProbe EmitterStateStep(const EmitterStateCall& call,
                                          const EmitterStateSystem& system,
                                          const EmitterStateEngine& engine,
                                          EmitterStateValues& values) noexcept {
    const int32 active = static_cast<int32>(PlumeExecutionState::Active);
    const int32 inactive = static_cast<int32>(PlumeExecutionState::Inactive);
    const int32 complete = static_cast<int32>(PlumeExecutionState::Complete);
    const int32 scalability = static_cast<int32>(PlumeExecutionStateSource::Scalability);
    const int32 internal = static_cast<int32>(PlumeExecutionStateSource::Internal);
    const int32 owner = static_cast<int32>(PlumeExecutionStateSource::Owner);
    const int32 completion = static_cast<int32>(PlumeExecutionStateSource::InternalCompletion);
    EmitterStateProbe probe;
    probe.firstFrame = values.age == 0.0f;
    const int32 previous = values.execution.state;
    bool increased = false;
    if (call.lifeCycleSelf) {
        increased = EmitterSelfLifeCycle(call, engine.deltaTime, values);
    } else {
        EmitterSystemLifeCycle(system, values);
    }

    const bool killOnComplete = EmitterScalability(call, engine, values, probe);
    const bool noParticles = engine.numParticles == 0;
    const EmitterExecution& systemState = system.execution;
    EmitterExecution& execution = values.execution;
    if (!call.scalabilitySelf) {
        execution = EmitterChangeStateStep(execution, systemState.state,
                                           systemState.source == scalability, systemState.source);
    } else {
        execution = EmitterChangeStateStep(execution, systemState.state,
                                           systemState.source != scalability, systemState.source);
        const bool keepAlive = probe.scalabilityState == complete && killOnComplete && !noParticles;
        execution = EmitterChangeStateStep(execution, keepAlive ? inactive : probe.scalabilityState,
                                           true, scalability);
    }

    const bool systemAsleep = systemState.state != active;
    if (!call.lifeCycleSelf) {
        execution = EmitterChangeStateStep(
            execution, inactive, systemAsleep && systemState.source != scalability, internal);
    } else {
        if (call.loopBehavior == EmitterLoopOnce) {
            execution = EmitterChangeStateStep(execution, inactive, increased, internal);
        } else if (call.loopBehavior == EmitterLoopMultiple) {
            execution = EmitterChangeStateStep(execution, inactive,
                                               values.loopCount >= call.loopCount, internal);
        }
    }

    // 소유자 비활성은 두 수명 주기 모두 부른다(System은 위 호출 뒤 — 결과는 같지만 UE 차례).
    execution = EmitterChangeStateStep(execution, inactive,
                                       systemAsleep && systemState.source == owner, internal);

    const bool asleep = execution.state != active;
    const bool notScalability = execution.source != scalability;
    bool completeNow = false;
    if (!call.lifeCycleSelf) {
        completeNow = system.completeOnInactive ? noParticles && asleep && notScalability : asleep;
    } else if (call.inactiveResponse == EmitterInactiveComplete) {
        completeNow = noParticles && asleep && notScalability;
    } else if (call.inactiveResponse == EmitterInactiveKill) {
        completeNow = asleep && notScalability;
    } else {
        completeNow = asleep && systemState.source == owner;
    }

    execution = EmitterChangeStateStep(execution, complete, completeNow, completion);
    if (call.scalabilitySelf && call.resetAgeOnAwaken && previous != active &&
        execution.state == active && execution.source == scalability) {
        values.age = 0.0f;
        values.loopedAge = 0.0f;
        increased = false;
        values.loopCount = 0;
        values.normalizedLoopAge = 0.0f;
    }

    const float step[VmVector3] = {engine.velocity.v[0] * engine.deltaTime,
                                   engine.velocity.v[1] * engine.deltaTime,
                                   engine.velocity.v[2] * engine.deltaTime};
    const float travel = VmSqrt(VmDot(step, step, VmVector3));
    values.distanceTraveled = travel + VmFmod(values.distanceTraveled, EmitterDistanceWrap);
    probe.loopCountIncreased = increased;
    return probe;
}

} // namespace rocks::plume_cook_test
