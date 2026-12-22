#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Navigation/NavCrowdSettings.h>
#include <Navigation/NavMesh.h>
#include <World/Navigation/NavCrowd.h>
#include <World/Navigation/INavCrowdAgent.h>
#include <World/WorldTypes.h>

#include "NavDetourFilter.h"

class dtCrowd;

namespace rocks {

class NavigationWorldSubsystem;
class World;

namespace navigation {

// crowd filter 칸 수다(Detour DT_CROWD_MAX_QUERY_FILTER_TYPE — 관리자 사본도 같은 수).
inline constexpr int NavCrowdFilterSlotCount = 16;

// crowd 관리자다(Docs/Design/Navigation 7.6절 NV7b2 — UE UCrowdManager). subsystem이 Game·Tryout
// World에서 만들어 쥐고 World 엔진 단계 CrowdUpdate(PrePhysics 시작)에 Tick을 단다. crowd는 agent 0
// navmesh의 Detour navmesh 하나를 쓰고, crowd 다시 만들기·알림은 Tick 처음뿐이다(ND39). 그 밖에서
// navmesh가 바뀌었으면(낡은 crowd) Detour 질의를 부르지 않는다 — 요청은 거짓이다.
//
// 스레드: World 게임 스레드에서만 부른다.
class NavCrowdManager final : public NavCrowd {
public:
    // 설정(없으면 기본)을 지금 값으로 읽어 만든다. 실패: OutOfMemory(패턴 사본).
    static Result<UniquePtr<NavCrowdManager>> Create(NavigationWorldSubsystem& owner,
                                                     World& world) noexcept;

    NavCrowdManager(NavigationWorldSubsystem& owner, World& world) noexcept;
    ~NavCrowdManager() override;

    NavCrowdManager(const NavCrowdManager&) = delete;
    NavCrowdManager& operator=(const NavCrowdManager&) = delete;

    // World 엔진 단계 CrowdUpdate 콜백이다(user = 관리자). pause 중에는 바로 돌아간다.
    static Result<void> RunStage(World& world, const TickContext& context, void* user) noexcept;

    // crowd 한 Tick이다(7.1절 UE Tick 차례 — 설정 읽기 → 맞추기 → 알림 → 단계 → 미룬 등록).
    void Tick(float deltaSeconds) noexcept;

    // 게임 끝: 기록·crowd를 알림 없이 지운다(Debug 로그로 수). 뒤 등록은 기록만 받는다.
    void EndPlay() noexcept;

    // Tick(알림·콜백 포함) 중이거나 agent 조회 콜백 안인지다(subsystem Rebuild가 Busy로
    // 거부한다).
    bool IsTicking() const noexcept {
        return ticking_ || queryDepth_ != 0;
    }

    // 시험·진단: crowd가 있는지, 만든 횟수다(처음 포함).
    bool HasDetourCrowd() const noexcept {
        return crowd_ != nullptr;
    }

    uint64 CrowdCreationCount() const noexcept {
        return creationCount_;
    }

    NavCrowdAgentId RegisterAgent(INavCrowdAgent& agent) noexcept override;
    bool UnregisterAgent(NavCrowdAgentId id) noexcept override;
    bool UpdateAgentParams(NavCrowdAgentId id) noexcept override;
    bool UpdateAgentState(NavCrowdAgentId id) noexcept override;
    bool SetAgentMovePath(NavCrowdAgentId id, const NavPath& path, int32 sectionStart,
                          int32 sectionEnd, const Vec3d& sectionEndLocation,
                          const NavQueryFilter* filter = nullptr) noexcept override;
    bool SetAgentMoveTarget(NavCrowdAgentId id, const Vec3d& target,
                            const NavQueryFilter* filter = nullptr) noexcept override;
    bool SetAgentMoveDirection(NavCrowdAgentId id, const Vec3d& direction) noexcept override;
    bool ClearAgentMoveTarget(NavCrowdAgentId id) noexcept override;
    bool PauseAgent(NavCrowdAgentId id) noexcept override;
    bool ResumeAgent(NavCrowdAgentId id, bool replan = true) noexcept override;
    bool OnAgentFinishedCustomLink(NavCrowdAgentId id) noexcept override;
    bool IsAgentValid(NavCrowdAgentId id) const noexcept override;
    int32 NearbyAgentCount(NavCrowdAgentId id) const noexcept override;
    int32 NearbyAgentLocations(NavCrowdAgentId id, Array<Vec3d>& out) const noexcept override;
    uint32 AgentCount() const noexcept override;
    uint32 AgentIndex() const noexcept override;
    uint64 BuildSerial() const noexcept override;
    bool IsRebuildPending() const noexcept override;
    bool AvoidanceConfig(uint32 index, NavCrowdAvoidanceConfig& out) const noexcept override;
    bool SetAvoidanceConfig(uint32 index, const NavCrowdAvoidanceConfig& config) noexcept override;
    void SetOffmeshConnectionPruning(bool prune) noexcept override;
    void SetSingleAreaVisibilityOptimization(bool enable) noexcept override;

private:
    // 사용자 패턴 하나다(설정 검사가 표본 1–16개를 보장한다).
    struct Pattern {
        uint32 count = 0;
        float angles[NavCrowdMaxPatternSamples] = {};
        float radii[NavCrowdMaxPatternSamples] = {};
    };

