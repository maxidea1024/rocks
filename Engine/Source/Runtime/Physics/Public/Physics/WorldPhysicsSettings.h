#pragma once

#include <Physics/PhysicsSettings.h>

namespace rocks {

class World;

// World의 물리 장면이 쓰는 설정의 사본이다. World의 설정 문맥에 등록된 값이고, 문맥이 없거나
// 등록하지 않았으면 기본값이다. 물리 장면과 같은 규칙으로 형상을 만드는 쪽(navmesh 수집, 형상 미리
// 만들기)이 쓴다. World의 게임 스레드에서 부른다.
//
// 사용 예:
//   const PhysicsSettings settings = WorldPhysicsSettings(world);
//   job.settings = settings;   // 사본이므로 작업 스레드에 넘겨도 된다
ROCKS_PHYSICS_API PhysicsSettings WorldPhysicsSettings(const World& world) noexcept;

} // namespace rocks
