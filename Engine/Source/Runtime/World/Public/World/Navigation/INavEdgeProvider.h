#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Meta/Annotations.h>
#include <World/Navigation/NavEdgeSegment.h>

namespace rocks {

// 회피가 넘지 않을 경계 선분을 주는 객체다(Docs/Design/AiRuntime 10.7절 — UE
// INavEdgeProviderInterface). AvoidanceManager::SetNavEdgeProvider로 건다(기본 제공자는 없다 — UE도
// 거는 코드가 없다). 막힌 속도를 고를 때 후보 방향이 선분을 가로지르면 그 방향을 건너뛴다.
//
// 사용 예(구현):
//   bool NavEdges(const Vec3d& center, double range, Array<NavEdgeSegment>& out) noexcept override
//   {
//       return out.TryPushBack(NavEdgeSegment{wallStart, wallEnd});
//   }
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_INTERFACE(NativeOnly)
class ROCKS_WORLD_API INavEdgeProvider {
    ROCKS_GENERATED_BODY()

public:
    // center(cm) 둘레 range(cm) 안 선분을 out 끝에 붙인다(UE GetEdges). 할당 실패면 거짓이다(붙인
    // 것까지 쓴다).
    virtual bool NavEdges(const Vec3d& center, double range,
                          Array<NavEdgeSegment>& out) noexcept = 0;

protected:
    ~INavEdgeProvider() = default;
};

} // namespace rocks