    // crowd 설정 값이다(지금 값과 마지막에 읽은 등록 설정 값 — 7.6절 ND41).
    struct Values {
        explicit Values(Allocator& allocator) noexcept : patterns(allocator) {
        }

        int32 maxAgents = 0;
        float maxAgentRadius = 0.0f;
        int32 maxAvoidedAgents = 0;
        int32 maxAvoidedWalls = 0;
        float navmeshCheckInterval = 0.0f;
        float pathOptimizationInterval = 0.0f;
        float separationDirClamp = 0.0f;
        float pathOffsetRadiusMultiplier = 0.0f;
        bool singleAreaVisibilityOptimization = false;
        bool pruneStartedOffmeshConnections = false;
        bool earlyReachTestOptimization = false;
        bool allowPathReplan = false;
        bool resolveCollisions = false;
        NavCrowdAvoidanceConfig avoidance[NavCrowdMaxAvoidanceConfigs];
        Array<Pattern> patterns;
    };

    // agent 기록이다(id 오름차순).
    struct Record {
        NavCrowdAgentId id = InvalidNavCrowdAgentId;
        // 해제하면 바로 null이다(Tick 안이면 기록은 Tick 끝에 지운다).
        INavCrowdAgent* agent = nullptr;
        // Detour 번호다(crowd 밖이면 -1).
        int32 index = -1;
        // 넣을 때의 시뮬레이션 여부다(UE bIsSimulated).
        bool simulated = false;
        // 마지막에 읽은 매개변수가 Enabled인지다(ApplyVelocity만 거른다).
        bool enabledNow = false;
        bool wantsPathOptimization = false;
        // 비유한 위치·속도·속력 Warning을 남겼는지다(유효해지면 다시 알린다).
        bool invalidInputWarned = false;
        // 비유한 움직이는 목표 Warning을 남겼는지다(유한해지면 다시 알린다).
        bool invalidGoalWarned = false;
        // EnsureCrowd가 쓰는 표지다(앞 crowd에 있었는지).
        bool wasInCrowd = false;
        float pathOptimizationRemaining = 0.0f;
        NavPolyRef previousPoly = 0;
    };

    enum class NoticeKind : uint8 {
        Reset,
        Rejected
    };

    // 다음 Tick 처음에 보낼 알림이다.
    struct Notice {
        NavCrowdAgentId id = InvalidNavCrowdAgentId;
        NoticeKind kind = NoticeKind::Reset;
    };

    static Result<void> FillValues(const NavCrowdSettings& settings, Values& out) noexcept;
    const NavCrowdSettings& RegisteredSettings() const noexcept;
    const NavMesh::State* CurrentState() const noexcept;
    // crowd가 지금 Detour navmesh로 만든 것이면 그 crowd, 아니면 null이다.
    dtCrowd* UsableCrowd() const noexcept;
    // 자리 키우기(빌드 번호 같음·Detour navmesh 바뀜)면 crowd를 새 navmesh에 다시 묶는다(7.6절
    // NV7b2b2). 실패면 Warning 뒤 다음 Tick 다시 만들기다. 다시 묶었으면 참이다.
    bool TryRebind() noexcept;
    // Tick·조회 밖이면 다시 묶기를 해 본 뒤의 UsableCrowd다(등록·요청 — 자리 키우기는 subsystem
    // Tick·레벨 붙이기에서 일어나 다음 crowd Tick까지 기다리지 않는다).
    dtCrowd* LiveCrowd() noexcept;
    Record* Find(NavCrowdAgentId id) noexcept;
    const Record* Find(NavCrowdAgentId id) const noexcept;
    // 해제하지 않은 기록(미룬 등록 포함)에 agent가 있으면 참이다.
    bool IsRegistered(const INavCrowdAgent& agent) const noexcept;
    // 기록이 crowd 안이고 접점이 살아 있으면 그 기록이다(crowd는 UsableCrowd로 따로 본다).
    Record* FindInCrowd(NavCrowdAgentId id) noexcept;
    const Record* FindInCrowd(NavCrowdAgentId id) const noexcept;

