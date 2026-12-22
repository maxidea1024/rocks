#pragma once

#include <Base/Types.h>

namespace rocks {

// 시스템 인스턴스 하나의 실행 설정이다(Docs/Design/Plume/08-Simulation/
// 08.16-Pu5bSimulationCore.ko.md 8.16.4·8.16.6절).
// - randomSeedOffset: 시드 offset(UE RandomSeedOffset — 컴포넌트 randomSeedOffset, 12장).
//   Engine.System.RandomSeed와 이미터 시드에 더한다(int32 wrap).
//
// 사용 예:
//   auto instance = batch->AddInstance({.randomSeedOffset = 3}, stream);
struct PlumeInstanceSimSettings {
    int32 randomSeedOffset = 0;
};

} // namespace rocks
