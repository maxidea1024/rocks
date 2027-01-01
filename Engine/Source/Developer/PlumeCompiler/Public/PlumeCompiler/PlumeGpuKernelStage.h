#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Plume/PlumeGpuThreadUniform.h>
#include <PlumeCompiler/PlumeCompiledSimStageInfo.h>
#include <PlumeCompiler/PlumeGpuKernelExternal.h>
#include <PlumeCompiler/PlumeIrScript.h>

// HLSL 백엔드 요청의 시뮬레이션 단계 하나다(Docs/Design/Plume/08-Simulation/
// 08.32-Pu10aSimulationStages.ko.md 8.32.7절). 백엔드는 단계마다 퍼뮤테이션 PLUME_SIMULATION_STAGE
// = n(1부터)의 함수 PlumeStage<n>과 엔트리를 낸다.
//
// 사용 예:
//   PlumeGpuKernelStage stage;
//   stage.ir = &script.ir;
//   stage.threadUniforms = threads;  // PlumeSelectGpuStageThreadValue로 고른 slot 오름차순 표
//   stage.externals = externals;     // 포트 GPU 함수(쪽 번호 1 + n)
//   stage.info = &info;              // 단계 결과 정보(원천·쓰기·상태 반복)
//   stage.partialSlots = slots;      // 부분 쓰기 저장 행 자리
//
// 수명: 가리키는 IR·표·정보는 CompilePlumeIrToHlsl이 돌아올 때까지 살아 있어야 한다.
namespace rocks {

struct PlumeGpuKernelStage {
    // ParticleSimulationStage IR.
    const PlumeIrScript* ir = nullptr;
    // IR slot 중 thread가 고르는 것(ExecutionCount·단계 반복 정보 넷만).
    Span<const PlumeGpuThreadUniform> threadUniforms;
    // IR 외부 함수 칸(IR 외부 번호 차례 — 수가 ExternalCount()와 같음).
    Span<const PlumeGpuKernelExternal> externals;
    // 단계 결과 정보(원천·dispatch 차원·원소 뜻·쓰기·부분 쓰기·상태 반복).
    const PlumeCompiledSimStageInfo* info = nullptr;
    // 부분 쓰기일 때 저장할 row 자리(엄격 오름차순 — float 성분, int 성분, half 성분 차례). 부분
    // 쓰기가 아니면 비어 있다.
    Span<const uint16> partialSlots;
};

} // namespace rocks
