#pragma once

#include <Base/Types.h>
#include <Plume/PlumeBounds.h>
#include <Plume/PlumeEngineFrame.h>
#include <Plume/PlumeLwcTile.h>
#include <Plume/PlumeTickTime.h>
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
//   scheduler(없으면 직렬). 결과는 옵션과 상관없이 bit로 같다(7장 — 결정성 시험이 바꿔 본다).
// - lwcTileRecache·lwcMaxTilesBeforeReset: tile 다시 정하기 문턱(tile 수 — 0 이하면 판정 안 함,
//   UE fx.LWCTileRecache)과 RebaseOrResetSimulation의 재설정 tile 수(0 이상 — UE 프로젝트 설정).
//   비교는 float다(08.19-Pu5eSpaceAndBounds.ko.md 8.19.3절).
// - boundsDynamicSnap·boundsDynamicExpand·boundsFixedExpand: 시스템 경계 합치기 값(유한, 0 이상 —
//   UE fx.Niagara.EmitterBounds.* CVar, 8.19.4절). PU12에서 CVar로 옮긴다.
// - limitDeltaTime·maxDeltaTimePerTick·maxTickSubsteps·skipTickDeltaTime: 묶음 시간 값(08.20-
//   Pu5fTimeAndDeterminism.ko.md 8.20.2절 — 고정 틱이 아니면 step dt 상한(최대 dt는 유한 > 0),
//   고정 틱 step 수 상한(0 이상), 건너뛸 step dt(유한 0 이상, 0이면 끔)). PU12에서 CVar로 옮긴다.
// 값이 조건을 어기면 Tick이 InvalidArgument다(PlumeBatchTickArgsValid).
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
    float lwcTileRecache = PlumeDefaultLwcTileRecache;
    int32 lwcMaxTilesBeforeReset = PlumeDefaultLwcMaxTilesBeforeReset;
    float boundsDynamicSnap = PlumeDefaultBoundsDynamicSnap;
    float boundsDynamicExpand = PlumeDefaultBoundsDynamicExpand;
    float boundsFixedExpand = PlumeDefaultBoundsFixedExpand;
    bool limitDeltaTime = PlumeDefaultLimitDeltaTime;
    float maxDeltaTimePerTick = PlumeDefaultMaxDeltaTimePerTick;
    int32 maxTickSubsteps = PlumeDefaultMaxTickSubsteps;
    float skipTickDeltaTime = PlumeDefaultSkipTickDeltaTime;
};

// args가 Tick 조건을 지키는가다: dt·worldDt는 0 이상 유한, lwcTileRecache는 유한(NaN·무한 거절 —
// tile 판정이 조용히 늘 거짓이 되지 않게), lwcMaxTilesBeforeReset은 0 이상, 경계 세 값은 0 이상
// 유한이다. 최대 dt는 유한 > 0, substep 상한은 0 이상, 건너뛰기 dt는 유한 0 이상이다.
ROCKS_PLUME_API bool PlumeBatchTickArgsValid(const PlumeBatchTickArgs& args) noexcept;

} // namespace rocks