    void ReadSettings() noexcept;
    void EnsureCrowd() noexcept;
    Result<void> CreateCrowd(const NavMesh::State& state) noexcept;
    void DestroyCrowd() noexcept;
    Result<void> ApplyAvoidance(uint32 index) noexcept;
    // agent를 crowd에 넣는다. 거부면 Warning 뒤 거짓이다(알림은 호출자).
    bool Insert(Record& record) noexcept;
    // 알림을 id 차례로 쌓는다. 같은 id의 앞 알림은 새 것으로 바꾼다(마지막 상태만 보낸다).
    void QueueNotice(NavCrowdAgentId id, NoticeKind kind) noexcept;
    // agent 조회 콜백 안이면 Error 뒤 참이다(조회 안에서 NavCrowd를 바꾸면 계약 위반).
    bool RejectInQuery(const char* operation) const noexcept;
    void DeliverNotices() noexcept;
    void RunSteps(dtCrowd& crowd, float deltaSeconds) noexcept;
    void PrepareAgentStep(dtCrowd& crowd, Record& record, float deltaSeconds) noexcept;
    void PostMovePointUpdate(dtCrowd& crowd) noexcept;
    void UpdateAgentPaths(dtCrowd& crowd) noexcept;
    void ApplyVelocity(dtCrowd& crowd, Record& record) noexcept;
    // Tick 끝: 해제한 기록을 지우고 미룬 등록을 넣는다.
    void FlushPending() noexcept;
    void RemoveRecordAt(usize position) noexcept;
    // 이동 요청 대상이다: 조회 안이 아니고 crowd를 쓸 수 있고 기록이 crowd 안 시뮬레이션 agent면 그
    // 기록(crowd는 crowd에 쓴다), 아니면 null이다(조회 안이면 Error).
    Record* RequestTarget(NavCrowdAgentId id, const char* operation, dtCrowd*& crowd) noexcept;
    // 질의 filter를 비용 사본으로 만든다(null·덮어쓰기 없음은 navmesh 기본). 잘못된 filter는 거짓
    // (Warning은 navmesh당 한 번 — 동기 질의와 같은 표지).
    bool ResolveCosts(const NavQueryFilter* filter, NavFilterCosts& out) noexcept;
    // costs의 filter 칸 사본을 고른다(7.6절 NV7b2b1 — dtCrowd 칸 고르기와 같은 차례). agentIndex는
    // 옮길 agent(넣기면 −1)다. 빈 칸이 없으면 Warning 뒤 null이다.
    const NavDetourFilter* TakeFilterSlot(dtCrowd& crowd, int agentIndex,
                                          const NavFilterCosts& costs, NavCrowdAgentId id) noexcept;
    // agent가 관리자가 고른 칸에 들었는지 본다(아니면 계약 위반 Error 뒤 거짓 — 7.6절 NV7b2b1).
    bool SlotMatches(dtCrowd& crowd, int agentIndex, const NavDetourFilter* slot,
                     NavCrowdAgentId id) noexcept;
    // agent filter 칸을 filter로 바꾼다(UE updateAgentFilter).
    bool ApplyAgentFilter(dtCrowd& crowd, const Record& record,
                          const NavQueryFilter* filter) noexcept;

    NavigationWorldSubsystem& owner_;
    World& world_;
    // 등록 설정이 없을 때 읽는 기본값이다.
    NavCrowdSettings defaults_;
    Values current_;
    Values lastRead_;
    dtCrowd* crowd_ = nullptr;
    // crowd를 만든 Detour navmesh 판이다.
    uint64 crowdMeshSerial_ = 0;
    // crowd를 만든 navmesh 빌드 번호다(같으면 자리 키우기 — 다각형 ref가 그대로다).
    uint64 crowdBuildSerial_ = 0;
    // filter 칸 사본이다(dtCrowd 칸 번호와 같은 자리 — crowd가 포인터를 쥔다, 7.6절 NV7b2b1).
    NavDetourFilter filterSlots_[NavCrowdFilterSlotCount];
    // crowd를 만든 navmesh의 기본 filter 비용과 생성 heuristic 배율이다.
    NavFilterCosts defaultCosts_;
    float generationHeuristicScale_ = 0.0f;
    Vec3d origin_{};
    Array<Record> records_;
    // Tick 안 등록이다(Tick 끝에 records_ 끝에 붙인다).
    Array<Record> pendingRecords_;
    // Tick 끝에 records_와 바꿀 자리다. Tick은 records_의 원소를 쥔 채 콜백을 부르므로 그 안의
    // 등록은 records_를 키우지 않고 여기에 자리를 잡는다.
    Array<Record> nextRecords_;
    Array<Notice> notices_;
    // UE AgentFlags(Detour 번호마다 — 움직이는 목표 표시).
    Array<uint8> agentFlags_;
    NavCrowdAgentId nextId_ = 1;
    uint64 creationCount_ = 0;
    bool ticking_ = false;
    // agent 조회 콜백 깊이다(0이 아니면 등록·해제·갱신 거부).
    uint32 queryDepth_ = 0;
    bool ended_ = false;
    bool recreateRequested_ = false;
    bool creationWarned_ = false;
};

} // namespace navigation

} // namespace rocks
