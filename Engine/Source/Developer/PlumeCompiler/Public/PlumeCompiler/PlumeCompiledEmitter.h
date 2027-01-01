#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Plume/PlumeDataSetLayout.h>
#include <Plume/PlumeGpuKernelPort.h>
#include <Plume/PlumeGpuThreadUniform.h>
#include <PlumeCompiler/PlumeCompiledEventGenerator.h>
#include <PlumeCompiler/PlumeCompiledEventHandler.h>
#include <PlumeCompiler/PlumeCompiledScript.h>
#include <PlumeCompiler/PlumeCompiledSimStageInfo.h>
#include <PlumeCompiler/PlumeCompiledSimStageLoop.h>
#include <PlumeCompiler/PlumeGpuKernel.h>

// 시스템 합성 결과의 이미터 slot 하나다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.11-Composition.ko.md PU4e2 결과).
// - particleSpawn·particleUpdate: 입자 단계 컴파일 결과다. 비활성 이미터·이미터 검사 오류면 비어
//   있다(succeeded 거짓, 메시지 없음).
// - particleLayout: 입자 데이터셋 layout이다(모은 입자 속성 — 이름 순). 입자 생성(보간 생성
//   link 뒤 포함)·갱신·처리기 스크립트의 데이터셋 0 layout과 같다.
// - trimmedAttributes: 다듬기가 버린 입자 속성 이름이다(이름 순 — PU4e2b).
// - executionState: 인스턴스 layout의 <이름>.ExecutionState(PlumeExecutionState 타입) 번호다.
//   없으면 -1이고 런타임은 Disabled로 본다(EmitterStateNotWritten Warning).
// - spawnInfos: 인스턴스 layout 가운데 이름이 <이름>.로 시작하고 타입이 PlumeSpawnInfo인 변수
//   번호(layout 순서 — 타입이 등록되기 전에는 비어 있다).
// - eventHandlerScripts·eventHandlers: 처리기 스크립트(role ParticleEvent)와 처리기 값이다(요청
//   eventHandlers 차례 — 같은 번호가 짝, 08.21.3절). 비활성 이미터면 비어 있다.
// - simStageScripts·simStageInfos: 켜진 시뮬레이션 단계 스크립트(role ParticleSimulationStage)와
//   결과 정보다(요청 simStages의 켜진 단계 차례 — 08.32.6절). 스크립트는 켜진 이미터면 채우고,
//   정보는 단계 스크립트가 모두 성공한 GPU 이미터에만 있다.
// - simStageLoops: 묶음 반복 실행 구간이다(08.32.9.2절 — 단계 스크립트가 모두 성공한 활성 GPU
//   이미터만, 단계가 없으면 {1, "", 0, 0} 하나). 형식은 kernel이 있을 때만 싣는다.
// - eventGenerators: 입자 생성·갱신이 쓰는 이벤트 생성기다(이름 바이트 차례). 두 스크립트가 모두
//   성공했을 때만 채운다.
// - hasGpuKernel·gpuKernel·gpuSpawnThreads·gpuUpdateThreads: GPU 이미터의 시뮬레이션 kernel과
//   그 thread uniform 표다(Docs/Design/Plume/08-Simulation/08.27-Pu9b1GpuCompileFormat.ko.md
//   8.27.1절 6항). 켜진 GPU 이미터이고 결과에 Error가 없을 때만 있다.
// - gpuStageThreads: 켜진 단계마다의 thread uniform 표다(simStageScripts 차례 — ExecutionCount와
//   단계 반복 정보 넷, 08.32-Pu10aSimulationStages.ko.md 8.32.7절). kernel이 있을 때만 채운다.
// - gpuPorts: kernel 포트 구역 칸(08.28-Pu9g1PortGpuFunctions.ko.md 8.28.2절 3항 — 쪽 번호 차례:
//   생성 0, 갱신 1, 단계 n은 1 + n). kernel이 있을 때만 채운다.
//
// 수명: 값 타입이다(옮길 수 있고 복사할 수 없다). Name은 요청 등록표 pool의 이름이다.
namespace rocks {

struct ROCKS_PLUMECOMPILER_API PlumeCompiledEmitter {
    PlumeCompiledEmitter() noexcept;
    PlumeCompiledEmitter(PlumeCompiledEmitter&& other) noexcept = default;
    PlumeCompiledEmitter& operator=(PlumeCompiledEmitter&& other) noexcept = default;
    PlumeCompiledEmitter(const PlumeCompiledEmitter&) = delete;
    PlumeCompiledEmitter& operator=(const PlumeCompiledEmitter&) = delete;

    Guid id;
    String name;
    bool enabled = false;
    bool persistentIds = false;
    PlumeCompiledScript particleSpawn;
    PlumeCompiledScript particleUpdate;
    PlumeDataSetLayout particleLayout;
    Array<Name> trimmedAttributes;
    int32 executionState = -1;
    Array<int32> spawnInfos;
    Array<PlumeCompiledScript> eventHandlerScripts;
    Array<PlumeCompiledEventHandler> eventHandlers;
    Array<PlumeCompiledEventGenerator> eventGenerators;
    Array<PlumeCompiledScript> simStageScripts;
    Array<PlumeCompiledSimStageInfo> simStageInfos;
    Array<PlumeCompiledSimStageLoop> simStageLoops;
    bool hasGpuKernel = false;
    PlumeGpuKernel gpuKernel;
    Array<PlumeGpuThreadUniform> gpuSpawnThreads;
    Array<PlumeGpuThreadUniform> gpuUpdateThreads;
    Array<Array<PlumeGpuThreadUniform>> gpuStageThreads;
    Array<PlumeGpuKernelPort> gpuPorts;
};

} // namespace rocks
