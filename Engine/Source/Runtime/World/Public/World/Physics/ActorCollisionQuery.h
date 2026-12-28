#pragma once

#include <Base/Types.h>
#include <Collision/CollisionQuery.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// CollisionQuery를 World의 장면 질의로 답한다(Docs/Design/ControlRig 17.2절). actor의 body에는 닿지
// 않는다. 물리 장면이 없는 World면 닿는 것이 없다.
//
// 고르는 값이 잘못됐으면 World에 묻지 않고 InvalidFilter다: 충돌 profile 표에 없는 이름, 물체
// 종류가 하나도 없는 목록(질의 채널만 든 것도). LineTraceFirst는 이때 WorldStatic 채널로 묻는데,
// 그러면 잘못 적은 이름을 알아챌 수 없다.
//
// 수명: world보다 오래 쓰지 않는다. 평가 한 번에 스택에 하나 만든다. 스레드: 만든 게임 스레드에서,
// 물리 step 밖에서만 묻는다.
//
// 사용 예:
//   const ActorCollisionQuery collision(world, GetOwner());
//   options.collision = &collision;   // 이 함수가 끝날 때까지 유효하다
class ROCKS_WORLD_API ActorCollisionQuery final : public CollisionQuery {
public:
    ActorCollisionQuery(const World& world, ObjectHandle actor) noexcept;
    ActorCollisionQuery(const ActorCollisionQuery&) = delete;
    ActorCollisionQuery& operator=(const ActorCollisionQuery&) = delete;

    CollisionTraceResult Trace(const CollisionTrace& trace,
                               CollisionTraceHit& hit) const noexcept override;

    // 닿지 않을 Actor다.
    ObjectHandle IgnoredActor() const noexcept {
        return actor_;
    }

private:
    const World& world_;
    ObjectHandle actor_;
    uint64 thread_;
};

} // namespace rocks
