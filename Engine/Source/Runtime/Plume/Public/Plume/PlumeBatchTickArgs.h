#pragma once

#include <Base/Types.h>
#include <Plume/PlumeEngineFrame.h>

namespace rocks {

// 시스템 묶음 tick 하나의 호스트 값이다(Docs/Design/Plume/08-Simulation/
// 08.16-Pu5bSimulationCore.ko.md 8.16.3·8.16.6절). 호스트(PU5b3)가 시간 += dt를 한 뒤 채운다.
// - worldDeltaTime: 호스트 프레임 dt(Engine.WorldDeltaTime).
// - deltaTime: 시스템 dt(Engine.DeltaTime — 0 이상 유한. 아니면 Tick이 InvalidArgument다).
//   worldDeltaTime도 같다.
// - time·realTime: 호스트 누적 시간(Engine.Time·Engine.RealTime).
// - qualityLevel: Engine.QualityLevel.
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
};

} // namespace rocks
