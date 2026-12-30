#pragma once

#include "PlumeFunctionBench.h"

// PU4f5b 이미터 생성 모듈 기대 함수다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.23-EmitterSpawnModules.ko.md "PU4f5b 판독"): Spawn Rate 1.0·Spawn Burst Instantaneous 1.1의
// 한 프레임을 UE 그래프 연산 차례(VM 규칙 — 7.12절)대로 계산한다. 확률 비교 값(seed 난수 또는
// VM 난수)은 시험이 프레임마다 넘긴다.
//
// 사용 예:
//   float remainder = 0.0f;
//   const EmitterSpawnResult result = SpawnRateStep(call, frame, remainder);
namespace rocks::plume_cook_test {

// PlumeSpawnInfo 값이다(member 차례 — Count, InterpStartDt, IntervalDt, SpawnGroup).
struct EmitterSpawnInfo {
    int32 count = 0;
    float interpStartDt = 0.0f;
    float intervalDt = 0.0f;
    int32 group = 0;
};

// 한 프레임의 엔진·이미터 값이다.
struct EmitterFrame {
    float deltaTime = 0.0f;
    // Emitter.LoopedAge·Emitter.LoopCount(Emitter State 대신 시험이 준다)다.
    float loopedAge = 0.0f;
    int32 loopCount = 0;
    // Engine.Emitter.SpawnCountScale이다.
    float engineScale = 1.0f;
    // Transient.ScalabilityEmitterSpawnCountScale이다(쓰지 않으면 MapGet 핀 기본값 1).
    float scalability = 1.0f;
    // 확률 비교 값이다(Random Range Float 결과 — 확률을 켠 호출만 읽는다).
    float random = 0.0f;
};

// 한 프레임 결과다: SpawnInfo 출력과 Output.Module.HasSpawnedThisFrame.
struct EmitterSpawnResult {
    EmitterSpawnInfo info;
    bool spawned = false;
};

// Spawn Rate 호출 입력이다(UE 기본값 — SpawnRate 1, SpawnGroup 0, Spawn Probability 1).
struct SpawnRateCall {
    float rate = 1.0f;
    int32 group = 0;
    bool useProbability = false;
    float probability = 1.0f;
};

// Spawn Burst Instantaneous 호출 입력이다(UE 기본값 — Spawn Count 1, Spawn Time 0, Spawn Group 0,
// Spawn Probability 1, Loop Count Limit 1, Age는 Binding Emitter.LoopedAge).
struct SpawnBurstCall {
    int32 count = 1;
    float time = 0.0f;
    int32 group = 0;
    bool useProbability = false;
    float probability = 1.0f;
    bool useLoopLimit = false;
    int32 loopLimit = 1;
    // 참이면 Age 입력을 age로 덮는다(Binding 대신 값).
    bool overrideAge = false;
    float age = 0.0f;
};

// Spawn Rate 한 프레임이다. remainder는 Emitter.Module.SpawnRemainder(프레임 시작 값 → 끝 값)다.
// R = SpawnRate × Scalability × Engine 배율(Mul 세 입력 — 왼쪽부터), IntervalDT = rcp(R)(VM div
// 보호 — |R| ≤ 1e−8이면 0), InterpStartDT = rcp(R) × (1 − 나머지), s = madd(R × (LoopedAge ≥ 0 ? 1
// : 0), DeltaTime, 나머지), Count = f2i(floor(s)), 나머지 ← s − floor(s), 확률을 켜면 random ≤
// 확률일 때만 Count(아니면 0).
inline EmitterSpawnResult SpawnRateStep(const SpawnRateCall& call, const EmitterFrame& frame,
                                        float& remainder) noexcept {
    const float scaled = call.rate * frame.scalability;
    const float rate = scaled * frame.engineScale;
    const float interval = VmDiv(1.0f, rate);
    const float interpStart = interval * (1.0f - remainder);
    const float active = frame.loopedAge >= 0.0f ? 1.0f : 0.0f;
    const float total = VmMadd(rate * active, frame.deltaTime, remainder);
    const float whole = VmFloor(total);
    remainder = total - whole;
    int32 count = VmF2i(whole);
    if (call.useProbability && !(frame.random <= call.probability)) {
        count = 0;
    }

    EmitterSpawnResult result;
    result.info = {count, interpStart, interval, call.group};
    result.spawned = count > 0;
    return result;
}

// Spawn Burst Instantaneous 한 프레임이다. nz = Spawn Count ≠ 0, Count = f2i(max(f(Spawn Count) ×
// Scalability × Engine 배율, 1)), t0 = Spawn Time − (Age − DeltaTime), 창 = t0 ≥ 0 ∧ Spawn Time −
// Age < 0(이번 프레임 [Age − dt, Age)), 확률을 켜면 ∧ random ≤ 확률, 반복 한도를 켜면 ∧ LoopCount <
// 한도. 출력은 {nz ∧ 창 ? Count : 0, t0, 0, Spawn Group}이다.
inline EmitterSpawnResult SpawnBurstStep(const SpawnBurstCall& call,
                                         const EmitterFrame& frame) noexcept {
    const bool nonZero = call.count != 0;
    const float product = static_cast<float>(call.count) * frame.scalability;
    const float scaled = product * frame.engineScale;
    const int32 count = VmF2i(VmMax(scaled, 1.0f));
    const float age = call.overrideAge ? call.age : frame.loopedAge;
    const float windowStart = age - frame.deltaTime;
    const float start = call.time - windowStart;
    const float sinceAge = call.time - age;
    bool valid = start >= 0.0f && sinceAge < 0.0f;
    if (call.useProbability) {
        valid = valid && frame.random <= call.probability;
    }

    if (call.useLoopLimit) {
        valid = valid && frame.loopCount < call.loopLimit;
    }

    EmitterSpawnResult result;
    result.spawned = nonZero && valid;
    result.info = {result.spawned ? count : 0, start, 0.0f, call.group};
    return result;
}

} // namespace rocks::plume_cook_test
