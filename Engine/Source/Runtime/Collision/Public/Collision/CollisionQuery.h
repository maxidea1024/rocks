#pragma once

#include <Collision/CollisionTrace.h>
#include <Collision/CollisionTraceResult.h>

namespace rocks {

// World를 모르는 코드(rig와 애니메이션 그래프의 노드)가 충돌을 묻는 길이다(Docs/Design/ControlRig
// 17.1절). World 모듈의 ActorCollisionQuery가 답한다.
//
// 수명: 받은 포인터는 한 번의 평가 동안만 쓴다. 스레드: 답하는 쪽이 정한다. ActorCollisionQuery는
// 게임 스레드에서만 부른다.
//
// 사용 예(발밑의 땅):
//   CollisionTrace trace;
//   trace.start = foot + Vec3d(0.0, 0.0, 50.0);
//   trace.end = foot - Vec3d(0.0, 0.0, 50.0);
//   CollisionTraceHit hit;
//   if (query.Trace(trace, hit) == CollisionTraceResult::Hit) {
//       foot.z = hit.position.z;
//   }
class CollisionQuery {
public:
    // Hit일 때만 hit를 채운다. trace의 자리와 반지름은 유한해야 한다.
    virtual CollisionTraceResult Trace(const CollisionTrace& trace,
                                       CollisionTraceHit& hit) const noexcept = 0;

protected:
    CollisionQuery() noexcept = default;
    CollisionQuery(const CollisionQuery&) noexcept = default;
    CollisionQuery& operator=(const CollisionQuery&) noexcept = default;
    ~CollisionQuery() noexcept = default;
};

} // namespace rocks
