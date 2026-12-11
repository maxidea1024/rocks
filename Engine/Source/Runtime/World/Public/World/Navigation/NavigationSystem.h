#pragma once

#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <World/Navigation/NavAgentProperties.h>
#include <World/Navigation/NavElementChange.h>
#include <World/Navigation/NavLocation.h>
#include <World/Navigation/NavPathQuery.h>
#include <World/Navigation/NavPathResult.h>
#include <World/Navigation/NavRaycastResult.h>

namespace rocks {

class PrimitiveComponent;
struct NavQueryFilter;
class RandomStream;

// World가 부르는 내비게이션 접점이다(Docs/Design/Navigation 4.6절 NV2a — UE UNavigationSystemV1의
// 질의 몫). World 모듈은 navmesh를 모르므로 이 추상 클래스만 알고, 구현은 Navigation 모듈의
// NavigationWorldSubsystem이다(물리 PhysicsScene과 같은 구조). 접점이 없는 World에서
// World::GetNavigationSystem()은 nullptr이다.
//
// 질의는 agent 값으로 지원 agent의 navmesh 하나를 고른다(UE GetNavDataForProps — 4.6절 NV2e).
// 뜻과 결과는 Docs/Design/Navigation 3장과 같다. 고른 agent의 navmesh가 없으면 경로·raycast는
// Error, 투영·임의 점은 NotReady다(Warning). 결과 배열은 Navigation 모듈의 프로세스 수명
// 할당기로 만든다(쓰는 쪽은 할당기를 넘기지 않는다). filter 인자는 질의 filter다(3.6절 — null이면
// 고른 navmesh의 기본 filter, 호출 동안 살아 있어야 한다. 경로는 NavPathQuery::filter).
//
// 사용 예:
//   if (NavigationSystem* navigation = world.GetNavigationSystem()) {
//       NavPathQuery query;
//       query.start = from;
//       query.end = to;
//       NavPathResult path = navigation->FindPath(query, agent);
//   }
//
// 스레드: World의 게임 스레드에서만 부른다.
class NavigationSystem {
public:
    virtual ~NavigationSystem() = default;

    // 경로를 찾는다(3.2절).
    virtual NavPathResult FindPath(const NavPathQuery& query,
                                   const NavAgentProperties& agent = {}) noexcept = 0;

    // 점을 navmesh에 투영한다(3.3절). extent가 없으면 agent 기본 범위다. 오류: 비유한·음수
    // 인자(InvalidArgument), 찾지 못함(NotFound), navmesh 없음(NotReady).
    virtual Result<NavLocation> ProjectPoint(const Vec3d& point, const Optional<Vec3d>& extent = {},
                                             const NavAgentProperties& agent = {},
                                             const NavQueryFilter* filter = nullptr) noexcept = 0;

    // navmesh 위를 start에서 end로 걷는다(3.4절).
    virtual NavRaycastResult Raycast(const Vec3d& start, const Vec3d& end,
                                     const NavAgentProperties& agent = {},
                                     const NavQueryFilter* filter = nullptr) noexcept = 0;

    // origin에서 이어진 navmesh 위 임의 점을 고른다(3.5절). 오류는 ProjectPoint와 같다.
    virtual Result<NavLocation>
    RandomReachablePointInRadius(const Vec3d& origin, double radius, RandomStream& random,
                                 const NavAgentProperties& agent = {},
                                 const NavQueryFilter* filter = nullptr) noexcept = 0;

    // Primitive가 바뀌었다(2.5절 NV4 — NavElementChange). Registered·Unregistered·DataChanged는
    // 등록된 모든 Primitive가 보내고 Moved는 navigationTracked가 참인 것만 보낸다. 받는 쪽이 관여를
    // 다시 보고 PrimitiveComponent::SetNavigationTracked로 표지를 켜고 끈다. 안에서 World
    // 구조(등록· 파괴)를 바꾸지 않는다.
    virtual void OnNavigationElementChanged(PrimitiveComponent& primitive,
                                            NavElementChange change) noexcept = 0;
};

} // namespace rocks
