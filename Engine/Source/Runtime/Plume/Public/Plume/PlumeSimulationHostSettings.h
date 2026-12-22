#pragma once

#include <Base/Types.h>
#include <Plume/PlumeEngineFrame.h>
#include <PlumeVm/PlumeVmExecution.h>

namespace rocks {

// World 없는 시뮬레이션 호스트 설정이다(Docs/Design/Plume/08-Simulation/
// 08.16-Pu5bSimulationCore.ko.md 8.16.8절).
// - seed: 호스트 난수 stream seed(8.16.4절 — RandomStream(seed, PlumeHostRandomStream)). 같은 seed·
//   같은 호출 차례면 비결정 경로도 bit로 같다.
// - qualityLevel: Engine.QualityLevel.
// - vmOptions·scheduler: 묶음 Tick에 넘기는 VM 실행 옵션과 행 병렬 scheduler(없으면 직렬). 결과는
//   옵션과 상관없이 bit로 같다.
//
// 사용 예:
//   PlumeSimulationHostSettings settings;
//   settings.seed = 7;
//   PlumeSimulationHost host(settings);
//
// 수명: scheduler는 호스트보다 오래 살아야 한다.
struct PlumeSimulationHostSettings {
    uint64 seed = 0;
    int32 qualityLevel = PlumeDefaultQualityLevel;
    PlumeVmExecuteOptions vmOptions;
    WorkerScheduler* scheduler = nullptr;
};

} // namespace rocks
