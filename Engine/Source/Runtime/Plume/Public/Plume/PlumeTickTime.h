#pragma once

#include <Base/Types.h>

namespace rocks {

// 묶음 시간 기본값이다(Docs/Design/Plume/08-Simulation/08.20-Pu5fTimeAndDeterminism.ko.md
// 8.20.2절). PU12에서 CVar·프로젝트 설정으로 옮긴다.
// - PlumeDefaultLimitDeltaTime·PlumeDefaultMaxDeltaTimePerTick: UE 프로젝트 설정
//   bLimitDeltaTime(참)·MaxDeltaTimePerTick(0.125초). 고정 틱이 아닌 시스템의 step dt 상한이다.
// - PlumeDefaultMaxTickSubsteps: UE fx.Niagara.SystemSimulation.MaxTickSubsteps(100). 고정 틱 한
//   프레임의 step 수 상한이다.
// - PlumeDefaultSkipTickDeltaTime: UE fx.Niagara.SystemSimulation.SkipTickDeltaSeconds(0 —
//   끔). 0보다 크면 step dt가 그 값 이하인 step을 건너뛴다.
inline constexpr bool PlumeDefaultLimitDeltaTime = true;
inline constexpr float PlumeDefaultMaxDeltaTimePerTick = 0.125f;
inline constexpr int32 PlumeDefaultMaxTickSubsteps = 100;
inline constexpr float PlumeDefaultSkipTickDeltaTime = 0.0f;

// warmup·전진 dt 하한이다(UE SMALL_NUMBER 1e-8 — dt가 이 값 이하면 warmup·AdvanceSimulationByTime이
// 돌지 않는다).
inline constexpr float PlumeMinAdvanceDeltaTime = 1.0e-8f;

} // namespace rocks
