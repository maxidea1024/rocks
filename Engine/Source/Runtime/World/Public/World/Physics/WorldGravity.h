#pragma once

namespace rocks {

// 물리 장면이 없는 World의 기본 중력 가속도(cm/s², −Z — UE UPhysicsSettings::DefaultGravityZ,
// PhysicsSettingsCore.cpp:29)다. 물리 장면이 있으면 프로젝트 기본은 장면의 DefaultGravityZ이고,
// WorldSettings override가 둘 다 덮는다(Docs/Design/WorldSettings 3.4.3절).
inline constexpr double DefaultGravityZ = -980.0;

} // namespace rocks
