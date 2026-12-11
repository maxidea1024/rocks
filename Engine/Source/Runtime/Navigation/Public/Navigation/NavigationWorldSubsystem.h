#pragma once

#include <Core/Containers/Array.h>
#include <Core/TypeKey.h>
#include <Navigation/NavRuntimeGeneration.h>
#include <Navigation/NavAgentConfig.h>
#include <Navigation/NavAreaTable.h>
#include <Navigation/NavMesh.h>
#include <World/Navigation/NavigationSystem.h>
#include <World/World.h>

namespace rocks {

// World의 내비게이션 시스템이다(UE UNavigationSystemV1 — Docs/Design/Navigation 4.6절 NV2e).
// 호스트가 World Subsystem 목록에 넣는다(이름 "Navigation" — 물리와 같다). Game·Tryout·Editor
// World에 생긴다. Initialize에서 World에 NavigationSystem으로 꽂고 Deinitialize에서 뗀다.
// - 설정: NavigationSettings(설정 문맥 — 없으면 기본값, 문맥이 Validate 훅으로 거른 값이다).
//   Initialize 때 한 번 읽는다(실행 중 바뀐 설정은 다음 World부터). agent마다 navmesh 하나다.
// - 빌드: Game·Tryout은 BeginPlay에서 NavMeshBoundsVolume 경계 안의 관여 Primitive 형상으로
// agent마다
//   짓는다(World GC scheduler로 tile 병렬). Editor World는 처음에는 Rebuild()를 부를 때만 짓는다.
//   어느 World든 한 번 지은 뒤에는 형상 바뀜 통지가 있으면 다음 Tick에 모두 다시 짓는다(한 Tick의
//   통지는 한 번, 짓기 전 통지는 첫 빌드가 담는다 — NV4가 dirty tile로 바꾼다). 경계 volume의
//   생김·바뀜은 통지가 없다(NV4). 수집이 실패하면(할당) Warning 뒤 다음 Tick에 다시 짓는다. agent
//   하나의 빌드 실패는 Warning 뒤 그 agent의 이전 navmesh를 둔다(처음이면 없음). 다른 agent는
//   계속한다.
// - 질의: NavAgentProperties로 agent를 고른다(SelectNavAgent — 모르는 이름·크기 Warning은 World마다
//   종류별로 한 번). 고른 navmesh가 없으면 NavMesh 빈 상태의 결과다(경로·raycast Error, 투영·임의
//   점 NotReady). Initialize 전·Deinitialize 뒤 질의도 같다.
//
// 사용 예:
//   config.worldSubsystems.TryPushBack(NavigationWorldSubsystem::Type());
//   NavPathResult path = world.GetNavigationSystem()->FindPath(query);
//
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

    // 지원 agent 수다(Initialize 뒤 1 이상, 그 전·Deinitialize 뒤 0).
    usize AgentCount() const noexcept {
        return agents_.Size();
    }

    // 전제: index < AgentCount().
    const NavAgentConfig& AgentConfig(usize index) const noexcept {
        return agents_[index];
    }

    // agent index의 navmesh다(지어지지 않았으면 빈 navmesh — IsValid 거짓). 전제: index <
    // AgentCount().
    NavMesh& AgentNavMesh(usize index) noexcept {
        return navMeshes_[index];
    }

    // Initialize가 만든 area 표다(기본 area 넷과 NavigationSettings::areas — 기본 이름은 World
    // registry pool). 설정 area가 표를 만들지 못하면 기본 area만이다(Warning).
    const NavAreaTable& Areas() const noexcept {
        return areas_;
    }

    // 실행 중 갱신 방식이다(NavigationSettings::runtimeGeneration — Editor World는 늘 Dynamic).
    NavRuntimeGeneration RuntimeGeneration() const noexcept {
        return runtimeGeneration_;
    }

    // Rebuild가 형상을 모아 지은 횟수다(시험·진단 — 경계 volume이 없어 비운 것도 센다).
    uint64 BuildCount() const noexcept {
        return buildCount_;
    }

    // properties가 고르는 agent 번호다(SelectNavAgent — 모르는 이름·크기는 종류별로 한 번 Warning).
    usize SelectAgent(const NavAgentProperties& properties) noexcept;

    NavPathResult FindPath(const NavPathQuery& query,
                           const NavAgentProperties& agent = {}) noexcept override;
    Result<NavLocation> ProjectPoint(const Vec3d& point, const Optional<Vec3d>& extent = {},
                                     const NavAgentProperties& agent = {},
                                     const NavQueryFilter* filter = nullptr) noexcept override;
    NavRaycastResult Raycast(const Vec3d& start, const Vec3d& end,
                             const NavAgentProperties& agent = {},
                             const NavQueryFilter* filter = nullptr) noexcept override;
    Result<NavLocation>
    RandomReachablePointInRadius(const Vec3d& origin, double radius, RandomStream& random,
                                 const NavAgentProperties& agent = {},
                                 const NavQueryFilter* filter = nullptr) noexcept override;
    void OnNavigationElementChanged(PrimitiveComponent& primitive,
                                    NavElementChange change) noexcept override;

private:
    NavMesh& Selected(const NavAgentProperties& properties) noexcept;
    // BeginPlay·Tick 빌드가 실패했을 때 다음 Tick에 다시 짓게 한다.
    void RetryOnNextTick(const char* when, ErrorCode error) noexcept;

    World* world_ = nullptr;
    Array<NavAgentConfig> agents_;
    Array<NavMesh> navMeshes_;
    NavAreaTable areas_;
    // 지원 agent가 없을 때(Initialize 전·Deinitialize 뒤) 질의가 쓰는 빈 navmesh다.
    NavMesh empty_;
    uint64 buildCount_ = 0;
    NavRuntimeGeneration runtimeGeneration_ = NavRuntimeGeneration::Static;
    bool skipHeightCheck_ = false;
    // Static에서 바뀜을 버린 것을 알렸다(처음 한 번 Info).
    bool staticNoticeLogged_ = false;
    bool built_ = false;
    bool dirty_ = false;
    bool warnedUnknownName_ = false;
    bool warnedUnknownSize_ = false;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::NavigationWorldSubsystem, ROCKS_NAVIGATION_API)
