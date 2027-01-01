#pragma once

#include <Base/Types.h>

// GPU kernel에서 thread가 고르는 엔진 uniform 값의 종류다(Docs/Design/Plume/08-Simulation/
// 08.26-Pu9aHlslBackend.ko.md 8.26.1절, 08.25-Pu9GpuPlan.ko.md 8.25.4절). CPU는 생성 정보마다 따로
// 실행하며 이 값을 다시 채우지만 GPU는 dispatch 하나라 생성 thread가 자기 생성 정보 칸에서 고른다.
// 컴파일 형식에 uint8로 쓰므로 값을 바꾸지 않는다(08.27-Pu9b1GpuCompileFormat.ko.md 8.27.2절).
//
// 사용 예:
//   const PlumeGpuThreadUniform picked{3, PlumeGpuThreadValue::SpawnInterval};
namespace rocks {

enum class PlumeGpuThreadValue : uint8 {
    // Engine.ExecutionCount(Int) — 생성은 그 생성 정보의 수, 갱신은 이전 인스턴스 수.
    ExecutionCount = 0,
    // Emitter.SpawnInterval(Float).
    SpawnInterval = 1,
    // Emitter.InterpSpawnStartDt(Float).
    InterpStartDt = 2,
    // Emitter.SpawnGroup(Int).
    SpawnGroup = 3,
    // Engine.Emitter.TotalSpawnedParticles(Int) — 프레임 시작 값 + 그 생성 정보의 시작 행.
    TotalSpawnedParticles = 4,
    // 시뮬레이션 단계 반복 정보(Int — 08.32-Pu10aSimulationStages.ko.md 8.32.7절, PUD513): 단계
    // kernel만 고른다(PlumeSelectGpuStageThreadValue). Engine.SimulationStage.IterationIndex·
    // NumIterations·LoopIndex·NumLoops.
    StageIteration = 5,
    StageNumIterations = 6,
    StageLoop = 7,
    StageNumLoops = 8
};

// 값 수다(형식 읽기가 범위를 본다).
inline constexpr uint8 PlumeGpuThreadValueCount = 9;

// thread uniform 표 하나의 칸 수 상한이다: 생성은 0–4 다섯, 갱신은 ExecutionCount 하나, 단계는
// ExecutionCount와 단계 넷이다(엔진 상수마다 uniform이 하나라 칸이 겹치지 않는다).
inline constexpr uint8 PlumeGpuThreadTableMaxEntries = 5;

} // namespace rocks
