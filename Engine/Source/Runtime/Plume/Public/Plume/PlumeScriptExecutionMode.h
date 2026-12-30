#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 이벤트 처리기 스크립트를 어느 입자에 돌리는지다(UE EScriptExecutionMode —
// Docs/Design/Plume/08-Simulation/08.21-Pu5gEvents.ko.md 8.21.2절).
// - EveryParticle: 이벤트 행마다 이미터의 모든 입자에 돌린다.
// - SpawnedParticles: 이벤트 행마다 spawnNumber개를 만들고 새 입자에만 돌린다.
// - SingleParticle: UE도 실행하지 않는다. 편집기 목록에서 빼고 컴파일은 UnsupportedFeature다.
//
// 사용 예:
//   handler.mode = PlumeScriptExecutionMode::SpawnedParticles;
ROCKS_ENUM()
enum class PlumeScriptExecutionMode : uint8 {
    EveryParticle = 0,
    SpawnedParticles = 1,
    SingleParticle = 2,
};

} // namespace rocks
