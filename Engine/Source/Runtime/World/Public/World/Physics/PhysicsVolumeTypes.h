#pragma once

#include <Base/Types.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// 기본 물리 볼륨의 값이다(Docs/Design/EngineRuntime 35.14절 — UE ADefaultPhysicsVolume, 값은
// UPhysicsSettingsCore::DefaultTerminalVelocity·DefaultFluidFriction, priority는
// UWorld::InternalGetDefaultPhysicsVolume). 종단 속도는 cm/s다.
inline constexpr double DefaultPhysicsVolumeTerminalVelocity = 4000.0;
inline constexpr double DefaultPhysicsVolumeFluidFriction = 0.3;
inline constexpr int32 DefaultPhysicsVolumePriority = -1000000;

// 물리 볼륨 하나의 값이다(UE APhysicsVolume 필드). 이동 컴포넌트가 읽는다.
struct PhysicsVolumeProperties {
    // 떨어지는 캐릭터의 종단 속도(cm/s)다.
    double terminalVelocity = DefaultPhysicsVolumeTerminalVelocity;
    // 볼륨 안을 지나는 캐릭터 이동에 거는 유체 마찰이다.
    double fluidFriction = DefaultPhysicsVolumeFluidFriction;
    // 물 같은 유체인지다(참이면 캐릭터가 헤엄친다).
    bool waterVolume = false;
    // 겹친 볼륨 가운데 큰 값이 이긴다.
    int32 priority = DefaultPhysicsVolumePriority;
};

// 기본 물리 볼륨(null handle)의 값이다.
inline PhysicsVolumeProperties DefaultPhysicsVolumeProperties() noexcept {
    return PhysicsVolumeProperties{};
}

// volume(PhysicsVolume Actor)의 값이다. null·사라진 handle·PhysicsVolume이 아닌 handle은 기본
// 볼륨 값이다(UE GetPhysicsVolume이 무효 볼륨 대신 기본 볼륨을 준다).
//
// 사용 예:
//   const PhysicsVolumeProperties water = ResolvePhysicsVolume(world, scene.PhysicsVolumeHandle());
//   if (water.waterVolume) { ... }
ROCKS_WORLD_API PhysicsVolumeProperties ResolvePhysicsVolume(World& world,
                                                             ObjectHandle volume) noexcept;

} // namespace rocks
