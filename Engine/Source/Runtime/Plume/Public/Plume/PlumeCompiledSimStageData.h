#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Plume/PlumeDirectDispatchElementType.h>
#include <Plume/PlumeGpuDispatchType.h>
#include <Plume/PlumeGpuThreadUniform.h>
#include <Plume/PlumeIterationSource.h>
#include <Plume/PlumeSimStageExecuteBehavior.h>

// 읽은 컴파일 결과의 시뮬레이션 단계 하나다(Docs/Design/Plume/08-Simulation/
// 08.32-Pu10aSimulationStages.ko.md 8.32.9절 GpuKernels 단계 구역). GPU kernel의 켜진 단계
// 차례이고 같은 차례의 단계 스크립트(PlumeCompiledEmitterData::simStageScripts)와 짝이다. PU10b
// 실행기가 dispatch 차원·반복 수·실행 조건을 이것으로 정한다.
// - id·name·source·executeBehavior: 단계 값이다(name은 비어 있을 수 있다).
// - dispatchType·elementType·threadX·threadY·threadZ: dispatch 값이다(Particles는 OneD·
//   NumThreads·64·1·1).
// - writesParticles·partialParticleUpdate·writesAlive: 입자 쓰기 표지다(8.32.6절).
// - stateIteration·stateComponent·stateMin·stateMax: 상태 반복이면 int32 성분 번호와 닫힌
//   범위다(아니면 거짓·−1·0·0).
// - enabledBinding: 실행 조건 bool 매개변수의 풀린 이름이다(빈 글 = 늘 켜짐).
// - numIterations·numIterationsBinding: 반복 수 기본값(0–32767)과 매개변수의 풀린 이름이다.
// - elementCountX·Y·Z·elementCountBindingX·Y·Z: DirectSet 원소 수 기본값과 풀린 이름이다(차원이
//   쓰지 않는 칸과 Particles 단계는 1·빈 글 — UE 실행기 기본 (1, 1, 1)).
// - iterationPort: 반복 포트 이름이다(형식 판 14에서는 늘 빈 글).
// - uniformSlots: 단계 IR uniform slot 수다(단계 스크립트 stats.uniformCount와 같다).
// - threadUniforms: thread가 고르는 uniform slot 표(slot 차례)다.
// - setAttributes: 부분 쓰기 입자 layout 변수 번호(엄격 오름차순 — partial일 때만)다.
//
// 사용 예:
//   for (const PlumeCompiledSimStageData& stage : emitter.gpuKernel.stages) {
//       Dispatch(stage.dispatchType, stage.threadX, stage.threadY, stage.threadZ);
//   }
//
// 수명: 값 타입이다(옮길 수 있고 복사할 수 없다).
namespace rocks {

struct ROCKS_PLUME_API PlumeCompiledSimStageData {
    PlumeCompiledSimStageData() noexcept;
    PlumeCompiledSimStageData(PlumeCompiledSimStageData&& other) noexcept = default;
    PlumeCompiledSimStageData& operator=(PlumeCompiledSimStageData&& other) noexcept = default;
    PlumeCompiledSimStageData(const PlumeCompiledSimStageData&) = delete;
    PlumeCompiledSimStageData& operator=(const PlumeCompiledSimStageData&) = delete;

    Guid id;
    String name;
    PlumeIterationSource source = PlumeIterationSource::Particles;
    PlumeSimStageExecuteBehavior executeBehavior = PlumeSimStageExecuteBehavior::Always;
    PlumeGpuDispatchType dispatchType = PlumeGpuDispatchType::OneD;
    PlumeDirectDispatchElementType elementType = PlumeDirectDispatchElementType::NumThreads;
    uint32 threadX = 64;
    uint32 threadY = 1;
    uint32 threadZ = 1;
    bool writesParticles = false;
    bool partialParticleUpdate = false;
    bool writesAlive = false;
    bool stateIteration = false;
    int32 stateComponent = -1;
    int32 stateMin = 0;
    int32 stateMax = 0;
    String enabledBinding;
    int32 numIterations = 1;
    String numIterationsBinding;
    int32 elementCountX = 1;
    int32 elementCountY = 1;
    int32 elementCountZ = 1;
    String elementCountBindingX;
    String elementCountBindingY;
    String elementCountBindingZ;
    String iterationPort;
    uint32 uniformSlots = 0;
    Array<PlumeGpuThreadUniform> threadUniforms;
    Array<uint16> setAttributes;
};

} // namespace rocks
