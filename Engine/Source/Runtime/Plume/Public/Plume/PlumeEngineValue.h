#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumeEngineValueContext.h>

namespace rocks {

// 엔진 상수 테이블(PlumeEngineConstants — 53개) 값마다 하나인 공급 종류다(Docs/Design/Plume/
// 08-Simulation/08.16-Pu5bSimulationCore.ko.md 8.16.3절). 이름 → 종류는 PlumeFindEngineValue가
// 찾는다(테이블 차례에 기대지 않는다). 새 엔진 상수를 더하면 여기와 공급 함수를 함께 더한다(시험이
// 테이블 전체를 돈다).
enum class PlumeEngineValue : uint8 {
    WorldDeltaTime,
    DeltaTime,
    InverseDeltaTime,
    Time,
    RealTime,
    QualityLevel,
    OwnerPosition,
    OwnerScale,
    OwnerVelocity,
    OwnerSystemXAxis,
    OwnerSystemYAxis,
    OwnerSystemZAxis,
    OwnerLwcTile,
    ExecIndex,
    EmitterId,
    OwnerRotation,
    OwnerLocalToWorld,
    OwnerWorldToLocal,
    OwnerLocalToWorldTransposed,
    OwnerWorldToLocalTransposed,
    OwnerLocalToWorldNoScale,
    OwnerWorldToLocalNoScale,
    OwnerLodDistance,
    OwnerLodDistanceFraction,
    OwnerTimeSinceRendered,
    OwnerExecutionState,
    ExecutionCount,
    EmitterNumParticles,
    EmitterSimulationPosition,
    EmitterTotalSpawnedParticles,
    EmitterSpawnCountScale,
    SystemNumEmittersAlive,
    SystemSignificanceIndex,
    SystemRandomSeed,
    SystemCurrentTimeStep,
    SystemNumTimeSteps,
    SystemTimeStepFraction,
    SystemNumParticles,
    SystemNumEmitters,
    NumSystemInstances,
    GlobalSpawnCountScale,
    GlobalSystemCountScale,
    SystemAge,
    SystemTickCount,
    EmitterAge,
    EmitterLocalSpace,
    EmitterDeterminism,
    EmitterOverrideGlobalSpawnCountScale,
    EmitterRandomSeed,
    EmitterInstanceSeed,
    EmitterSpawnGroup,
    EmitterSpawnInterval,
    EmitterInterpSpawnStartDt,
    // 시뮬레이션 단계 반복 정보(Rocks 이름 — 단계 스크립트만 읽고 GPU thread 값이 고른다,
    // 08.32.6절 PUD513). CPU는 단계를 돌리지 않으므로 공급하지 않는다(0).
    SimStageIterationIndex,
    SimStageNumIterations,
    SimStageLoopIndex,
    SimStageNumLoops,
};

// 공급 종류 수다(= PlumeEngineConstantCount — 시험이 확인한다).
inline constexpr usize PlumeEngineValueCount = 57;

// 엔진 상수 이름의 공급 종류다(이름은 정확히 같아야 한다 — 엔진 상수 테이블 찾기와 같다).
// 오류: NotFound(테이블 밖 이름).
//
// 사용 예:
//   auto value = PlumeFindEngineValue("Engine.DeltaTime"); // PlumeEngineValue::DeltaTime
ROCKS_PLUME_API Result<PlumeEngineValue> PlumeFindEngineValue(StringView constantName) noexcept;

// 엔진 값 성분 하나의 VM slot bit다(float는 bit 그대로, int·enum은 값, bool은 참 −1·거짓 0).
// 성분 차례는 엔진 상수 타입의 컴파일러 성분 차례다(행렬은 m[0..15] — UE FMatrix44f 원소 차례).
// 성분 번호가 그 타입 성분 수 이상이면 0이다. Engine.ExecIndex는 VM 내장이라 공급하지 않는다(0).
//
// 사용 예:
//   const PlumeEngineValueContext context{&frame, -1, true};
//   const uint32 bits = PlumeEngineValueBits(PlumeEngineValue::DeltaTime, context, 0);
ROCKS_PLUME_API uint32 PlumeEngineValueBits(PlumeEngineValue value,
                                            const PlumeEngineValueContext& context,
                                            uint32 component) noexcept;

} // namespace rocks
