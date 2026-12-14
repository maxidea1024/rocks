#pragma once

#include <Collision/CollisionTypes.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <ScriptWorld/TraceHit.h>

namespace rocks {

class World;

// Sparks `World.Physics`가 가리키는 객체다(Docs/Design/ScriptRuntime/27-EI5i.ko.md 31.1절 i-D1 —
// Sparks schema 이름 `PhysicsSystem`). ScriptWorldSubsystem이 묶은 World마다 하나 만들어
// ScriptWorldContext의 `physics` 필드에 넣고 world를 채운다. 게임 코드는 만들지 않는다.
//
// 함수는 World 장면 질의(World/Physics/WorldCollision.h)를 부른다. 위치는 월드 좌표 cm다.
//
// 사용 예(Sparks):
//   class Turret : Actor {
//       fn CanSee(target: vec3): bool {
//           let channel = CollisionChannel.Visibility;
//           if (let blocked = World.Physics.Raycast(Location, target, channel)) {
//               return false;
//           }
//
//           return true;
//       }
//   }
//
// WorldOnly가 아니다: World registry에 직접 만드는 transient 객체이고, 문맥 객체의 강한 참조가
// 수명을 쥔다. 저장·복제되지 않는다.
//
// 스레드: World의 게임 스레드에서만 접근한다(질의는 물리 step 밖 — 스크립트 단계는 step과 겹치지
// 않는다).
ROCKS_CLASS(ScriptType)
class ROCKS_SCRIPTWORLD_API ScriptPhysicsSystem : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit ScriptPhysicsSystem(Allocator&) noexcept {
    }

    // from → to에서 channel에 막히는 가장 가까운 hit다(UE LineTraceSingleByChannel — 엔진
    // LineTraceFirst, 질의 응답은 모두 Block, 기본 QueryParams). 막는 hit가 없으면 없음이다. 물리
    // 장면이 없는 World, 비유한 끝점, 길이 0도 없음이다(엔진 규칙 — 경고 없음). World를 놓은 뒤
    // 부르면 없음과 Warning 한 줄이다.
    //
    // 사용 예(Sparks):
    //   let hit = World.Physics.Raycast(from, to, CollisionChannel.Visibility);
    ROCKS_FUNCTION(ScriptCallable, Pure)
    Optional<TraceHit> Raycast(Vec3d from, Vec3d to, CollisionChannel channel) const noexcept;

    // 묶인 World다(ScriptWorldSubsystem이 만들 때 채우고 문맥을 놓을 때 비운다). 게임 코드는 바꾸지
    // 않는다.
    ROCKS_NATIVE() World* world = nullptr;
};

} // namespace rocks
