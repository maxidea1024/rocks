#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Plume/PlumeCompiledEventGeneratorData.h>
#include <Plume/PlumeCompiledEventHandlerData.h>
#include <Plume/PlumeCompiledGpuKernelData.h>
#include <Plume/PlumeCompiledScriptData.h>
#include <Plume/PlumeDataSetLayout.h>

// 읽은 컴파일 결과의 이미터 하나다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.11-Composition.ko.md PU4e3 EmitterScripts·ParticleLayouts 구역). 시스템 slot 순서다.
// - enabled가 거짓이면 스크립트 둘·처리기 스크립트·단계 스크립트·생성기·처리기와 particleLayout이
//   비어 있다.
// - particleLayout: 입자 데이터셋 배치(저장 타입 — 압축 속성은 half)다. 영속 ID 표지는
//   persistentIds와 같다.
// - executionState·spawnInfos: 인스턴스 layout(PlumeCompiledSystemData::instanceLayout)의 변수
//   번호다(실행 상태 열·생성 정보 열).
// - eventHandlerScripts·eventHandlers: 처리기 차례로 짝인 처리기 스크립트(role ParticleEvent)와
//   처리기다(Docs/Design/Plume/08-Simulation/08.21-Pu5gEvents.ko.md 8.21.4절).
// - eventGenerators: 이 이미터가 쓰는 이벤트(이름 바이트 차례)다.
// - simStageScripts: 켜진 시뮬레이션 단계 스크립트(role ParticleSimulationStage — 단계 차례)다.
//   GPU kernel의 stages와 같은 차례로 짝이고(Docs/Design/Plume/08-Simulation/
//   08.32-Pu10aSimulationStages.ko.md 8.32.9절), kernel이 없는 이미터는 비어 있다. CPU VM은
//   불러오지 않는다.
// - hasGpuKernel·gpuKernel: GPU 이미터의 시뮬레이션 kernel이다(Docs/Design/Plume/08-Simulation/
//   08.27-Pu9b1GpuCompileFormat.ko.md 8.27.3절 GpuKernels 구역). CPU 이미터는 hasGpuKernel이
//   거짓이고 gpuKernel이 비어 있다.
//
// 사용 예:
//   for (const PlumeCompiledEmitterData& emitter : data.emitters) {
//       if (emitter.enabled) { Allocate(emitter.particleLayout); }
//   }
//
// 수명: 값 타입이다(옮길 수 있고 복사할 수 없다).
namespace rocks {

struct ROCKS_PLUME_API PlumeCompiledEmitterData {
    PlumeCompiledEmitterData() noexcept;
    PlumeCompiledEmitterData(PlumeCompiledEmitterData&& other) noexcept = default;
    PlumeCompiledEmitterData& operator=(PlumeCompiledEmitterData&& other) noexcept = default;
    PlumeCompiledEmitterData(const PlumeCompiledEmitterData&) = delete;
    PlumeCompiledEmitterData& operator=(const PlumeCompiledEmitterData&) = delete;

    Guid id;
    String name;
    bool enabled = false;
    bool persistentIds = false;
    PlumeCompiledScriptData particleSpawn;
    PlumeCompiledScriptData particleUpdate;
    PlumeDataSetLayout particleLayout;
    int32 executionState = -1;
    Array<int32> spawnInfos;
    Array<PlumeCompiledScriptData> eventHandlerScripts;
    Array<PlumeCompiledEventGeneratorData> eventGenerators;
    Array<PlumeCompiledEventHandlerData> eventHandlers;
    Array<PlumeCompiledScriptData> simStageScripts;
    bool hasGpuKernel = false;
    PlumeCompiledGpuKernelData gpuKernel;
};

} // namespace rocks
