#pragma once

#include <Base/Types.h>

// GPU kernel에서 thread가 고르는 엔진 uniform 값의 종류다(Docs/Design/Plume/08-Simulation/
// 08.26-Pu9aHlslBackend.ko.md 8.26.1절, 08.25-Pu9GpuPlan.ko.md 8.25.4절). CPU는 생성 정보마다 따로
// 실행하며 이 값을 다시 채우지만 GPU는 dispatch 하나라 생성 thread가 자기 생성 정보 칸에서 고른다.
//
// 사용 예:
//   const PlumeGpuThreadUniform picked{3, PlumeGpuThreadValue::SpawnInterval};
namespace rocks {

enum class PlumeGpuThreadValue : uint8 {
    // Engine.ExecutionCount(Int) — 생성은 그 생성 정보의 수, 갱신은 이전 인스턴스 수.
    ExecutionCount,
    // Emitter.SpawnInterval(Float).
    SpawnInterval,
    // Emitter.InterpSpawnStartDt(Float).
    InterpStartDt,
    // Emitter.SpawnGroup(Int).
    SpawnGroup,
    // Engine.Emitter.TotalSpawnedParticles(Int) — 프레임 시작 값 + 그 생성 정보의 시작 행.
    TotalSpawnedParticles
};

} // namespace rocks
