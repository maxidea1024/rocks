#pragma once

namespace rocks {

// 물리 장면이 없는 World의 중력 가속도(cm/s², −Z — UE UPhysicsSettings::DefaultGravityZ,
// PhysicsSettingsCore.cpp:29)다. 물리 장면이 있으면 World::GravityZ는 장면 설정 값이다
// (Docs/Design/EngineRuntime 34.2절 ERD82).
inline constexpr double DefaultGravityZ = -980.0;

} // namespace rocks
