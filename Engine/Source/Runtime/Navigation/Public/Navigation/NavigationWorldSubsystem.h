#pragma once

#include <Core/Containers/Array.h>
#include <Core/TypeKey.h>
#include <Navigation/NavAgentConfig.h>
#include <Navigation/NavMesh.h>
#include <World/Navigation/NavigationSystem.h>
#include <World/World.h>

namespace rocks {

// World의 내비게이션 시스템이다(UE UNavigationSystemV1 — Docs/Design/Navigation 4.6절 NV2e).
// 호스트가 World Subsystem 목록에 넣는다(이름 "Navigation" — 물리와 같다). Game·Tryout·Editor
// World에 생긴다. Initialize에서 World에 NavigationSystem으로 꽂고 Deinitialize에서 뗀다.
// - 설정: NavigationSettings(설정 문맥 — 없으면 기본값. 문맥이 Validate 훅으로 거른 값이다).
// agent마다
//   navmesh 하나다.
// - 빌드: Game·Tryout은 BeginPlay에서 NavMeshBoundsVolume 경계 안의 관여 Primitive 형상으로
// agent마다
//   짓는다(World GC scheduler로 tile 병렬). Editor World는 Rebuild()를 부를 때만 짓는다. 한 번 지은
//   뒤에는 형상 바뀜 통지가 있으면 다음 Tick에 모두 다시 짓는다(한 Tick의 통지는 한 번 — NV4가
//   dirty tile로 바꾼다). agent 하나의 빌드 실패는 그 navmesh 없음 + Warning이고 다른 agent는
//   계속한다.
// - 질의: NavAgentProperties로 agent를 고른다(SelectNavAgent). 고른 navmesh가 없으면 NavMesh 빈
//   상태의 결과다(경로·raycast Error, 투영·임의 점 NotReady).
//
// 사용 예:
//   config.worldSubsystems.TryPushBack(NavigationWorldSubsystem::Type());
//   NavPathResult path = world.GetNavigationSystem()->FindPath(query);
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_NAVIGATION_API NavigationWorldSubsystem final : public WorldSubsystem,
                                                            public NavigationSystem {
public:
    explicit NavigationWorldSubsystem(Allocator& allocator) noexcept;
    ~NavigationWorldSubsystem() override;

    static WorldSubsystemType Type() noexcept;

    Result<void> Initialize(World& world) noexcept override;
    void OnWorldBeginPlay(World& world) noexcept override;
    void Deinitialize(World& world) noexcept override;

    bool IsTickable() const noexcept override {
        return true;
    }

    void OnTick(World& world, const TickContext& context) noexcept override;

    // 지금 World 형상으로 모든 agent의 navmesh를 다시 짓는다(편집기·시험). 경계 volume이 없으면
    // navmesh가 없다(Info). 오류: Initialize 전·Deinitialize 뒤(NotReady), 수집 할당
    // 실패(OutOfMemory — navmesh는 그대로).
    Result<void> Rebuild() noexcept;

    usize AgentCount() const noexcept {
        return agents_.Size();
    }

    const NavAgentConfig& AgentConfig(usize index) const noexcept {
        return agents_[index];
    }

    // agent index의 navmesh다(지어지지 않았으면 빈 navmesh — IsValid 거짓).
    NavMesh& AgentNavMesh(usize index) noexcept {
        return navMeshes_[index];
    }

    // properties가 고르는 agent 번호다(SelectNavAgent).
    usize SelectAgent(const NavAgentProperties& properties) const noexcept;

    NavPathResult FindPath(const NavPathQuery& query,
                           const NavAgentProperties& agent = {}) noexcept override;
    Result<NavLocation> ProjectPoint(const Vec3d& point, const Optional<Vec3d>& extent = {},
                                     const NavAgentProperties& agent = {}) noexcept override;
    NavRaycastResult Raycast(const Vec3d& start, const Vec3d& end,
                             const NavAgentProperties& agent = {}) noexcept override;
    Result<NavLocation>
    RandomReachablePointInRadius(const Vec3d& origin, double radius, RandomStream& random,
                                 const NavAgentProperties& agent = {}) noexcept override;
    void OnNavigationGeometryChanged(PrimitiveComponent& primitive) noexcept override;

private:
    NavMesh& Selected(const NavAgentProperties& properties) noexcept;

    World* world_ = nullptr;
    Array<NavAgentConfig> agents_;
    Array<NavMesh> navMeshes_;
    bool skipHeightCheck_ = false;
    bool built_ = false;
    bool dirty_ = false;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::NavigationWorldSubsystem, ROCKS_NAVIGATION_API)
