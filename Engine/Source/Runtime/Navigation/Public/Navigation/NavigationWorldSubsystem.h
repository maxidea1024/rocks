#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/TypeKey.h>
#include <Navigation/NavRuntimeGeneration.h>
#include <Navigation/NavAgentConfig.h>
#include <Navigation/NavAreaTable.h>
#include <Navigation/NavCollectWarnings.h>
#include <Navigation/NavInvokerSettings.h>
#include <Navigation/NavLevelDataKind.h>
#include <Navigation/NavMesh.h>
#include <Navigation/NavigationOverridePolicy.h>
#include <Navigation/NavigationSettings.h>
#include <Navigation/NavTileCoord.h>
#include <World/Debug/DebugDrawSource.h>
#include <World/Debug/DebugTextSource.h>
#include <World/Navigation/NavigationSystem.h>
#include <World/Navigation/WorldNavigationSettings.h>
#include <World/World.h>

namespace rocks {

class NavTileBuildContext;
class NavTileData;
class WorkerScheduler;
struct NavDroppedLink;
struct NavGeometry;
struct NavInstancedSurface;
struct NavLevelAgent;
class NavLevelData;
class NavRelevantComponent;
class NavigationSettingsOverride;
class Component;

namespace navigation {
struct NavDynamicState;
struct NavLevelDataState;
struct NavAttachedLevel;
struct NavCellWork;
struct NavLedgerLevel;
struct NavLevelLedger;
struct NavLevelAgentPart;
struct NavTileLayer;
struct NavLinkTable;
struct NavCustomLinkTable;
struct NavDebugInformation;
struct NavLinkPaint;
struct NavPathWatchList;
struct NavAsyncPathList;
struct NavIndexedElement;
struct NavNoticeOrigin;
struct NavPendingInstances;
struct NavDirtyArea;
struct NavDebugConfig;
#if ROCKS_WITH_EDITOR_DATA
struct NavEditorState;
#endif
enum class NavDirtyFrozen : uint8;
class NavCrowdManager;
} // namespace navigation

// World의 내비게이션 시스템이다(UE UNavigationSystemV1 — Docs/Design/Navigation 4.6절 NV2e).
// 호스트가 World Subsystem 목록에 넣는다(이름 "Navigation" — 물리와 같다). Game·Tryout·Editor
// World에 생긴다. Initialize에서 World에 NavigationSystem으로 꽂고 Deinitialize에서 뗀다.
// - 설정: NavigationSettings(설정 문맥 — 없으면 기본값, 문맥이 Validate 훅으로 거른 값이다).
//   Initialize 때 한 번 읽는다(실행 중 바뀐 설정은 다음 World부터). agent마다 navmesh 하나다.
// - 빌드: Game·Tryout은 BeginPlay에서 NavMeshBoundsVolume 경계 안의 관여 Primitive 형상으로
// agent마다
//   짓는다(World GC scheduler로 tile 병렬). Editor World는 처음에는 Rebuild()를 부를 때만 짓는다.
//   수집이 실패하면(할당) Warning 뒤 다음 Tick에 다시 짓는다. agent 하나의 빌드 실패는 Warning 뒤
//   그 agent의 이전 navmesh를 둔다(처음이면 없음). 다른 agent는 계속한다.
// - 실행 중 갱신(4.10절 NV4a3a): runtimeGeneration이 Static이 아니면(Editor World는 늘 Dynamic)
//   전체 빌드 때 nav element 색인을 채우고, 받는 종류의 등록·해제·이동·값 바뀜이 dirty 영역을
//   쌓는다. Tick은 영역을 agent마다 대기 tile로 바꾸고 agent마다 앞에서 8개를 다시 지어 한 묶음으로
//   commit한다(판 + 1). 색인·commit 실패는 다음 Tick 전체 다시 짓기다. 경계 volume 바뀜은
//   고정 범위 안이면 tile로 다시 짓고, 넘으면 마지막 바뀜 0.5초 뒤 전체 다시 짓기다(4.10절
//   NV4a3b). World에 scheduler(GcScheduler)가 있으면 대기 tile을 worker job으로 짓고 다음 Tick에
//   거둬 commit한다(4.10절 NV4b — 모든 agent 합 min(worker 수, maxSimultaneousTileJobs)개, seed에
//   가까운 tile 먼저). 전체 다시 짓기·게임 끝·Deinitialize는 짓는 중 job을 기다려 버린다.
// - invoker(4.10절 NV4c): RegisterNavigationInvoker로 actor를 등록하면 갱신 간격
//   (activeTilesUpdateInterval)마다 그 위치를 읽는다. generateOnlyAroundInvokers가 참인
//   Game·Tryout World(Static 아님)는 invoker 주변 tile만 짓는다(활성 tile 모드 — 전체 빌드는 빈
//   navmesh로 시작한다). 그 밖에는 invoker 위치가 대기 tile 정렬 seed다.
// - 레벨 navigation 데이터(Docs/Design/Navigation 5장 NV5): Static Game·Tryout World는 편입하는
//   레벨의 저장 tile을 붙이고(OnLevelAdopting) 레벨이 떨어지면 뗀다(OnLevelRemoving). 겹친 좌표는
//   쌓아 두었다가 위 레벨을 떼면 아래 tile을 되돌린다. BeginPlay에 붙은 데이터가 있으면 형상으로
//   짓지 않고, 그 뒤 Rebuild()는 Unsupported다. 다른 World·실행 방식은 데이터를 쓰지 않는다.
//   스트리밍 맵은 주 Level이 원점·경계·tile 좌표 목록을, 셀이 tile을 가져온다(8장 NV9). 아직
//   올라오지 않은 셀의 tile 자리에 닿는 경로는 미상주 tile로 다룬다. 게임 중에 오르내리는 셀의
//   tile은 Tick마다 설정 maxStreamedTilesPerTick개까지 붙이고 뗀다(8.6.1절 NV9e —
//   HasPendingLevelTiles).
// - 진단: 수집 Warning은 대상 컴포넌트마다 한 번이다. 설정 dirtyAreaWarningSizeThreshold가 0보다
//   크면 Game·Tryout World에서 그보다 큰 dirty 영역을 Warning으로 알린다.
// - 맵 설정: 유효 WorldSettings의 navigation이 쓸 agent와 갱신 방식을 고른다(12장). 게임 World는
//   플레이 전에만 받고, 편집 World는 바뀌면 잠시 뒤 다시 짓는다. 맵이나 네트워크 설정이 끄면
//   HasNavigation이 거짓이고 navmesh가 생기지 않는다.
// - 디버그 표시: CVar navigation.draw를 켜면 navmesh와 link를 World에 겹쳐 그린다(9장 NV8).
//   LineBatchSubsystem이 있는 World에서만 그린다.
// - 질의: NavAgentProperties로 agent를 고른다(SelectNavAgent — 모르는 이름·크기 Warning은 World마다
//   종류별로 한 번). 고른 navmesh가 없으면 NavMesh 빈 상태의 결과다(경로·raycast Error, 투영·임의
//   점 NotReady). Initialize 전·Deinitialize 뒤 질의도 같다.
//
// 사용 예:
//   config.worldSubsystems.TryPushBack(NavigationWorldSubsystem::Type());
//   NavPathResult path = world.GetNavigationSystem()->FindPath(query);
//
class ROCKS_NAVIGATION_API NavigationWorldSubsystem final : public WorldSubsystem,
                                                            public NavigationSystem,
                                                            public DebugDrawSource,
                                                            public DebugTextSource {
public:
    explicit NavigationWorldSubsystem(Allocator& allocator) noexcept;
    ~NavigationWorldSubsystem() override;

    static WorldSubsystemType Type() noexcept;

    Result<void> Initialize(World& world) noexcept override;
    void OnWorldBeginPlay(World& world) noexcept override;
    // 실행 중 갱신을 멈춘다(색인·영역·대기를 버린다 — 끝난 World의 navmesh는 질의만 된다).
    void OnWorldEndPlay(World& world) noexcept override;
    void Deinitialize(World& world) noexcept override;

    bool IsTickable() const noexcept override {
        return true;
    }

    void OnTick(World& world, const TickContext& context) noexcept override;

#if ROCKS_WITH_EDITOR_DATA
    // 편집 World는 Tick하지 않으므로 편집 프레임마다 편집을
    // 따라간다(Docs/Design/Navigation 15.5절).
    bool TickInEditor() const noexcept override {
        return true;
    }

    // 지금 할 수 있는 일이 남았는지다. 자동 갱신을 껐으면 바뀐 것이 남아도 거짓이다.
    bool WantsEditorFrame() const noexcept override;
#endif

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

    // 실행 중 갱신이 다시 지어 commit한 tile 수다(시험·진단 — 빈 tile 포함, 모든 agent 합).
    uint64 TileRebuildCount() const noexcept {
        return tileRebuildCount_;
    }

    // 다시 짓기를 기다리는 tile 수다(모든 agent 합 — Static이면 0, 짓는 중 job은 세지 않는다).
    usize PendingTileCount() const noexcept;

    // worker에서 짓는 중인 tile job 수다(4.10절 NV4b — 모든 agent 합). 다 지었는지는
    // PendingTileCount() + RunningTileJobCount() == 0이다.
    usize RunningTileJobCount() const noexcept;

    // agent의 coord가 대기 중인지다(짓는 중은 아님 — IsTileBuilding). agent가 범위 밖이면 거짓.
    bool IsTilePending(usize agent, NavTileCoord coord) const noexcept;

    // agent의 coord를 worker가 짓는 중인지다. agent가 범위 밖이면 거짓.
    bool IsTileBuilding(usize agent, NavTileCoord coord) const noexcept;

    // 짓는 중 job이 모두 끝나기를 기다린다(거두지 않는다 — 다음 Tick이 commit한다). 게임
    // 스레드에서 부른다(시험·도구용 — 기다림은 job 길이).
    void WaitForTileJobs() noexcept;

    // 대기 tile 정렬 seed(월드 cm — UE player 위치)를 바꾼다(사본 — 빈 목록은 seed 없음, 경계 합
    // 중심을 쓴다). 다음에 새 좌표가 대기에 들어올 때 정렬에 쓴다. Initialize·게임 끝에 비운다.
    // Static이면 아무것도 하지 않는다. 실패: OutOfMemory(seed는 그대로).
    //
    // 사용 예(플레이어 위치를 매 프레임):
    //   (void)navigation.SetNavigationSeedLocations(Span<const Vec3d>(&playerLocation, 1));
    Result<void> SetNavigationSeedLocations(Span<const Vec3d> seeds) noexcept;

    // actor를 invoker로 등록한다(4.10절 NV4c — UE RegisterInvoker). 같은 actor를 다시 부르면 값을
    // 바꾼다. 다음 갱신부터 쓴다. removalRadius가 generationRadius보다 작으면 generationRadius로
    // 올린다(UE 규칙 — Debug 로그). 활성 tile 모드가 아니면 처음 한 번 이유를 로그로
    // 남긴다(invoker는 정렬 seed로만 쓴다). 등록은 OnWorldEndPlay·Deinitialize가 비운다. 오류:
    // Initialize 전·Deinitialize 뒤(NotReady), 이 World의 살아 있는 Actor가 아님(null·component·
    // 회수·파괴 요청)·비유한·음수·NavInvokerMaxRadius 초과 반경(InvalidArgument — Warning), 할당
    // 실패(OutOfMemory).
    //
    // 사용 예:
    //   (void)navigation.RegisterNavigationInvoker(pawn, NavInvokerSettings{});
    Result<void> RegisterNavigationInvoker(ObjectHandle actor,
                                           const NavInvokerSettings& settings) noexcept;

    // invoker 등록을 푼다(없으면 아무것도 하지 않는다). 다음 갱신이 그 invoker 없이 활성 tile을
    // 다시 센다(UE와 같다 — 바로 지우지 않는다).
    void UnregisterNavigationInvoker(ObjectHandle actor) noexcept;

    // 등록된 invoker 수다(갱신에서 빠진 actor는 그때 줄어든다).
    usize InvokerCount() const noexcept {
        return invokers_.Count();
    }

    // actor의 등록 값이다(없으면 null — 반경은 등록이 올린 값). 다음 navigation 변경(등록·해제·
    // 사라진 Actor를 지우는 갱신·OnWorldEndPlay) 또는 Tick까지 유효하다.
    const NavInvokerSettings* FindNavigationInvoker(ObjectHandle actor) const noexcept {
        const InvokerEntry* entry = invokers_.Find(actor);
        return entry != nullptr ? &entry->settings : nullptr;
    }

    // nav 관여 컴포넌트를 등록한다(Docs/Design/Navigation 2.7.1절 —
    // NavRelevantComponent::OnRegister가 부른다, UE FNavigationSystem::OnComponentRegistered). 주인
    // 표를 올리고 다음 Tick 처음에 모은다(Static·색인 채우기 전·게임 끝 중은 대기에 넣지 않는다 —
    // 첫 빌드 훑기가 덮는다). 오류: 할당 실패(OutOfMemory — Warning, 등록 안 됨).
    //
    // 사용 예:
    //   (void)navigation.RegisterNavRelevant(component);
    Result<void> RegisterNavRelevant(NavRelevantComponent& component) noexcept;

    // nav 관여 컴포넌트 값·위치 바뀜이다(UE UpdateComponentData). 다음 Tick 처음에 한 번 모은다
    // (같은 프레임 여러 번은 하나). 등록과 같은 관문이다.
    void UpdateNavRelevant(NavRelevantComponent& component) noexcept;

    // nav 관여 컴포넌트 등록을 푼다(UE OnComponentUnregistered). 대기·주인 표는 바로 고치고,
    // 색인에서 빼며 게임 끝 중이 아니면 이전 상자를 dirty로 쌓는다.
    void UnregisterNavRelevant(NavRelevantComponent& component) noexcept;

    // 다음 Tick 처음에 모을 nav 관여 컴포넌트 수다(시험·진단).
    usize PendingNavRelevantCount() const noexcept;

    // nav 관여 컴포넌트를 다시 모은 횟수다(시험·진단 — 한 프레임 묶기 확인).
    uint64 NavRelevantCollectCount() const noexcept {
        return relevantCollectCount_;
    }

    // 다음 Tick에 표면을 다시 만들 인스턴스 메시 수다(시험·진단 — 13.3절).
    usize PendingInstancedCount() const noexcept;

    // 바뀜을 따라가느라 인스턴스 메시를 다시 모은 횟수다(시험·진단 — 한 프레임 묶기 확인).
    uint64 InstancedCollectCount() const noexcept {
        return instancedCollectCount_;
    }

    // agent의 coord가 활성 tile인지다(활성 tile 모드가 아니거나 agent가 범위 밖이면 거짓).
    bool IsTileActive(usize agent, NavTileCoord coord) const noexcept;

    // agent의 활성 tile 수다(활성 tile 모드가 아니거나 agent가 범위 밖이면 0).
    usize ActiveTileCount(usize agent) const noexcept;

    // 활성 tile 모드인지다(Initialize가 정한다).
    bool UsesActiveTiles() const noexcept {
        return activeTiles_;
    }

    // 이 World가 navigation을 갖는지다(12.4절).
    bool HasNavigation() const noexcept override {
        return enabledAgents_ != 0;
    }

    // 이 맵이 agent를 켰는지다(12.3절 — 꺼진 agent의 navmesh는 늘 비어 있다). 범위 밖이면 거짓.
    bool IsAgentEnabled(usize index) const noexcept {
        return index < agents_.Size() && ((enabledAgents_ >> index) & 1u) != 0;
    }

    // crowd가 쓰는 agent 번호다: 맵의 기본 agent, 없으면 켜진 첫 agent(12.3절). 켜진 agent가
    // 없으면 0이다.
    usize CrowdAgent() const noexcept;

    // properties가 고르는 agent 번호다(SelectNavAgent — 모르는 이름·크기는 종류별로 한 번 Warning).
    usize SelectAgent(const NavAgentProperties& properties) noexcept;

    // SelectAgent와 같은 agent다. 모르는 이름과 크기를 로그가 아니라 결과의 표지로 알린다. 진단
    // 도구가 쓴다. World에 한 번뿐인 Warning을 도구가 먼저 쓰면 게임의 문제가 로그에 남지 않는다.
    NavAgentSelection FindAgent(const NavAgentProperties& properties) const noexcept;

    NavPathResult FindPath(const NavPathQuery& query,
                           const NavAgentProperties& agent = {}) noexcept override;
    Result<NavLocation> ProjectPoint(const Vec3d& point, const Optional<Vec3d>& extent = {},
                                     const NavAgentProperties& agent = {},
                                     const NavQueryFilter* filter = nullptr) noexcept override;
    NavRaycastResult Raycast(const Vec3d& start, const Vec3d& end,
                             const NavAgentProperties& agent = {},
                             const NavQueryFilter* filter = nullptr) noexcept override;
    // EQS 질의 보조다(Docs/Design/Navigation 3.7절 — 고른 agent의 NavMesh 함수).
    bool HasNavMesh(const NavAgentProperties& agent = {}) noexcept override;
    Result<float> AgentStepHeight(const NavAgentProperties& agent = {}) noexcept override;
    Result<void> BatchProjectPoints(Span<NavProjectionWork> work,
                                    const Optional<Vec3d>& extent = {},
                                    const NavAgentProperties& agent = {},
                                    const NavQueryFilter* filter = nullptr) noexcept override;
    Result<void> ProjectPointMulti(const Vec3d& point, const Vec3d& extent, double minZ,
                                   double maxZ, Array<NavLocation>& out,
                                   const NavAgentProperties& agent = {},
                                   const NavQueryFilter* filter = nullptr) noexcept override;
    Result<void> SearchPathingDistance(const Vec3d& origin, double distance,
                                       NavPathingDistanceResult& out,
                                       const NavAgentProperties& agent = {},
                                       const NavQueryFilter* filter = nullptr) noexcept override;
    Result<NavLocation>
    RandomReachablePointInRadius(const Vec3d& origin, double radius, RandomStream& random,
                                 const NavAgentProperties& agent = {},
                                 const NavQueryFilter* filter = nullptr) noexcept override;
    Result<NavLocation>
    RandomPointInNavigableRadius(const Vec3d& origin, double radius, RandomStream& random,
                                 const NavAgentProperties& agent = {},
                                 const NavQueryFilter* filter = nullptr) noexcept override;
    // crowd 따라가기 조회다(7.6절 NV7b1 — 그 agent의 NavMesh 함수).
    Result<Vec3d> PolyCenter(uint32 agentIndex, NavPolyRef poly) noexcept override;
    bool LinkEndPoints(uint32 agentIndex, NavPolyRef poly, Vec3d& start,
                       Vec3d& end) noexcept override;
    Result<Vec3d> ClosestPointOnPoly(uint32 agentIndex, NavPolyRef poly,
                                     const Vec3d& point) noexcept override;
    // 진단용 조회다(Docs/Design/AiRuntime 15.2절).
    Name AgentNameFor(const NavAgentProperties& agent) noexcept override;
    Result<Color> PolyOutline(uint32 agentIndex, NavPolyRef poly,
                              Array<Vec3d>& vertices) noexcept override;
    // crowd 관리자다(7.6절 NV7b2 — crowd.enabled가 참인 Game·Tryout World, 아니면 null).
    NavCrowd* Crowd() noexcept override;
    // smart link 표·칠하기다(Docs/Design/Navigation 6.11절 ND46·ND47 — NavigationSystem 주석).
    Result<void> RegisterCustomLink(ObjectHandle link) noexcept override;
    Result<void> UnregisterCustomLink(ObjectHandle link) noexcept override;
    void UpdateCustomLink(NavLinkId id) noexcept override;
    ObjectHandle CustomLink(NavLinkId id) const noexcept override;
    // 등록된 smart link 수다(죽은 handle 칸 포함 — 시험).
    usize CustomLinkCount() const noexcept;
    // 레벨 navigation 데이터를 붙인다·뗀다(5.4·5.5절 — World가 부른다).
    void OnLevelAdopting(ObjectHandle level, LevelNavigationData& data) noexcept override;
    void OnLevelAdopted(ObjectHandle level) noexcept override;
    void OnLevelRemoving(ObjectHandle level) noexcept override;
    // 나눠 붙이고 떼던 셀 tile을 지금 모두 끝낸다(8.6.1절).
    void OnStreamingBlocked() noexcept override;
    // 편입한 셀 가운데 tile을 다 붙이지 않은 것이 있는지다(8.6.1절).
    bool HasPendingLevelTiles() const noexcept override;
    // level의 경계 volume tile을 레벨 데이터로 쓴다(5.6절 — 편집기 저장). 이 세션에서 짓지 않았으면
    // NotReady다. excludedActors가 닿는 tile은 그 Actor를 빼고 다시 지어 쓴다(8.8절 — Dynamic
    // World만). 성공 값은 대기 중·짓는 중 좌표 수다(다시 지은 좌표는 세지 않는다).
    Result<uint32> ExportLevelData(ObjectHandle level, Span<const ObjectHandle> excludedActors,
                                   Array<uint8>& out) noexcept override;

    // 레벨 navigation 데이터가 붙은 레벨 수다(5.5절 — 쓸 agent 몫이 하나라도 붙은 레벨과 붙이는
    // 중인 셀). 떼는 중인 셀은 세지 않는다.
    usize AttachedLevelCount() const noexcept;

    // agent의 coord가 미상주 좌표인지다(5.2절 ND22 — 레벨과 함께 떨어지고 다른 tile로 채워지지 않은
    // 좌표). agent가 범위 밖이면 거짓.
    bool IsTileUnloaded(usize agent, NavTileCoord coord) const noexcept;

    // agent의 coord에서 길을 찾을 자료가 준비되었는지다(10.3.3절). 붙은 tile이 있거나, 지었더니
    // 비어 있던 좌표다. 다시 짓기를 기다려도 붙은 tile이 있으면 참이다. agent가 범위 밖이거나
    // navmesh가 없으면 거짓이다.
    bool IsTileReady(usize agent, NavTileCoord coord) const noexcept;

    // start에서 end까지의 선분에서 수평 거리 radius(cm) 안의 tile이 모두 준비되었는지다(UE
    // HasCompleteDataAroundSegment). 한 점의 둘레를 보려면 같은 점을 두 번 준다. 지은 경계 밖에
    // 닿거나, 위치가 유한하지 않거나, radius가 음수면 거짓이다.
    //
    // 예: if (navigation.IsDataReadyAround(spawn, spawn, 500.0)) { ... }
    bool IsDataReadyAround(const Vec3d& start, const Vec3d& end, double radius,
                           const NavAgentProperties& agent = {}) noexcept;

    // 형상을 고정한 수다(DynamicModifiersOnly — 전체 빌드와 레벨 데이터 모드의 첫 다시 짓기, 5.5절
    // NV5d).
    uint64 GeometryFreezeCount() const noexcept {
        return geometryFreezeCount_;
    }

    // 고정 형상에서 쓰는 삼각형 index 수다(버린 범위 제외 — 고정 형상이 없으면 0).
    usize FrozenIndexCount() const noexcept;

    // 고정 형상이 담은 삼각형 index 수다(버린 범위 포함 — 레벨 떼기 뒤 compaction 확인).
    usize FrozenStoredIndexCount() const noexcept;

    // 고정 형상에서 쓰는 heightfield 수다(버린 것 제외 — 11.2절).
    usize FrozenHeightfieldCount() const noexcept;

    // 고정 형상이 담은 heightfield 수다(버린 것 포함).
    usize FrozenStoredHeightfieldCount() const noexcept;

    // 고정 형상에서 쓰는 인스턴스 표면 수다(버린 것 제외 — 13.2절).
    usize FrozenInstancedCount() const noexcept;

    // link 표의 투영한 off-mesh link 수다(6.3.2절 — 투영 대기는 세지 않는다).
    usize NavLinkCount() const noexcept;

    // 투영 대기 link 컴포넌트 수다(다음 Tick 처음에 투영한다).
    usize PendingNavLinkCount() const noexcept;

    // 경로 관찰(6.4절 NV6b — NavigationSystem 접점). 관찰은 Tick 끝에 본다.
    NavPathWatchId WatchPath(const NavPath& path, NavPathWatchDelegate onEvent,
                             const NavPathQuery* repath = nullptr) noexcept override;
    bool UnwatchPath(NavPathWatchId id) noexcept override;
    bool SetWatchedPathStart(NavPathWatchId id, const Vec3d& start) noexcept override;
    bool SetWatchedPathEnd(NavPathWatchId id, const Vec3d& end) noexcept override;

    // 고른 agent navmesh의 생성 설정 heuristicScale이다(6.4절 — NavigationSystem 접점).
    Result<double> HeuristicScale(const NavAgentProperties& agent = {},
                                  const NavQueryFilter* filter = nullptr) noexcept override;

    // 관찰 중인 경로 수다(끝났지만 사건을 부르는 중인 관찰 포함).
    usize WatchedPathCount() const noexcept;

    // 비동기 경로 찾기(6.5절 NV6c — NavigationSystem 접점). Tick 끝에 worker로 넘기고 다음 Tick
    // 처음에 전달한다.
    NavPathRequestId FindPathAsync(const NavPathQuery& query, NavPathRequestDelegate onDone,
                                   const NavAgentProperties& agent = {}) noexcept override;
    bool AbortFindPathAsync(NavPathRequestId id) noexcept override;

    // 전달하지 않은 비동기 경로 요청 수다(버린 요청 제외).
    usize PendingPathRequestCount() const noexcept;

    void OnNavigationElementChanged(PrimitiveComponent& primitive,
                                    NavElementChange change) noexcept override;
    void OnNavigationInstancesChanged(PrimitiveComponent& primitive,
                                      Span<const Transform> transforms) noexcept override;

    // 올라온 설정 덮어쓰기를 등록한다(12.7절). NavigationSettingsOverride가 스스로 부른다. 게임을
    // 시작할 때 등록되어 있던 것은 등록한 차례로, 플레이 중에 등록한 것은 다음 Tick에 적용한다.
    // 값은 등록할 때 읽는다. 메모리가 모자라면 무시한다(Warning).
    void RegisterSettingsOverride(const NavigationSettingsOverride& source) noexcept;
    // 등록을 푼다. 게임에서 이미 적용한 것은 되돌리지 않는다.
    void UnregisterSettingsOverride(ObjectHandle source) noexcept;

#if ROCKS_WITH_EDITOR_DATA
    // 편집 World의 navmesh를 짓는 접점이다(15.3–15.5절 — NavigationSystem의 설명을 본다). 편집
    // World가 아니면 빈 값이거나 Unsupported이고 아무것도 하지 않는다.
    Result<void> RequestBuild() noexcept override;
    void CancelBuild() noexcept override;
    void SetAutoUpdate(bool enabled) noexcept override;
    void SetBuildPaused(bool paused) noexcept override;
    bool FinishBuild(uint32 milliseconds) noexcept override;
    NavigationBuildStatus BuildStatus() const noexcept override;
    void RefreshStoredActors(ObjectHandle level, Span<const ObjectHandle> actors) noexcept override;
#endif

    // CVar navigation.draw가 켜져 있으면 view 둘레의 navmesh를
    // 그린다(Docs/Design/Navigation 9.5절). World에 LineBatchSubsystem이 있으면 Initialize가
    // 공급자로 등록한다.
    void DrawDebug(const DebugDrawView& view, LineBatcher& out) noexcept override;
    // navmesh의 글자와 화면 요약이다(9.7절 — CVar navigation.draw_*_labels 등). World의
    // DebugTextSubsystem에 스스로 공급자로 등록한다.
    void DrawDebugText(const DebugDrawView& view, DebugTextBatch& out) noexcept override;

private:
    // 등록된 invoker 하나다(비유한 위치 Warning은 invoker마다 한 번 — 다시 등록하면 다시 알린다).
    struct InvokerEntry {
        NavInvokerSettings settings;
        bool warnedLocation = false;
    };

    // 설정 하나를 agent 번호로 푼 값이다(12.7.3절).
    struct ResolvedSettings {
        // 켠 agent다(bit i가 agent i). 0이면 navigation이 없다.
        uint32 agents = 0;
        usize defaultAgent = NoDefaultNavAgent;
        NavRuntimeGeneration generation = NavRuntimeGeneration::Static;
        // navigation이 없는 까닭이다(LogNavigationOff).
        const char* off = "";
    };

    // 등록된 설정 덮어쓰기 하나다. 플레이 중에는 Actor가 내려간 뒤에도 적용하므로 값을 쥔다.
    struct SettingsOverride {
        ObjectHandle source;
        NavigationOverridePolicy policy = NavigationOverridePolicy::Override;
        // 네트워크 클라이언트에서도 적용한다.
        bool onClient = false;
        // 클라이언트에서도 navigation을 만든다(settings.createOnClient).
        bool createOnClient = true;
        ResolvedSettings value;
        // 읽은 필드 값의 해시다. 편집 World가 바뀌었는지 볼 때 쓴다.
        uint64 fields = 0;
    };

    NavMesh& Selected(const NavAgentProperties& properties) noexcept;
    // agent 번호의 navmesh다(agent가 없으면 빈 navmesh, 범위 밖이면 null — crowd 조회).
    NavMesh* CrowdQueryNavMesh(uint32 agentIndex) noexcept;
    // 설정의 agent 이름을 World pool로 옮긴다(12.3절). World에 pool이 없으면 설정의 pool에 둔다.
    // 이름을 읽지 못한 agent는 이름이 없다(Warning). 오류: OutOfMemory.
    Result<void> AdoptAgentNames(World& world) noexcept;
    // 갱신 방식에 따라 갖는 것(dynamic_·activeTiles_·levelData_)을 만든다(12.5절). levelData_는 새
    // 방식도 레벨 데이터를 붙이면 그대로 둔다. 실패하면 Static이고 dynamic_을 갖지 않는다. 오류:
    // OutOfMemory.
    Result<void> ConfigureGeneration(World& world, NavRuntimeGeneration generation) noexcept;
    // 유효 WorldSettings의 맵 설정을 읽어 바뀐 것을 적용한다(12.5절). 플레이 중인 게임 World는
    // 아무것도 하지 않는다.
    void ApplyMapSettings() noexcept;
    // 유효 WorldSettings의 맵 설정을 mapValue_에 읽는다. 앞서 읽은 것과 같으면 거짓이다.
    bool ReadMapValue() noexcept;
    // 켜진 agent나 갱신 방식을 바꾼다(12.7.6절). 계속 켜져 있는 agent의 navmesh는 건드리지 않는다.
    // 갱신 방식이 바뀌어 레벨 데이터를 쓰거나 쓰지 않게 되면 모두 비우고 다시 붙인다. newMain은
    // 플레이 중에 편입하는 주 Level이다(SwitchMainMap만 준다). 그 레벨의 데이터는 붙이지 않는다.
    void SwitchNavigation(uint32 enabledAgents, NavRuntimeGeneration generation,
                          ObjectHandle newMain = {}) noexcept;
    // 플레이 중에 새 주 Level main을 편입할 때, 앞 맵의 것을 비우고 새 맵의 설정으로
    // 바꾼다(12.7.7절). main의 데이터를 붙이기 전에 부른다.
    void SwitchMainMap(ObjectHandle main) noexcept;
    // source의 덮어쓰기가 앞 맵과 함께 사라지는지다.
    bool LeavesWithEarlierMap(ObjectHandle source) const noexcept;
    // 모든 navmesh를 비우고 다음 Tick에 시작한다. 새 맵의 Actor가 등록된 뒤라야 형상을 모은다.
    void RestartNextTick() noexcept;
    // 아직 navmesh에 담지 않은 실행 중 바뀜이 있는지다. 경계 바뀜은 세지 않는다.
    bool HasUnfinishedUpdates() const noexcept;
    // 쌓인 실행 중 바뀜을 이 자리에서 모두 담는다. 담지 못한 것이 있으면 거짓이다.
    bool FinishUpdates() noexcept;
    // 플레이 중에 레벨 데이터를 붙이지 않던 방식에서 붙이는 방식으로 바꾼 뒤, 형상으로 지은
    // navmesh에 이미 담긴 레벨의 몫을 장부에서 뺀다. kept는 그 navmesh를 그대로 쓰는 agent다.
    void ForgetBuiltShares(uint32 kept) noexcept;
    // 켜진 agent의 데이터 가운데 아직 byte를 쥐고 있어 붙일 수 있는 것이 있는지다.
    bool HoldsLevelData(uint32 agents) const noexcept;
    // agent 하나의 navmesh, 대기, 붙인 레벨 몫, 셀 줄의 일을 비운다. 다른 agent는 그대로다.
    void TurnAgentOff(usize agent) noexcept;
    // 막 켠 agents(bit i가 agent i)의 navmesh를 형상과 레벨 데이터로 채운다. 전제: 이미 켜진
    // 것으로 적혀 있고 navmesh가 비었다. except 레벨의 데이터는 붙이지 않는다.
    void TurnAgentsOn(uint32 agents, ObjectHandle except) noexcept;
    // 다른 agent를 두고 agents만 지금 World의 형상으로 짓는다(활성 tile 모드는 빈 navmesh다).
    void BuildAgentsFromGeometry(uint32 agents) noexcept;
    // agent 하나를 지을 형상과 link를 모은다. 그 agent의 데이터를 붙일 레벨은 뺀다.
    Result<void> CollectAgentGeometry(usize agent, NavGeometry& geometry) noexcept;
    // agent 하나를 짓는다. 새 navmesh로 바꿨으면 참이다. 실패하면 옛 navmesh를 두고 Warning을 낸다.
    // 메모리가 모자랐으면 retry를 켠다.
    bool BuildAgentNavMesh(usize agent, const NavGeometry& geometry, Span<const Box<double>> bounds,
                           bool& retry) noexcept;
    // 막 켠 agents의 저장한 tile을 실행 중 바뀜에 맞춰 다시 짓게 한다(DynamicModifiersOnly).
    void RequeueStoredTiles(uint32 agents) noexcept;
    // 켜진 agent의 navmesh를 시작한다. 레벨 데이터를 쓰는 World가 아니면 형상으로 짓는다.
    void StartNavigation() noexcept;
    // 설정의 이름을 agent 번호로 푼다. 모르는 이름은 알린다.
    ResolvedSettings ResolveSettings(const WorldNavigationSettings& settings,
                                     bool authority) const noexcept;
    // settings가 켜는 agent 마스크다. 끈 까닭은 off에 적는다.
    uint32 ResolveMapAgents(const WorldNavigationSettings& settings, bool authority,
                            const char*& off) const noexcept;
    // 덮어쓰기 하나를 value에 적용한다(12.7.3절 표).
    static void ApplyOverride(ResolvedSettings& value, const ResolvedSettings& over,
                              NavigationOverridePolicy policy) noexcept;
    // 덮어쓰기 하나를 settingsValue_에 적용한다(게임 World). 네트워크 클라이언트의 허락을 본다.
    void ApplyGameOverride(const SettingsOverride& one) noexcept;
    // overrides를 차례로 적용하고 agent와 갱신 방식을 바꾼다(게임 World).
    void ApplyOverrides(Span<const SettingsOverride> overrides) noexcept;
    SettingsOverride ReadOverride(const NavigationSettingsOverride& source) const noexcept;
    // 편집 World에서 필드가 바뀐 덮어쓰기를 다시 읽는다.
    void RereadEditedOverrides() noexcept;
    // 기본 agent와 navigation이 없는 까닭을 settingsValue_대로 바꾼다.
    void UseSettingsValue() noexcept;
    // settingsValue_대로 agent와 갱신 방식을 바꾼다. 플레이 중에는 Static으로만 바꾼다(12.7.6절).
    void ApplySettingsValue() noexcept;
    // 켜진 agent 가운데 settings의 기본 agent 번호다(없으면 NoDefaultNavAgent). 쓸 수 없는 이름은
    // 알린다.
    usize ResolveDefaultAgent(const WorldNavigationSettings& settings,
                              uint32 enabledAgents) const noexcept;
    // 편집 World는 맵 설정과 덮어쓰기가 바뀌었는지 보고 잠시 뒤 적용한다(12.5절). 플레이 중인 게임
    // World는 새로 등록된 덮어쓰기를 적용한다.
    void PollMapSettings(double seconds) noexcept;
    void ResetMapSettings() noexcept;
    // 편입하는 레벨을 장부에 적는다(12.7.5절). 쓸 데이터가 있으면 data를 옮겨 가진다. 적지 못하면
    // 거짓이다(Warning).
    bool RecordLevel(ObjectHandle level, LevelNavigationData& data) noexcept;
    // 막 편입한 level의 데이터 bytes를 붙이고, 쓸 데이터가 없으면 알린다. usedData는 이 레벨 전에도
    // 데이터를 쓰던 World인지, newMap은 플레이 중에 온 새 주 Level인지다.
    void AttachAdoptedLevel(ObjectHandle level, Span<const uint8> bytes, bool recorded,
                            bool usedData, bool newMap) noexcept;
    // 데이터로 붙인 navmesh를 쓰는 World인지다. 켠 agent의 데이터를 가진 레벨이 있으면 참이다.
    // 이때는 형상으로 전체를 짓지 않는다(5.2절 ND20). except 레벨은 세지 않는다.
    bool UsesLevelData(ObjectHandle except = {}) const noexcept;

    // 이 맵의 navmesh가 tile 표면을 만들고 저장하는지다(14.4절). strictlyStatic 맵은 아니다.
    bool StoresSurfaces() const noexcept {
        return projectStoresSurfaces_ && !mapSettings_.strictlyStatic;
    }
    // 붙일 수 없는 레벨 데이터를 데이터 없음으로 바꾼다.
    void ForgetLevelData(ObjectHandle level) noexcept;
    // main보다 먼저 들어온 앞 맵의 주 데이터와 셀 데이터를 장부에서 데이터 없음으로 바꾼다.
    void ForgetStreamedLevels(ObjectHandle main) noexcept;
    // 플레이 중에 더 쓰지 않을 가져온 byte를 놓는다(12.7.5절).
    void ReleaseUnusedBytes(navigation::NavLedgerLevel& entry) noexcept;
    void ReleaseUnusedLevelBytes() noexcept;
    // 데이터 없이 들어온 패키지 레벨을 알릴 것으로 적는다.
    void MarkLevelsWithoutData() noexcept;
    // 처음으로 레벨 데이터가 붙었다. 앞서 데이터 없이 들어온 레벨을 알리고 형상 빌드를 그친다.
    void OnLevelDataStarted() noexcept;
    // 켠 agent의 데이터가 끝내 오지 않은 레벨을 알린다.
    void WarnWaitingLevels() noexcept;
    // 장부의 레벨에서 agents의 몫을 편입한 차례로 붙인다.
    void AttachRecordedLevels(uint32 agents, ObjectHandle except = {}) noexcept;
    // 이미 편입한 레벨 하나에서 agents의 몫을 더 붙인다(AttachLevel과 달리 맵을 바꾸는 일은 하지
    // 않는다).
    void AttachLevelAgentsLater(ObjectHandle level, uint32 agents) noexcept;
    // 레벨 데이터에 agent의 몫이 없음(released면 byte를 이미 놓았음)을 알린다.
    void WarnLevelLacksAgent(ObjectHandle level, usize agent, bool released) noexcept;
#if ROCKS_WITH_EDITOR_DATA
    // 편입을 마친 주 Level의 저장본을 되살리고 여는 창을 연다(15.4절). 이미 따라가는 World면
    // 저장본을 쓰지 않는다.
    void OpenStoredNavigation(ObjectHandle level) noexcept;
    // 저장본이 없는 레벨이다. 경계 volume이 없으면 빈 navmesh로 따라가기 시작하고, 있으면 전체
    // 짓기를 기다린다.
    void OpenWithoutStoredData() noexcept;
    // 켜진 agent 모두의 navmesh를 data에서 만들어 바꾼다. 하나라도 만들지 못하면 거짓이고(Warning)
    // 아무것도 바꾸지 않는다.
    bool RestoreNavMeshes(ObjectHandle level, const NavLevelData& data) noexcept;
    // 색인을 채워 바뀜을 따라가기 시작하고 여는 창을 연다. 실패하면 다음 Tick에 전체를 짓는다.
    void StartFollowingEdits() noexcept;
    // World의 모든 요소로 색인을 채운다. 형상을 기다리는 컴포넌트는 기다리는 것으로 적는다. 오류:
    // 수집과 할당 실패.
    Result<void> FillEditorIndex() noexcept;
    // 여는 창에서 할 일을 한다. 창이 닫혔으면 참이다(tile을 지어도 된다).
    bool UpdateOpening() noexcept;
    // 더 기다리지 않는 컴포넌트를 뺀다.
    void PollWaitingGeometry() noexcept;
    // 여는 창을 닫는다: link를 투영하고 저장본에 들지 않은 Actor의 자리를 대기에 넣는다.
    void CloseOpening() noexcept;
    Result<void> RefreshExcludedTiles() noexcept;
    // 컴포넌트의 바뀜을 적는다. 연 레벨의 형상이 온 것이면 참이다(NavNoticeOrigin::quiet).
    bool NoteEditorChange(PrimitiveComponent& primitive, NavElementChange change) noexcept;
    bool NoteWaitingChange(PrimitiveComponent& primitive, NavElementChange change) noexcept;
    // 덜 온 형상으로 모은 nav 관여 컴포넌트가 바뀌었으면 모든 tile을 다시 짓게 한다.
    void NoteEditorRelevantChange(ObjectHandle component) noexcept;
    // 여는 동안 smart link가 새 id를 받았음을 적는다.
    void NoteRekeyedLink(ObjectHandle link) noexcept;
    // 앞자리를 알 수 없는 바뀜이다. 모든 tile을 다시 짓게 한다.
    void RequestAllTiles() noexcept;
    // 전체 짓기를 마쳤다. complete면 켜진 agent를 모두 지었다.
    void FinishEditorBuild(Span<const ObjectHandle> components, bool complete) noexcept;
    // TickNavMeshes의 편집 World 몫이다(15.5절).
    void TickEditorNavMeshes(const TickContext& context) noexcept;
    // 모인 바뀜을 좌표로 바꾸고 tile을 내고 거둔다. 전체 짓기도 이 길로 나눠 한다.
    void UpdateEditorNavMeshes(double seconds) noexcept;
    void UpdateEditorTiles() noexcept;
    // 시작하는 짓기가 색인을 다시 채우며 잊을 편집을 좌표로 바꾼다. 짓기를 취소해도 그 편집이
    // 남는다.
    void QueueEditedTiles() noexcept;
    // 전체 짓기를 시작한다. 형상을 기다려야 하거나 실패하면 거짓이고 다음에 다시 한다.
    bool StartFullBuild() noexcept;
    // 모든 좌표를 대기에 넣는다. 원점이나 tile 자리가 바뀌는 agent는 옆에 짓게 한다. ready는 형상이
    // 다 왔는지다. 거짓이면 아무것도 하지 않았다.
    Result<void> QueueFullBuild(bool& ready) noexcept;
    // 도는 전체 짓기가 모든 좌표를 지었으면 옆의 navmesh로 바꾸고 마친다.
    void FinishFullBuildIfDone() noexcept;
    // 옆에 짓는 agent의 navmesh를 지금 것과 맞바꾼다. 대기열과 작업의 코드가 그대로 옆의 것에
    // 짓는다. 다시 부르면 되돌린다.
    void SwapSideNavMeshes() noexcept;

    // 표면을 저장하는 맵인데 표면 없이 지은 navmesh가 있는지다. 전체 짓기가 푼다(14.4절).
    bool LacksSurfaces() const noexcept;
    // 편집이 바꾼 좌표와 다 지은 좌표를 적는다. NoteBuiltTiles는 옆의 navmesh면 참이다.
    void NoteEditedTile(usize agent, uint64 key) noexcept;
    bool NoteBuiltTiles(usize agent, Span<const NavTileData> tiles) noexcept;
    // tile을 새로 내도 되는 좌표가 있을 수 있는지다.
    bool CanSubmitTiles() const noexcept;
    // 짓지 않은 좌표 수다. 저장본에 들지 않은 Actor의 자리는 세지 않는다.
    usize UnbuiltTileCount() const noexcept;
    // components 가운데 형상을 기다리는 것을 적는다. 하나라도 있으면 참이다.
    bool NoteWaitingComponents(Span<const ObjectHandle> components) noexcept;
    // 바뀌었는데 아직 짓지 않은 것이 있는지다(15.3절의 남은 일).
    bool HasUnbuiltChanges() const noexcept;
    bool IsWaitingForGeometry() const noexcept;
#endif
    // 편집 World가 지금은 짓지 않고 두는 좌표인지다(멈춤, 자동 갱신 끔). 다른 World는 거짓이다.
    bool HoldsTile(usize agent, uint64 key) const noexcept;
    // 한 Tick에 tile 형상을 모으는 시간의 상한(ns)이다. 편집 World에만 있다.
    uint64 TileCollectLimit() const noexcept;
    // 편집기가 FinishBuild로 기다리는 중인지다.
    bool FinishesBuildNow() const noexcept;
    // navmesh와 따라가던 것을 모두 버린다(navigation을 갖지 않는 World).
    void DropNavigation() noexcept;
    // 색인·대기·짓는 중 job을 버리고 바뀜을 더 따라가지 않는다. 전제: dynamic_.
    void StopFollowingChanges() noexcept;
    // 색인과 고정한 형상을 버린다. 다음에 시작할 때 다시 채운다. dynamic_이 없으면 할 일이 없다.
    void DropFollowedElements() noexcept;
    // navigation을 갖지 않는 까닭을 알린다(BeginPlay에 한 번).
    void LogNavigationOff() const noexcept;
    static void OnWorldSettingsChanged(void* owner, World& world, ObjectHandle previous,
                                       ObjectHandle current) noexcept;
    void DropCrowd(World& world) noexcept;
    // BeginPlay·Tick 빌드가 실패했을 때 다음 Tick에 다시 짓게 한다.
    void RetryOnNextTick(const char* when, ErrorCode error) noexcept;
    // 실행 중 갱신이 실패했을 때(색인·대기·commit) Warning 뒤 다음 Tick 전체 다시 짓기를 건다.
    void RequestFullRebuild(const char* reason, ErrorCode error) noexcept;
    // 쌓인 dirty 영역을 agent마다 대기 tile로 바꾼다(경계가 바뀌었으면 먼저 경계를 바꾸고 바뀐
    // tile을 더한다).
    void QueueDirtyTiles() noexcept;
    // 쌓인 영역에서 다시 지을 좌표를 coords 뒤에 더한다(셀로 나눈 맵이 아닌 agent). 오류:
    // OutOfMemory.
    Result<void> ListDirtyTiles(usize agent, Array<NavTileCoord>& coords) noexcept;
    // 경계를 다시 모아 모든 navmesh를 검사한 뒤 한꺼번에 바꾼다(4.10절 NV4a3b). 모두 바꿨으면
    // 참이고 tiles에 agent 차례로 다시 지을 좌표, tileEnds[i]에 agent i 좌표의 끝을 더한다. 고정
    // 범위를 넘거나 좌표가 NavMaxBoundsTileRebuilds보다 많으면 지연 전체 다시 짓기를 예약하고
    // 거짓이다(할당 실패는 다음 Tick 전체 다시 짓기). 거짓이면 tiles·tileEnds는 비어 있다.
    bool ApplyBoundsChange(Array<NavTileCoord>& tiles, Array<usize>& tileEnds) noexcept;
    // 지연 전체 다시 짓기를 (다시) 센다(처음 예약할 때 Info).
    void ScheduleBoundsRebuild(const char* reason) noexcept;
    // 큰 dirty 영역 Warning이다(설정 문턱 — Game·Tryout World).
    void WarnLargeArea(const Box<double>& bounds, uint8 flags, ObjectHandle source) const noexcept;
    // agent마다 대기 tile을 앞에서 몇 개 다시 지어 commit한다(짓는 중 좌표는 건너뛴다).
    void RebuildPendingTiles() noexcept;
    // 끝난 worker job을 거둔다(agent마다 한 묶음 commit, 세대 검사 — 4.10절 NV4b).
    void HarvestTileJobs() noexcept;
    // 대기 tile을 worker job으로 낸다. 역압력 아닌 Submit 실패면 참이다(그 Tick은 동기 경로).
    bool SubmitTileJobs(WorkerScheduler& scheduler) noexcept;
    // 대기를 비우고 짓는 중 job을 회수하거나 기다려 버린다(UE DiscardCurrentBuildingTasks).
    void DiscardTileJobs() noexcept;
    // 새 좌표가 들어온 agent 대기열을 seed 거리·도착 차례로 정렬한다.
    void SortPendingTiles() noexcept;
    // agent의 문맥 사본(캐시)이다. 잡지 못하면 nullptr이다(Warning).
    const NavTileBuildContext* TileContext(usize agent) noexcept;
    // 문맥 사본 캐시를 버린다(전체 빌드·경계 바꾸기).
    void ClearTileContexts() noexcept;
    // Rebuild의 수집·빌드 몸체다(짓는 중 job을 버린 뒤).
    Result<void> RebuildNavMeshes() noexcept;
    // 갱신 시각이면 invoker 위치를 읽고(없는 actor는 뺀다) 활성 모드면 활성 tile을 다시 센다.
    void UpdateInvokers() noexcept;
    // agent마다 활성 tile 집합을 다시 세어 빠진 좌표를 지우고 더한 좌표를 대기에 넣는다.
    void UpdateActiveTiles() noexcept;
    // 전체 빌드가 이전 navmesh를 둔 agent(replaced bit 없음)의 좌표를 모두 대기에 다시 넣는다(활성
    // 모드는 활성 좌표, 셀로 나눈 맵은 바뀐 좌표 — 8.7.2절 규칙 8, 아니면 그 navmesh 경계의 tile —
    // 5.2절 ND23). 할당 실패면 거짓이다.
    bool RequeueKeptTiles(uint64 replaced) noexcept;
    // 활성 tile 모드가 아닌데 invoker를 등록하면 처음 한 번 이유를 알린다.
    void LogInvokerMode() noexcept;
    // 레벨 데이터 붙이기 결과다(5.5절).
    enum class LevelAttach : uint8 {
        // 한 agent 이상 붙여 기록했다.
        Attached,
        // 데이터가 걷는 영역 없음 표지다(모든 agent의 상자 0 — 경계 volume 없는 레벨).
        NoArea,
        // 데이터가 꺼진 agent의 것뿐이다. 장부가 쥐고 있다가 켜면 붙인다(12.7.5절).
        Kept,
        // 쓸 몫이 하나도 없다(Warning을 냈다).
        Unusable,
    };

    // 레벨 데이터를 열고 agent마다 붙여 기록한다(5.5절).
    LevelAttach AttachLevel(ObjectHandle level, Span<const uint8> data) noexcept;
    // 지문을 확인하고 agent 하나의 데이터를 붙여 record에 몫을 더한다(자리는 잡아 두었다). 버리면
    // 거짓이다(Warning).
    bool AttachMatchedAgent(ObjectHandle level, NavLevelDataKind kind, const NavLevelAgent& data,
                            usize agent, uint64 order,
                            navigation::NavAttachedLevel& record) noexcept;
    // agent 하나의 데이터를 붙이고 part에 기록한다(데이터만 있는 navmesh 만들기, 재배치, 경계, 자리
    // 키우기, 쌓기). 버리면 거짓이다(Warning).
    bool AttachLevelAgent(ObjectHandle level, NavLevelDataKind kind, const NavLevelAgent& data,
                          usize agent, navigation::NavLevelAgentPart& part) noexcept;
    // 데이터의 agent마다 지원 agent 번호를 matched에 채운다(없으면 지원 agent 수). 이름을 읽지
    // 못하거나 할당에 실패하면 거짓이다(Warning).
    bool MatchLevelAgents(ObjectHandle level, Span<const NavLevelAgent> data,
                          Array<usize>& matched) noexcept;
    // data의 tile을 navmesh 원점으로 옮겨 만든다. 하나라도 만들 수 없으면 거짓이다(Warning).
    bool MakeLevelTiles(ObjectHandle level, const NavLevelAgent& data, usize agent,
                        Array<NavTileData>& tiles) noexcept;
    // tiles가 들어가게 navmesh의 tile 자리를 키운다. attachable은 상한 안에서 붙일 수 있는 앞
    // tile의 수다. rest는 tiles 뒤에 남은 tile 수다(상한을 넘으면 함께 버리는 수로 알린다). 키우지
    // 못하면 거짓이다(Warning).
    bool GrowForLevelTiles(ObjectHandle level, usize agent, Span<const NavTileData> tiles,
                           usize rest, usize& attachable) noexcept;
    // tiles를 좌표마다 part.order 차례로 쌓고 part에 적는다. 나중에 편입한 레벨의 tile이 있으면
    // 그 아래에 둔다. 실패하면 거기서 멈추고 거짓이다(Warning — total은 그
    // agent 몫 전체의 tile 수다).
    bool StackLevelTiles(ObjectHandle level, usize agent, Span<NavTileData> tiles, usize total,
                         navigation::NavLevelAgentPart& part) noexcept;
    // tile을 navmesh에 붙이고, 보이던 항목(shown 번호, 없으면 layers의 크기)의 tile을 떼어 그
    // 항목에 둔다. 실패하면 보이던 tile을 되돌린다. 오류: TakeTile과 CommitTiles의 것.
    Result<void> ShowLevelTile(usize agent, Array<navigation::NavTileLayer>& layers, usize shown,
                               NavTileData& tile) noexcept;
    // 스트리밍 셀의 데이터를 열어 agents 가운데 주 데이터와 맞는 몫의 붙이기를 줄에 넣는다(8.6.1절
    // — NavigationStreamedData.cpp). data는 장부가 쥔 byte다. 이미 줄에 있는 셀이면 그 일에 더한다.
    void AttachCell(ObjectHandle level, Span<const uint8> data, uint32 agents) noexcept;
    // level의 붙이기가 줄에 있으면 그 일이다. 없으면 nullptr이다.
    navigation::NavCellWork* FindCellAttach(ObjectHandle level) noexcept;
    // 셀 데이터의 agent 하나가 주 데이터와 맞는지다(아니면 Warning).
    bool MatchesMainData(const navigation::NavAttachedLevel& record, const NavLevelAgent& data,
                         usize agent) const noexcept;
    // 셀 tile 묶음 하나를 붙인 결과다.
    enum class CellBatch : uint8 {
        // 모두 붙였다.
        Attached,
        // 할당이나 자리 상한 때문에 그 agent의 남은 tile을 버린다(Warning).
        Stopped,
        // 데이터가 잘못되어 셀을 모두 버린다(Warning).
        Invalid,
    };
    // 셀 데이터의 agent 하나에서 first부터 count개 tile을 검사하고 붙인다.
    CellBatch AttachCellBatch(ObjectHandle level, const navigation::NavAttachedLevel& record,
                              const NavLevelAgent& data, usize first, usize count,
                              navigation::NavLevelAgentPart& part) noexcept;
    // 줄 맨 앞의 붙이기를 left개까지 한다(한 만큼 left를 줄인다). 셀을 버려야 하면 거짓이다.
    bool StepCellAttach(navigation::NavCellWork& work, usize& left) noexcept;
    // 줄 맨 앞의 떼기를 left개까지 한다(한 만큼 left를 줄인다).
    void StepCellDetach(navigation::NavCellWork& work, usize& left) noexcept;
    // 셀의 붙이기에 할 몫이 하나도 없으면 줄에서 뺀다.
    void DropEmptyCellAttach(ObjectHandle level) noexcept;
    // 붙이기가 끝난 셀의 기록에서 tile이 하나도 붙지 않은 agent 몫을 뺀다.
    void FinishCellAttach(ObjectHandle level) noexcept;
    // 셀의 떼기를 줄에 넣는다(record는 이미 기록에서 뺀 것). 넣지 못하면 바로 뗀다.
    void QueueCellDetach(ObjectHandle level, navigation::NavAttachedLevel&& record) noexcept;
    // 줄의 앞에서부터 tile을 limit개까지 붙이고 뗀다(비동기 질의를 멈춘 뒤 부른다).
    void ProcessCellWork(usize limit) noexcept;
    // 게임 중이 아니거나 설정이 0이면 줄을 바로 비운다.
    void FinishCellWorkIfImmediate() noexcept;
    // 새 주 데이터가 오기 전에 앞 맵의 주 데이터와 셀 몫을 모두 뗀다.
    void DropStreamedData(ObjectHandle main) noexcept;
    // 새 주 데이터를 붙인 뒤 앞 맵에서 온 통지를 새 맵의 바뀜으로 세지 않게 한다. 앞 맵의 레벨을
    // 기억하고, 새 맵이 저장하지 않은 요소는 실행 중 바뀜으로 쌓는다(8.7.2절 규칙 5·9).
    void ForgetEarlierMap(ObjectHandle main) noexcept;
    // 앞 맵에서 남아 곧 내려갈 레벨을 기억한다. 전제: levelData_.
    void RetireEarlierLevels(ObjectHandle main) noexcept;
    // 기억한 앞 맵의 레벨이 World에 하나도 없으면 기억을 비운다.
    void DropGoneRetiredLevels() noexcept;
    // 붙은 레벨의 기록을 빼고 뗀다(기록이 없으면 그대로). 셀은 남은 붙이기를 버리고 떼기를 줄에
    // 넣는다.
    void DetachRecordedLevel(ObjectHandle level) noexcept;
    // agent navmesh에 레벨 데이터도 형상 빌드도 남지 않았는지다(앞 맵이 남긴 빈 navmesh).
    bool IsLeftoverNavMesh(usize agent) const noexcept;
    // coord를 짓는 중인 job의 결과를 버리게 한다(셀 붙이기·떼기).
    void DiscardTileJob(usize agent, NavTileCoord coord) noexcept;
    // part에서 first부터 count개 tile을 떼고 아래 tile을 되돌린다. 되돌리지 못한 것이 있으면
    // 거짓이다.
    bool DetachLevelTiles(ObjectHandle level, bool cell, const navigation::NavLevelAgentPart& part,
                          usize first, usize count) noexcept;
    void WarnDetachIncomplete(const navigation::NavAttachedLevel& record, usize agent) noexcept;
    // 기록한 tile을 떼고 아래 tile을 되돌린 뒤 경계를 줄인다(record는 이미 기록에서 뺀 것).
    void DetachLevel(ObjectHandle level, navigation::NavAttachedLevel& record) noexcept;
    // agent navmesh 경계·높이를 base와 붙은 레벨(과 extra)의 합으로 다시 정한다.
    Result<void> RefreshLevelBounds(usize agent,
                                    const navigation::NavLevelAgentPart* extra) noexcept;
    void WarnLevelWithoutData(ObjectHandle level) noexcept;
    // 데이터 없이 형상으로 지을 때 패키지 레벨이 있으면 알린다(5.2절 ND20).
    void WarnPackageLevelsWithoutData() noexcept;
    // 주 Level이 셀을 스트리밍하는지다.
    bool MainLevelStreams() noexcept;
    // 형상 빌드가 navmesh를 바꾼 agent(all이면 모두)의 쌓기·미상주·base를 비운다.
    void ResetLevelAgents(uint64 replaced, bool all) noexcept;
    // 레벨 데이터가 하나라도 붙어 있는지다.
    bool LevelDataAttached() const noexcept;
    // 뗀 part 상자 안에서 쌓기 밖·남은 경계 밖에 있는 tile(저장 때 빈 좌표를 다시 지은 것)을
    // 지운다(5.5절 NV5d). returns면 그 레벨이 다시 올 수 있어 미상주로 둔다.
    void DropTilesLeftOutside(const navigation::NavLevelAgentPart& part, bool returns) noexcept;
    // agent가 데이터 모드(그 agent에 레벨 데이터를 처음 붙인 뒤)인지다.
    bool DataModeCaptured(usize agent) const noexcept;
    // 어느 agent든 데이터 모드인지다(전체 다시 짓기 대체 — 5.5절 NV5d).
    bool AnyAgentCaptured() const noexcept;
    // level이 자기 영역의 데이터를 가졌는지다. 꺼진 agent의 데이터만 있어도 참이다.
    bool LevelHasData(ObjectHandle level) const noexcept;
    // 데이터 모드에서 coord가 다시 지을 좌표인지다(쌓기에 있거나 navmesh 경계 — base와 붙은 레벨
    // 상자의 합 — 안의 tile, 5.5절 NV5d). 셀이 아직 올라오지 않은 좌표와 내려가는 셀이 맨 위인
    // 좌표는 거짓이다 (8.6·8.6.1절). 데이터 모드가 아니면 참이다.
    bool TileLive(usize agent, NavTileCoord coord) const noexcept;
    // coord에 보이는 tile이 level의 데이터인지다. 저장할 때 비어 있던 좌표는 아니다.
    bool TileTopOwnedBy(usize agent, NavTileCoord coord, ObjectHandle level) const noexcept;
    // 색인을 형상 없이 채운다(데이터 모드 시작·전체 다시 짓기 대체 — 5.5절 NV5d). 고정 색인이
    // 꺼져 있으면 켜고 형상 미고정으로 둔다.
    Result<void> FillModifierIndex() noexcept;
    // World 형상을 모아 고정한다(데이터 모드의 첫 다시 짓기 앞 — 짓지 않는다).
    Result<void> FreezeWorldGeometry() noexcept;
    // 요소 하나의 형상을 고정 형상 끝에 더하고 범위·고정 색인·레벨 소속을 둔다.
    Result<void> FreezeElement(const PrimitiveComponent& primitive, ObjectHandle level) noexcept;
    // level 소속 고정 요소를 뺀다(버린 index가 살아 있는 것보다 많으면 다시 채운다). 셀로 나눈
    // 맵이면 뺀 상자를 쌓는다(8.7.2절 규칙 6).
    void DropFrozenLevel(ObjectHandle level) noexcept;
    // 고정 형상을 살아 있는 범위만으로 다시 채운다.
    void CompactFrozenGeometry() noexcept;
    // 버린 index가 살아 있는 것보다 많으면 다시 채운다.
    void CompactFrozenGeometryIfWasteful() noexcept;
    // 컴포넌트 소유 Actor의 레벨이다(없으면 null).
    ObjectHandle LevelOfComponent(const Component& component) const noexcept;
    // 등록·값 바뀜·이동 통지가 어디서 왔는지다(편입 창 안이면 그 레벨 — 8.7.1절).
    navigation::NavNoticeOrigin ChangeOrigin(const Component& component) const noexcept;
    // 해제 통지가 어디서 왔는지다. 내려가는 저장 셀의 것이면 스트리밍 통지다(8.7.1절).
    navigation::NavNoticeOrigin RemovalOrigin(const Component& component) const noexcept;
    // level이 저장한 navmesh에 든 레벨인지다(주 Level이나 저장 셀 — 8.7.1절). 내려가는 앞 맵의
    // 레벨도 그렇게 본다.
    bool IsStoredLevel(ObjectHandle level) const noexcept;
    // level이 지금 주 데이터가 붙기 전 맵의 레벨인지다(8.7.1절).
    bool IsRetiredLevel(ObjectHandle level) const noexcept;
    // 아직 내려가지 않은 앞 맵의 레벨이다. 형상과 경계를 모을 때 뺀다. 없으면 null이다.
    const HashSet<ObjectHandle>* RetiredLevels() const noexcept;
    // level이 저장한 navmesh에 들지 않은 셀인지다(고정 형상에서 뺀다 — 8.7.2절 규칙 6).
    bool LeavesGeometryOut(ObjectHandle level) const noexcept;
    // agent가 셀로 나눈 맵의 주 데이터를 가졌는지다(8.7절 규칙을 따른다).
    bool StreamsCells(usize agent) const noexcept;
    bool AnyAgentStreamsCells() const noexcept;
    // coord가 바뀐 좌표인지다(8.7.1절).
    bool IsTileChanged(usize agent, NavTileCoord coord) const noexcept;
    // 쌓인 영역에서 다시 지을 좌표를 coords 뒤에 더한다. 실행 중 바뀜이 닿은 좌표와 coords에 이미
    // 든 좌표는 바뀐 좌표에 넣는다(8.7.2절 규칙 1–3·6). StreamsCells인 agent만 부른다. 오류:
    // OutOfMemory.
    Result<void> ListStreamedDirtyTiles(usize agent, Array<NavTileCoord>& coords) noexcept;
    // 레벨 tile이 붙은 좌표를 모두 바뀐 좌표에 넣고, 다시 지을 수 있는 바뀐 좌표를 (y, x) 순으로
    // coords 뒤에 더한다(8.7.2절 규칙 8). StreamsCells인 agent만 부른다. 오류: OutOfMemory.
    Result<void> ListChangedTiles(usize agent, Array<NavTileCoord>& coords) noexcept;
    // area가 닿는 좌표를 coords 뒤에 더한다. 오류: OutOfMemory.
    static Result<void> AppendAreaTiles(const NavMesh& navMesh,
                                        const navigation::NavDirtyArea& area,
                                        Array<NavTileCoord>& coords) noexcept;
    // 고정 형상이 더해지거나 빠진 상자를 dirty 영역으로 쌓는다(8.7.2절 규칙 6).
    void PushFrozenDirty(const Box<double>& bounds, const navigation::NavNoticeOrigin& origin,
                         navigation::NavDirtyFrozen frozen) noexcept;
    // PushFrozenDirty를 요소가 닿는 상자마다 부른다.
    void PushFrozenElement(const navigation::NavIndexedElement& element,
                           const navigation::NavNoticeOrigin& origin,
                           navigation::NavDirtyFrozen frozen) noexcept;
    // 편입 통지의 형상을 고정할지다(고정 뒤 편입한 데이터 레벨과 저장 셀 — 5.5절 NV5d).
    bool FreezesOnNotice(const navigation::NavNoticeOrigin& origin) const noexcept;
    // 편입한 레벨의 형상을 고정하고 셀이면 영역을 쌓는다. 오류: FreezeElement의 오류.
    Result<void> FreezeAdoptedElement(const PrimitiveComponent& primitive,
                                      const navigation::NavNoticeOrigin& origin) noexcept;
    // World 전체를 다시 고정하기를 기다리는 동안 온 형상의 영역을 쌓는다. 먼저 지은 이웃 셀의
    // tile도 고정한 뒤 다시 짓는다. 셀이 아니면 아무것도 하지 않는다.
    void PushAwaitingFreeze(const PrimitiveComponent& primitive,
                            const navigation::NavNoticeOrigin& origin) noexcept;
    void WarnNotFrozen(ObjectHandle handle, ErrorCode error) const noexcept;
    // 고정한 뒤라 따라가지 않는 형상 바뀜을 처음 한 번 알린다.
    void NoteIgnoredGeometry(const PrimitiveComponent& primitive,
                             const navigation::NavNoticeOrigin& origin) noexcept;
    // 저장한 navmesh에 들지 않은 레벨의 modifier·링크를 실행 중 바뀜으로 쌓는다(색인을 채운 뒤와
    // 새 주 데이터를 붙인 뒤 — 8.7.2절 규칙 9). 오류: OutOfMemory.
    Result<void> PushUnstoredElements() noexcept;
    // 요소 상자를 dirty 영역으로 쌓는다(받는 종류만 — 경계 volume은 경계 비교, agent 높이 포함은
    // UseAgentHeight 표지).
    void PushElementDirty(const navigation::NavIndexedElement& element, ObjectHandle handle,
                          const navigation::NavNoticeOrigin& origin) noexcept;
    // Primitive 바뀜을 따라갈지다(게임 끝 중·Static·색인 채우기 전은 거짓 — Static은 처음 한 번
    // 알린다).
    bool FollowsElementChange(PrimitiveComponent& primitive, NavElementChange change) noexcept;
    // 인스턴스 메시를 대기에 넣는다(13.3절). transforms가 있으면 바뀐 자리만 영역으로 쌓고, 비면
    // 처리할 때 앞뒤 표면을 견준다.
    void QueueInstances(PrimitiveComponent& primitive, const navigation::NavNoticeOrigin& origin,
                        Span<const Transform> transforms) noexcept;
    // 대기의 인스턴스 메시를 handle 순으로 다시 모아 색인과 고정 형상에 넣는다. frozenOnly면 고정할
    // 것만 본다. 처리하지 못한 것이 남으면 거짓이다.
    bool ProcessPendingInstances(bool frozenOnly) noexcept;
    // 인스턴스 메시 하나를 다시 모은다. 오류: 수집과 색인의 오류(부른 쪽이 대기에 남긴다).
    Result<void> UpdateInstances(PrimitiveComponent& primitive,
                                 const navigation::NavPendingInstances& item) noexcept;
    // 앞뒤 표면에서 다른 인스턴스의 상자를 쌓는다. 형상이 다르거나 너무 많으면 모든 칸 상자를
    // 쌓는다. 없는 표면은 null이다.
    void PushSurfaceChange(const NavInstancedSurface* before, const NavInstancedSurface* after,
                           ObjectHandle handle, const navigation::NavNoticeOrigin& origin) noexcept;
    void PushInstanceArea(const Box<double>& bounds,
                          const navigation::NavNoticeOrigin& origin) noexcept;
    // primitive 주인의 nav 관여 컴포넌트를 대기에 넣는다(2.7.1절 ND58 — 판정·대기 넣기만).
    void QueueOwnerRelevant(const PrimitiveComponent& primitive,
                            const navigation::NavNoticeOrigin& origin) noexcept;
    // owner의 등록된 nav 관여 컴포넌트마다 visit(NavRelevantComponent&)다. 목록 할당 실패면 거짓.
    template <class Visit>
    bool ForEachOwnerRelevant(ObjectHandle owner, Visit&& visit) noexcept;
    // 등록된 모든 nav 관여 컴포넌트의 변환 구독을 맞춘다(색인 채운 뒤 — root가 늦게 정해진 것).
    void SyncRelevantSubscriptions() noexcept;
    // 대기에 넣는다(실패는 다음 Tick 전체 다시 짓기).
    void QueueRelevant(ObjectHandle component, const navigation::NavNoticeOrigin& origin) noexcept;
    // nav 관여 컴포넌트 바뀜을 대기에 넣을지다(게임 끝 중·Static·색인 채우기 전은 거짓).
    bool AcceptsRelevantChange() noexcept;
    // 대기의 nav 관여 컴포넌트를 handle 순으로 다시 모은다(Tick 처음 — ND57).
    void ProcessPendingRelevant() noexcept;
    // nav 관여 컴포넌트 하나를 다시 모아 색인·dirty를 고친다.
    void RecollectRelevant(NavRelevantComponent& component,
                           const navigation::NavNoticeOrigin& origin) noexcept;
    // 붙이기·떼기가 agent의 짓는 중 job 결과를 무효로 한다.
    void BumpAttachStamp(usize agent) noexcept;
    // 떼기로 되돌린 좌표를 대기에 넣는다(ModifiersOnly — 저장 당시 tile이다).
    void QueueRestoredTile(usize agent, NavTileCoord coord) noexcept;
    // 다시 지은 tile을 commit한다. 데이터 모드에서 자리가 모자라면 키우고, 그래도 안 되면 Warning
    // 뒤 묶음을 버리고 성공이다(전체 다시 짓기를 부르지 않는다).
    Result<void> CommitRebuiltTiles(usize agent, Span<NavTileData> tiles) noexcept;
    // 디버그 표시가 켜져 있으면 막 붙은 tile을 적는다(9.6절 ND79).
    void NoteRebuiltTiles(usize agent, Span<const NavTileData> tiles) noexcept;
    // 형상과 색인의 디버그 표시다(9.6절). 오류: 수집과 할당 실패.
    Result<void> DrawDebugInputs(const navigation::NavDebugConfig& config, const Vec3d& viewer,
                                 LineBatcher& out) noexcept;
    // agent의 화면 요약 값이다(9.7절).
    navigation::NavDebugInformation
    InformationOf(usize agent, const navigation::NavDebugConfig& config) const noexcept;
    // 디버그 표시 실패를 World마다 한 번 알린다.
    void ReportDebugFailure(const char* part, ErrorCode error) noexcept;
    // 데이터 모드의 전체 다시 짓기 대체다(색인 다시 채우기 뒤 경계 좌표를 모두 대기에 넣는다).
    bool RequeueLevelDataTiles() noexcept;
    // components의 link 컴포넌트를 모두 투영해 link 표를 새로 만든다(대기를 비운다 — 시작 빌드·
    // Rebuild·데이터 모드 색인 채우기, 6.3.2절). 오류: OutOfMemory.
    Result<void> RefreshLinkTable(Span<const ObjectHandle> components) noexcept;
    // 투영 대기를 handle 순으로 투영해 표를 고치고 옛·새 경계를 dirty 영역으로 쌓는다(OnTick 처음).
    void ProjectPendingLinks() noexcept;
    // link 표에서 component를 빼고 옛 경계를 쌓는다(해제·관여 끝).
    void RemoveNavLink(ObjectHandle component, const navigation::NavNoticeOrigin& origin) noexcept;
    // link 경계를 dirty 영역으로 쌓는다(받는 갱신 방식만 — 비었으면 아무것도 하지 않는다).
    void PushLinkDirty(const Box<double>& bounds, ObjectHandle source,
                       const navigation::NavNoticeOrigin& origin) noexcept;
    // link 경계 높이 여유다(지원 agent마다 maxStepHeight + 2 × cellHeight의 가장 큰 값 — 6.3.2절).
    double LinkBoundsHeight() const noexcept;
    // custom link 표에서 죽은 handle 칸을 지운다(6.11절 ND46).
    void PruneDeadCustomLinks() noexcept;
    // 등록·해제로 미룬 칠하기를 모든 agent navmesh에 한 번 한다(OnTick 처음 — 비동기 질의를 멈춘
    // 뒤, 6.11절 ND46 개정 82).
    void PaintDirtyCustomLinks() noexcept;
    // id link 다각형 가운데 paint와 다른 것이 올라온 tile에 있는지다(칠할 것이 없으면 비동기
    // 질의를 멈추지 않는다).
    bool CustomLinkNeedsPaint(NavLinkId id, const navigation::NavLinkPaint& paint) const noexcept;
    // 편입을 마친 level의 tile에 표에 없는 smart link id가 있으면 id마다 Warning이다(6.11절 ND48 —
    // 레벨 인스턴스의 구운 smart link는 닫힌 채다, UE와 같은 한계).
    void WarnUnregisteredLevelLinks(ObjectHandle level) noexcept;
    // id link 다각형에 칠할 값이다(등록·살아 있음이면 link area의 area 표 값, 아니면 Null·flags
    // 0). warn이면 모르는 area를 Warning한다(UpdateCustomLink — 붙이기 칠하기는 되풀이하지 않는다).
    navigation::NavLinkPaint ResolveLinkPaint(NavLinkId id, bool warn) const noexcept;
    // agent navmesh의 coords tile(all이면 모든 tile)의 smart link를 칠한다(6.11절 ND48 — 붙이는
    // 길마다 builder 호출 뒤). only가 0이 아니면 그 id만이다. 바뀐 다각형이 있으면 판을 올린다.
    void PaintCustomLinks(usize agent, Span<const NavTileCoord> coords, bool all,
                          NavLinkId only = {}) noexcept;
    // boxes의 tile 가운데 대기 중이거나 짓는 중인 좌표 수다(상자가 겹쳐도 한 번). rebuilt((y, x)
    // 순서)의 좌표는 세지 않는다.
    Result<uint32> CountUnfinishedTiles(usize agent, Span<const Box<double>> boxes,
                                        Span<const NavTileCoord> rebuilt) const noexcept;
    // Tick의 navmesh 갱신이다(OnTick이 부른 뒤 관찰을 본다 — 이른 return 포함, 6.4절).
    void TickNavMeshes(const TickContext& context) noexcept;
    // 관찰한 경로의 통로 생존을 보고 사건을 모아 부른다(6.4절 ND30 — Tick 끝).
    void CheckWatchedPaths() noexcept;
    // 관찰을 사건 없이 지운다(EndPlay·Deinitialize — Debug 로그로 수).
    void ClearWatchedPaths(const char* when) noexcept;
    // 도는 비동기 경로 작업을 멈추고 기다린다(6.5절 ND31 — navmesh 상태를 바꾸기 전, OnTick 처음).
    // 끝낸 질의는 Done, 나머지는 대기열로 돌아간다.
    void StopAsyncQueries() noexcept;
    // 대기 중인 요청이 고른 agent가 꺼졌으면 다시 고른다(StopAsyncQueries 뒤에 부른다).
    void ReselectAsyncAgents() noexcept;
    // 끝난 비동기 경로 결과를 요청 차례로 전달한다(OnTick 처음 — 멈춘 뒤).
    void DeliverAsyncPaths() noexcept;
    // 대기열 전체를 worker 작업 하나로 넘긴다(OnTick 끝 — scheduler가 없으면 그 자리에서 돈다).
    void SubmitAsyncPaths() noexcept;
    // 남은 요청을 전달하지 않고 지운다(EndPlay·Deinitialize — Debug 로그로 수).
    void ClearAsyncPaths(const char* when) noexcept;

    World* world_ = nullptr;
    Array<NavAgentConfig> agents_;
    Array<NavMesh> navMeshes_;
    NavAreaTable areas_;
    // agents_의 이름을 담은 pool이다(12.3절 — World registry pool, 없으면 설정 문맥 pool).
    NamePool* agentNames_ = nullptr;
    // 이 맵이 켠 agent다(bit i가 agent i — 12.3절). 0이면 navigation을 갖지 않는다.
    uint32 enabledAgents_ = 0;
    // 맵이 정한 기본 agent 번호다.
    usize defaultAgent_ = NoDefaultNavAgent;
    // 지원 agent가 없을 때(Initialize 전·Deinitialize 뒤) 질의가 쓰는 빈 navmesh다.
    NavMesh empty_;
    // Static이 아니면 Initialize가 만든다(색인·dirty 영역·agent별 대기 tile).
    UniquePtr<navigation::NavDynamicState> dynamic_;
    uint64 buildCount_ = 0;
    uint64 tileRebuildCount_ = 0;
    NavRuntimeGeneration runtimeGeneration_ = NavRuntimeGeneration::Static;
    // 프로젝트 설정의 갱신 방식이다(Editor World는 Dynamic). 맵이 Static으로 바꿀 수 있다.
    NavRuntimeGeneration projectGeneration_ = NavRuntimeGeneration::Static;
    bool allowClientSideNavigation_ = false;
    // 프로젝트의 게임이 저장한 tile 표면에서 다시 짓는지다(DynamicModifiersOnly이고 활성 tile
    // 모드가 아님 — 14.4절).
    bool projectStoresSurfaces_ = false;
    // 마지막으로 적용한 맵 설정과 그때의 권한이다. mapSettingsKnown_이 거짓이면 다음에 다시 읽는다.
    WorldNavigationSettings mapSettings_;
    bool mapSettingsKnown_ = false;
    bool mapAuthority_ = true;
    // 맵 설정이 바꾼 agent로 다시 지어야 한다(편집 World).
    bool mapRebuildPending_ = false;
    // 맵 설정을 푼 값과, 거기에 덮어쓰기를 적용한 지금 값이다(12.7.3절).
    ResolvedSettings mapValue_;
    ResolvedSettings settingsValue_;
    // 등록된 차례의 덮어쓰기다.
    Array<SettingsOverride> overrides_;
    // 플레이 중에 등록되어 다음 Tick에 적용할 것이다.
    Array<SettingsOverride> newOverrides_;
    // overrides_가 바뀐 횟수와, 편집 World가 기다리는 횟수, 마지막으로 적용한 횟수다.
    uint64 overridesRevision_ = 0;
    uint64 waitingOverrides_ = 0;
    uint64 appliedOverrides_ = 0;
    // 편집 World가 기다리는 맵 설정과 남은 시간(초)이다.
    WorldNavigationSettings waitingSettings_;
    bool waitingForSettings_ = false;
    double settingsWait_ = 0.0;
    // 마지막으로 편입한 주 Level이다. 내려간 뒤에도 남는다.
    ObjectHandle mapLevel_;
    // navigation을 갖지 않는 까닭이다(LogNavigationOff).
    const char* navigationOff_ = "";
    bool skipHeightCheck_ = false;
    // Static·DynamicModifiersOnly가 따라가지 않는 바뀜을 버린 것을 알렸다(처음 한 번 Info).
    bool ignoredChangeLogged_ = false;
    bool built_ = false;
    // 다음 Tick에 전체를 다시 짓는다(빌드 실패 재시도·경계 바뀜·갱신 실패).
    bool fullRebuildRequested_ = false;
    // 메모리 부족 재시도 중이다(Warning은 재시도에 들어갈 때 한 번).
    bool buildRetrying_ = false;
    // 수집 Warning을 남긴 대상이다(대상마다 한 번 — Initialize에서 비운다).
    NavCollectWarnings collectWarnings_;
    // 큰 dirty 영역 Warning 문턱(cm — 0이면 끔, Editor World는 늘 0)이다.
    double dirtyAreaWarningSize_ = 0.0;
    // worker tile job 동시 상한 설정이다(실제 상한은 worker 수와의 작은 값).
    int32 maxTileJobs_ = NavDefaultMaxSimultaneousTileJobs;
    // 한 Tick에 붙이고 떼는 셀 tile 수의 상한 설정이다(0이면 한 번에).
    int32 maxStreamedTiles_ = NavDefaultMaxStreamedTilesPerTick;
    // BeginPlay 뒤이고 EndPlay 전이다(셀 tile을 나눠 붙이는 동안).
    bool playing_ = false;
    bool warnedUnknownName_ = false;
    bool warnedUnknownSize_ = false;
    // 디버그 표시 실패를 알렸다(World마다 한 번).
    bool debugDrawFailureLogged_ = false;
    // 등록된 invoker다(actor → 입력 값 — 4.10절 NV4c).
    HashMap<ObjectHandle, InvokerEntry> invokers_;
    // nav 관여 컴포넌트를 가진 주인 Actor → 등록 수다(2.7.1절 — 갱신 방식과 상관없이 쥔다).
    HashMap<ObjectHandle, uint32> relevantOwners_;
    // nav 관여 컴포넌트를 다시 모은 횟수다.
    uint64 relevantCollectCount_ = 0;
    uint64 instancedCollectCount_ = 0;
    // 설정 generateOnlyAroundInvokers와 그것이 실제로 켠 활성 tile 모드다.
    bool generateOnlyAroundInvokers_ = false;
    bool activeTiles_ = false;
    // invoker 갱신 간격(초)이다.
    double invokerUpdateInterval_ = NavDefaultActiveTilesUpdateInterval;
    // 활성 tile 모드 아님을 알렸다(처음 등록 때 한 번).
    bool invokerModeLogged_ = false;
    // 레벨 navigation 데이터 붙이기 상태다(Static·DynamicModifiersOnly Game·Tryout World만 —
    // 활성 tile 모드 제외 — Initialize가 만든다).
    UniquePtr<navigation::NavLevelDataState> levelData_;
    // 편입한 레벨의 장부다(12.7.5절 — Initialize가 만든다).
    UniquePtr<navigation::NavLevelLedger> ledger_;
#if ROCKS_WITH_EDITOR_DATA
    // 편집 World만 갖는 상태다(15장 — Initialize가 만든다).
    UniquePtr<navigation::NavEditorState> editor_;
#endif
    // 형상을 고정한 수다(시험 — GeometryFreezeCount).
    uint64 geometryFreezeCount_ = 0;
    // 데이터 모드 전체 다시 짓기 대체가 할당 실패로 되풀이 중이다(Warning은 처음 한 번).
    bool dataRequeueRetrying_ = false;
    // 데이터 모드 형상 고정이 할당 실패로 되풀이 중이다(Warning은 처음 한 번).
    bool freezeRetrying_ = false;
    // 형상 전체 빌드를 했다(5.2절 ND20 — 데이터 없는 레벨 Warning 판정).
    bool geometryBuilt_ = false;
    // 다음 Tick에 navigation을 시작한다(RestartNextTick).
    bool startPending_ = false;
    // off-mesh link 표·투영 대기다(6.3.2절 — Initialize가 만든다).
    UniquePtr<navigation::NavLinkTable> links_;
    // smart link 표다(6.11절 ND46 — Initialize가 만든다).
    UniquePtr<navigation::NavCustomLinkTable> customLinks_;
    // 등록·해제 뒤 칠하기가 남았다(다음 OnTick 처음에 모아 칠한다).
    bool customLinksDirty_ = false;
    // 경로 관찰 목록이다(6.4절 — Initialize가 만든다).
    UniquePtr<navigation::NavPathWatchList> watches_;
    // 비동기 경로 요청 목록이다(6.5절 — Initialize가 만든다).
    UniquePtr<navigation::NavAsyncPathList> asyncPaths_;
    // crowd 관리자다(7.6절 NV7b2 — Initialize가 만들고 엔진 단계 CrowdUpdate에 단다).
    UniquePtr<navigation::NavCrowdManager> crowd_;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::NavigationWorldSubsystem, ROCKS_NAVIGATION_API)
