#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumeGpuThreadUniform.h>
#include <PlumeCompiler/PlumeGpuKernelExternal.h>
#include <PlumeCompiler/PlumeGpuKernelStage.h>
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
//   request.updateExternals = updateExternals;  // 포트 GPU 함수(08.28.2절 4항)
//   request.includes = includes;
//   request.portWords = 7;
//   request.stages = stages;  // 시뮬레이션 단계(08.32.7절 — 없으면 단계 없는 원문)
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
    // 두 IR의 외부 함수 칸(IR 외부 번호 차례 — 수가 ExternalCount()와 같음).
    Span<const PlumeGpuKernelExternal> spawnExternals;
    Span<const PlumeGpuKernelExternal> updateExternals;
    // 쓰는 포트 include(byte 순 정렬·중복 없음, /로 시작).
    Span<const StringView> includes;
    // 포트 구역 word 수(PlumeGpuKernelMaxPortWords 이하 — 0이면 포트 없음). 단계 포트도 같은
    // 구역이다.
    uint32 portWords = 0;
    // 켜진 시뮬레이션 단계(단계 차례, PlumeGpuKernelMaxStages 이하 —
    // 08.32-Pu10aSimulationStages.ko.md 8.32.7절).
    Span<const PlumeGpuKernelStage> stages;
};

// 단계 수 상한이다(UE SimulationStageBodyMax — 8.32.4절).
inline constexpr usize PlumeGpuKernelMaxStages = 100;

} // namespace rocks
