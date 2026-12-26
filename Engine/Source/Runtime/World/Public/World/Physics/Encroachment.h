#pragma once

#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

// Actor를 놓을 자리를 찾는다(Docs/Design/PhysicsModule 5.6절).
namespace rocks {

class World;

// 형상을 이만큼 줄여 겹침을 본다(cm — UE p.EncroachEpsilon). 벽에 딱 붙은 자리는 막힌 것이 아니다.
inline constexpr double EncroachEpsilon = 0.15;

// actor의 루트를 location(cm)과 rotation에 놓으면 막는 것과 겹치는지다(UE
// UWorld::EncroachingBlockingGeometry). 이동 컴포넌트가 있으면 그것이 옮기는 컴포넌트만, 없으면
// 루트와 그 아래를 모두 본다. 루트 아래에 붙어 함께 옮겨지는 Actor는 보지 않는다.
//
// adjustment를 주면 빠져나갈 방향과 거리(cm)를 쓴다. 겹치지 않거나 셀 수 없으면 0이다. 주지 않으면
// 처음 겹침에서 끝나므로 더 빠르다.
//
// 사용 예:
//   const auto blocked = EncroachesBlockingGeometry(world, crate, spot, Quatd::Identity());
//   if (blocked && !blocked.Value()) { ... }   // 놓을 수 있다
//
// 오류: 이 World의 살아 있는 Actor가 아니면 StaleHandle, 유한하지 않은 자리면 InvalidArgument, 할당
// 실패. 루트가 없으면 겹치지 않는 것이다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_WORLD_API Result<bool> EncroachesBlockingGeometry(World& world, ObjectHandle actor,
                                                        const Vec3d& location,
                                                        const Quatd& rotation,
                                                        Vec3d* adjustment = nullptr) noexcept;

// location이나 그 가까이에서 actor를 놓을 수 있는 루트의 자리(cm)다. 없으면 빈 값이다(UE
// UWorld::FindTeleportSpot). 옮기지 않는다. 옮기려면 Actor::TeleportTo를 쓴다. 오류는 위와 같다.
//
// 사용 예:
//   const auto spot = FindTeleportSpot(world, pawn, start, facing);
//   if (spot && spot.Value().HasValue()) { ... }
ROCKS_WORLD_API Result<Optional<Vec3d>> FindTeleportSpot(World& world, ObjectHandle actor,
                                                         const Vec3d& location,
                                                         const Quatd& rotation) noexcept;

} // namespace rocks
