#pragma once

#include <Base/Types.h>
#include <Plume/PlumeEngineFrame.h>
#include <PlumeVm/PlumeVmExecution.h>

namespace rocks {

// 시스템 묶음 tick 하나의 호스트 값이다(Docs/Design/Plume/08-Simulation/
// 08.16-Pu5bSimulationCore.ko.md 8.16.3·8.16.6절). 호스트(PlumeSimulationHost)가 시간 += dt를 한 뒤
// 채운다.
// - worldDeltaTime: 호스트 프레임 dt(Engine.WorldDeltaTime).
// - deltaTime: 시스템 dt(Engine.DeltaTime — 0 이상 유한. 아니면 Tick이 InvalidArgument다).
//   worldDeltaTime도 같다.
// - time·realTime: 호스트 누적 시간(Engine.Time·Engine.RealTime).
// - qualityLevel: Engine.QualityLevel.
// - vmOptions·scheduler: 시스템·입자 스크립트 VM 실행 옵션(chunk 행 수·폭)과 행 병렬
// scheduler(없으면
//   직렬). 결과는 옵션과 상관없이 bit로 같다(7장 — 결정성 시험이 바꿔 본다).
//
// 사용 예:
//   PlumeBatchTickArgs args;
//   args.deltaTime = args.worldDeltaTime = 1.0f / 60.0f;
//   args.time = args.realTime = elapsed;
//   batch->Tick(args);
struct PlumeBatchTickArgs {
    float worldDeltaTime = 0.0f;
    float deltaTime = 0.0f;
    float time = 0.0f;
    float realTime = 0.0f;
    int32 qualityLevel = PlumeDefaultQualityLevel;
    PlumeVmExecuteOptions vmOptions;
    WorkerScheduler* scheduler = nullptr;
};

} // namespace rocks
