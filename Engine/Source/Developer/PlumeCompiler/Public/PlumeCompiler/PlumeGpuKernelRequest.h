#pragma once

#include <Core/Containers/Span.h>
#include <PlumeCompiler/PlumeGpuThreadUniform.h>
#include <PlumeCompiler/PlumeIrScript.h>

// HLSL 백엔드 입력이다(Docs/Design/Plume/08-Simulation/08.26-Pu9aHlslBackend.ko.md 8.26.1절). 한
// kernel이 갱신과 생성을 함께 한다: thread i < 이전 인스턴스 수는 update, 그 뒤 생성 수만큼은 spawn
// 하나만 돈다(새 입자는 그 프레임 갱신을 건너뜀 — 8.25.4절).
//
// 사용 예:
//   PlumeGpuKernelRequest request;
//   request.update = &updateIr;
//   request.spawn = &spawnIr;  // NoInterpolation이면 생성 IR, 보간이면 이은 IR
//   request.spawnThreadUniforms = spawnTable;
//
// 수명: 가리키는 IR과 표는 CompilePlumeIrToHlsl이 돌아올 때까지 살아 있어야 한다.
namespace rocks {

struct PlumeGpuKernelRequest {
    // ParticleUpdate IR.
    const PlumeIrScript* update = nullptr;
    // ParticleSpawn 또는 ParticleSpawnInterpolated IR.
    const PlumeIrScript* spawn = nullptr;
    // 생성 IR slot 중 thread가 고르는 것.
    Span<const PlumeGpuThreadUniform> spawnThreadUniforms;
    // 갱신 IR slot 중 thread가 고르는 것(ExecutionCount만).
    Span<const PlumeGpuThreadUniform> updateThreadUniforms;
};

} // namespace rocks
