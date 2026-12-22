// crowd 관리자(Docs/Design/Navigation 7.6절 NV7b2 — UE UCrowdManager).
#include "NavCrowdManager.h"

#include "NavCoordinates.h"
#include "NavMeshState.h"
#include "NavigationLog.h"

#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Navigation/NavigationAllocator.h>
#include <Navigation/NavigationSettings.generated.h>
#include <Navigation/NavigationSettings.h>
#include <Navigation/NavTileJobTestHooks.h>
#include <Navigation/NavigationWorldSubsystem.h>
#include <Platform/Atomics.h>
#include <World/Navigation/NavPath.h>
#include <World/Navigation/NavQueryFilter.h>
#include <World/World.h>

#include <DetourCommon.h>
#include <DetourCrowd.h>
#include <string.h>

namespace rocks::navigation {

namespace {

// Detour 번호가 없다는 표지다(crowd 밖).
constexpr int32 NavCrowdNoIndex = -1;
static_assert(NavCrowdFilterSlotCount == DT_CROWD_MAX_QUERY_FILTER_TYPE,
              "crowd filter slot copies must match dtCrowd filter slots");

// UE PostMovePointUpdate의 목표 갱신 표지다(AgentFlags bit).
constexpr uint8 NavCrowdUpdateDestinationFlag = 1;
// UE PostMovePointUpdate가 꺾이는 점을 목표로 바꾸는 통로 길이 상한이다(이보다 짧을 때만).
constexpr int NavCrowdMovingGoalMaxCorridor = 5;

// agent 조회 콜백 동안 깊이를 올린다(그 안의 등록·해제·갱신은 거부).
class CrowdQueryScope final {
public:
    explicit CrowdQueryScope(uint32& depth) noexcept : depth_(depth) {
        ++depth_;
    }

    ~CrowdQueryScope() {
        --depth_;
    }

    CrowdQueryScope(const CrowdQueryScope&) = delete;
    CrowdQueryScope& operator=(const CrowdQueryScope&) = delete;

private:
    uint32& depth_;
};

bool IsFiniteNonNegative(float value) noexcept {
    return math::IsFinite(value) && value >= 0.0f;
}

bool SameAvoidance(const NavCrowdAvoidanceConfig& left,
                   const NavCrowdAvoidanceConfig& right) noexcept {
    return left.velocityBias == right.velocityBias &&
           left.desiredVelocityWeight == right.desiredVelocityWeight &&
           left.currentVelocityWeight == right.currentVelocityWeight &&
           left.sideBiasWeight == right.sideBiasWeight &&
           left.impactTimeWeight == right.impactTimeWeight &&
           left.impactTimeRange == right.impactTimeRange &&
           left.sideBiasThreshold == right.sideBiasThreshold &&
           left.rightSideBias == right.rightSideBias &&
           left.customPatternIndex == right.customPatternIndex &&
           left.adaptiveDivisions == right.adaptiveDivisions &&
           left.adaptiveRings == right.adaptiveRings && left.adaptiveDepth == right.adaptiveDepth;
}

void ToDetourAvoidance(const NavCrowdAvoidanceConfig& config,
                       dtObstacleAvoidanceParams& out) noexcept {
    out.velBias = config.velocityBias;
    out.weightDesVel = config.desiredVelocityWeight;
    out.weightCurVel = config.currentVelocityWeight;
    out.weightSide = config.sideBiasWeight;
    out.weightToi = config.impactTimeWeight;
    out.horizTime = config.impactTimeRange;
    out.sideBiasThreshold = config.sideBiasThreshold;
    out.weightRightBias = config.rightSideBias;
    out.patternIdx = config.customPatternIndex;
    out.adaptiveDivs = config.adaptiveDivisions;
    out.adaptiveRings = config.adaptiveRings;
    out.adaptiveDepth = config.adaptiveDepth;
}

// crowd 표지를 Detour 표지로 옮긴다(UE GetAgentParams — 띄우기는 늘 켜짐이라 OFFSET_PATH는 없다).
unsigned short ToDetourFlags(NavCrowdUpdateFlags flags) noexcept {
    uint32 out = 0;
    if (HasNavCrowdUpdateFlag(flags, NavCrowdUpdateFlags::AnticipateTurns)) {
        out |= DT_CROWD_ANTICIPATE_TURNS;
    }

    if (HasNavCrowdUpdateFlag(flags, NavCrowdUpdateFlags::ObstacleAvoidance)) {
        out |= DT_CROWD_OBSTACLE_AVOIDANCE;
    }

    if (HasNavCrowdUpdateFlag(flags, NavCrowdUpdateFlags::Separation)) {
        out |= DT_CROWD_SEPARATION;
    }

    if (HasNavCrowdUpdateFlag(flags, NavCrowdUpdateFlags::OptimizeVisibility)) {
        out |= DT_CROWD_OPTIMIZE_VIS | DT_CROWD_OPTIMIZE_VIS_MULTI;
    }

    if (HasNavCrowdUpdateFlag(flags, NavCrowdUpdateFlags::OptimizeTopology)) {
        out |= DT_CROWD_OPTIMIZE_TOPO;
    }

    if (HasNavCrowdUpdateFlag(flags, NavCrowdUpdateFlags::SlowdownAtGoal)) {
        out |= DT_CROWD_SLOWDOWN_AT_GOAL;
    }

    return static_cast<unsigned short>(out);
}

// agent 값을 읽어 Detour 매개변수를 채운다(UE GetAgentParams — 최대 속력·가속은 넣지 않는다).
// 거부 사유가 있으면 그 문구다(그때 out은 쓰지 않는다).
const char* ReadAgentParams(const INavCrowdAgent& agent, float maxAgentRadius,
                            NavCrowdAgentParams& params, dtCrowdAgentParams& out) noexcept {
    float radius = 0.0f;
    float halfHeight = 0.0f;
    agent.CrowdCollision(radius, halfHeight);
    params = agent.CrowdParams();
    if (!IsFiniteNonNegative(radius) || !IsFiniteNonNegative(halfHeight)) {
        return "collision radius or half height is not finite and non-negative";
    }

    if (radius > maxAgentRadius) {
        return "radius exceeds the crowd maxAgentRadius";
    }

    if (!IsFiniteNonNegative(params.collisionQueryRange) ||
        !IsFiniteNonNegative(params.pathOptimizationRange) ||
        !IsFiniteNonNegative(params.separationWeight)) {
        return "query range, path optimization range or separation weight is not finite and "
               "non-negative";
    }

    if (!math::IsFinite(params.avoidanceRangeMultiplier) ||
        params.avoidanceRangeMultiplier <= 0.0f) {
        return "avoidance range multiplier is not finite and positive";
    }

    out = dtCrowdAgentParams{};
    out.radius = radius;
    out.height = halfHeight * 2.0f;
    out.collisionQueryRange = params.collisionQueryRange;
    out.pathOptimizationRange = params.pathOptimizationRange;
    out.separationWeight = params.separationWeight;
    out.obstacleAvoidanceType = static_cast<unsigned char>(params.avoidanceQuality);
    out.avoidanceQueryMultiplier = params.avoidanceRangeMultiplier;
    out.avoidanceGroup = agent.CrowdAvoidanceGroup();
    out.groupsToAvoid = agent.CrowdGroupsToAvoid();
    out.groupsToIgnore = agent.CrowdGroupsToIgnore();
    if (params.simulation == NavCrowdSimulation::Enabled) {
        out.updateFlags = ToDetourFlags(params.updateFlags);
    }

    return nullptr;
}

void WarnRejected(NavCrowdAgentId id, const char* reason) noexcept {
    Log::Warning(LogNavigation, "Crowd agent {Id} is left out of the crowd: {Reason}", id,
                 StringView(reason, strlen(reason)));
}

} // namespace

Result<UniquePtr<NavCrowdManager>> NavCrowdManager::Create(NavigationWorldSubsystem& owner,
                                                           World& world) noexcept {
    auto made = UniquePtr<NavCrowdManager>::TryMake(NavigationAllocator(), owner, world);
    if (!made) {
        return Result<UniquePtr<NavCrowdManager>>::Failure(made.Error());
    }

    NavCrowdManager& manager = *made.Value();
    const NavCrowdSettings& settings = manager.RegisteredSettings();
    if (auto filled = FillValues(settings, manager.current_); !filled) {
        return Result<UniquePtr<NavCrowdManager>>::Failure(filled.Error());
    }

    if (auto filled = FillValues(settings, manager.lastRead_); !filled) {
        return Result<UniquePtr<NavCrowdManager>>::Failure(filled.Error());
    }

    return Result<UniquePtr<NavCrowdManager>>::Success(Move(made.Value()));
}

NavCrowdManager::NavCrowdManager(NavigationWorldSubsystem& owner, World& world) noexcept
    : owner_(owner), world_(world), defaults_(NavigationAllocator()),
      current_(NavigationAllocator()), lastRead_(NavigationAllocator()),
      records_(NavigationAllocator()), pendingRecords_(NavigationAllocator()),
      nextRecords_(NavigationAllocator()), notices_(NavigationAllocator()),
      agentFlags_(NavigationAllocator()) {
}

NavCrowdManager::~NavCrowdManager() {
    DestroyCrowd();
}

Result<void> NavCrowdManager::FillValues(const NavCrowdSettings& settings, Values& out) noexcept {
    out.maxAgents = settings.maxAgents;
    out.maxAgentRadius = settings.maxAgentRadius;
    out.maxAvoidedAgents = settings.maxAvoidedAgents;
    out.maxAvoidedWalls = settings.maxAvoidedWalls;
    out.navmeshCheckInterval = settings.navmeshCheckInterval;
    out.pathOptimizationInterval = settings.pathOptimizationInterval;
    out.separationDirClamp = settings.separationDirClamp;
    out.pathOffsetRadiusMultiplier = settings.pathOffsetRadiusMultiplier;
    out.singleAreaVisibilityOptimization = settings.singleAreaVisibilityOptimization;
    out.pruneStartedOffmeshConnections = settings.pruneStartedOffmeshConnections;
    out.earlyReachTestOptimization = settings.earlyReachTestOptimization;
    out.allowPathReplan = settings.allowPathReplan;
    out.resolveCollisions = settings.resolveCollisions;
    for (uint32 i = 0; i < NavCrowdMaxAvoidanceConfigs; ++i) {
        out.avoidance[i] = settings.AvoidanceConfigAt(i);
    }

    Array<Pattern> patterns(NavigationAllocator());
    if (!patterns.TryReserve(settings.samplingPatterns.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const NavCrowdSamplingPattern& source : settings.samplingPatterns) {
        Pattern pattern;
        pattern.count = static_cast<uint32>(source.angles.Size());
        for (uint32 i = 0; i < pattern.count; ++i) {
            pattern.angles[i] = source.angles[i];
            pattern.radii[i] = source.radii[i];
        }

        (void)patterns.TryPushBack(pattern);
    }

    out.patterns = Move(patterns);
    return Result<void>::Success();
}

const NavCrowdSettings& NavCrowdManager::RegisteredSettings() const noexcept {
    if (config::ConfigContext* context = world_.Settings(); context != nullptr) {
        const auto* settings = static_cast<const NavigationSettings*>(
            context->FindSettings(GeneratedType<NavigationSettings>::Id()));
        if (settings != nullptr) {
            return settings->crowd;
        }
    }

    return defaults_;
}

const NavMesh::State* NavCrowdManager::CurrentState() const noexcept {
    if (owner_.AgentCount() == 0) {
        return nullptr;
    }

    return NavMeshInternal::StateOf(owner_.AgentNavMesh(0));
}

dtCrowd* NavCrowdManager::UsableCrowd() const noexcept {
    if (crowd_ == nullptr) {
        return nullptr;
    }

    const NavMesh::State* state = CurrentState();
    if (state == nullptr || state->mesh == nullptr || state->detourMeshSerial != crowdMeshSerial_) {
        return nullptr;
    }

    return crowd_;
}

NavCrowdManager::Record* NavCrowdManager::Find(NavCrowdAgentId id) noexcept {
    return const_cast<Record*>(static_cast<const NavCrowdManager*>(this)->Find(id));
}

const NavCrowdManager::Record* NavCrowdManager::Find(NavCrowdAgentId id) const noexcept {
    // 기록은 id 오름차순이다(새 id가 늘 가장 크다).
    usize low = 0;
    usize high = records_.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (records_[middle].id < id) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    if (low < records_.Size() && records_[low].id == id) {
        return &records_[low];
    }

    return nullptr;
}

bool NavCrowdManager::IsRegistered(const INavCrowdAgent& agent) const noexcept {
    for (const Record& record : records_) {
        if (record.agent == &agent) {
            return true;
        }
    }

    for (const Record& record : pendingRecords_) {
        if (record.agent == &agent) {
            return true;
        }
    }

    return false;
}

NavCrowdManager::Record* NavCrowdManager::FindInCrowd(NavCrowdAgentId id) noexcept {
    return const_cast<Record*>(static_cast<const NavCrowdManager*>(this)->FindInCrowd(id));
}

const NavCrowdManager::Record* NavCrowdManager::FindInCrowd(NavCrowdAgentId id) const noexcept {
    const Record* record = Find(id);
    if (record == nullptr || record->agent == nullptr || record->index == NavCrowdNoIndex ||
        crowd_ == nullptr) {
        return nullptr;
    }

    return record;
}

Result<void> NavCrowdManager::RunStage(World&, const TickContext& context, void* user) noexcept {
    // pause 중에는 crowd를 진행하지 않는다(단일 스텝 프레임은 paused가 거짓 — 15.4절 ERD121).
    if (!context.paused) {
        static_cast<NavCrowdManager*>(user)->Tick(static_cast<float>(context.deltaSeconds));
    }

    return Result<void>::Success();
}

void NavCrowdManager::Tick(float deltaSeconds) noexcept {
    if (ended_) {
        return;
    }

    ticking_ = true;
    ReadSettings();
    EnsureCrowd();
    DeliverNotices();
    if (dtCrowd* crowd = UsableCrowd(); crowd != nullptr) {
        RunSteps(*crowd, deltaSeconds);
    }

    ticking_ = false;
    FlushPending();
}

void NavCrowdManager::ReadSettings() noexcept {
    const NavCrowdSettings& read = RegisteredSettings();
    // 구조 칸(7.6절 ND41): 바뀌면 지금 값을 바꾸고 다시 만든다.
    bool structural = read.maxAgents != lastRead_.maxAgents ||
                      read.maxAgentRadius != lastRead_.maxAgentRadius ||
                      read.maxAvoidedAgents != lastRead_.maxAvoidedAgents ||
                      read.maxAvoidedWalls != lastRead_.maxAvoidedWalls ||
                      read.samplingPatterns.Size() != lastRead_.patterns.Size();
    for (usize i = 0; !structural && i < read.samplingPatterns.Size(); ++i) {
        const NavCrowdSamplingPattern& source = read.samplingPatterns[i];
        const Pattern& known = lastRead_.patterns[i];
        structural = source.angles.Size() != known.count;
        for (uint32 sample = 0; !structural && sample < known.count; ++sample) {
            structural = source.angles[sample] != known.angles[sample] ||
                         source.radii[sample] != known.radii[sample];
        }
    }

    if (structural) {
        Values copy(NavigationAllocator());
        if (auto filled = FillValues(read, copy); !filled) {
            Log::Warning(LogNavigation,
                         "Crowd settings change is not applied: {Error}; retrying on the next tick",
                         ErrorCodeName(filled.Error()));
            return;
        }

        Array<Pattern> patterns(NavigationAllocator());
        if (auto copied = patterns.TryAppend(copy.patterns.View()); !copied) {
            Log::Warning(LogNavigation,
                         "Crowd settings change is not applied: {Error}; retrying on the next tick",
                         ErrorCodeName(copied.Error()));
            return;
        }

        lastRead_.maxAgents = current_.maxAgents = copy.maxAgents;
        lastRead_.maxAgentRadius = current_.maxAgentRadius = copy.maxAgentRadius;
        lastRead_.maxAvoidedAgents = current_.maxAvoidedAgents = copy.maxAvoidedAgents;
        lastRead_.maxAvoidedWalls = current_.maxAvoidedWalls = copy.maxAvoidedWalls;
        lastRead_.patterns = Move(copy.patterns);
        current_.patterns = Move(patterns);
        recreateRequested_ = true;
    }

    // 나머지 칸: 바뀐 칸만 지금 값에 덮고 crowd에 바로 넣는다(setter 값은 그 칸이 바뀔 때만
    // 덮인다).
    if (read.navmeshCheckInterval != lastRead_.navmeshCheckInterval) {
        lastRead_.navmeshCheckInterval = current_.navmeshCheckInterval = read.navmeshCheckInterval;
        if (crowd_ != nullptr) {
            crowd_->setAgentCheckInterval(current_.navmeshCheckInterval);
        }
    }

    if (read.pathOptimizationInterval != lastRead_.pathOptimizationInterval) {
        lastRead_.pathOptimizationInterval = current_.pathOptimizationInterval =
            read.pathOptimizationInterval;
    }

    if (read.separationDirClamp != lastRead_.separationDirClamp) {
        lastRead_.separationDirClamp = current_.separationDirClamp = read.separationDirClamp;
        if (crowd_ != nullptr) {
            (void)crowd_->setSeparationFilter(current_.separationDirClamp);
        }
    }

    if (read.pathOffsetRadiusMultiplier != lastRead_.pathOffsetRadiusMultiplier) {
        lastRead_.pathOffsetRadiusMultiplier = current_.pathOffsetRadiusMultiplier =
            read.pathOffsetRadiusMultiplier;
        if (crowd_ != nullptr) {
            (void)crowd_->setPathOffsetRadiusMultiplier(current_.pathOffsetRadiusMultiplier);
        }
    }

    if (read.singleAreaVisibilityOptimization != lastRead_.singleAreaVisibilityOptimization) {
        lastRead_.singleAreaVisibilityOptimization = current_.singleAreaVisibilityOptimization =
            read.singleAreaVisibilityOptimization;
        if (crowd_ != nullptr) {
            crowd_->setSingleAreaVisibilityOptimization(current_.singleAreaVisibilityOptimization);
        }
    }

    if (read.pruneStartedOffmeshConnections != lastRead_.pruneStartedOffmeshConnections) {
        lastRead_.pruneStartedOffmeshConnections = current_.pruneStartedOffmeshConnections =
            read.pruneStartedOffmeshConnections;
        if (crowd_ != nullptr) {
            crowd_->setPruneStartedOffmeshConnections(current_.pruneStartedOffmeshConnections);
        }
    }

    if (read.earlyReachTestOptimization != lastRead_.earlyReachTestOptimization) {
        lastRead_.earlyReachTestOptimization = current_.earlyReachTestOptimization =
            read.earlyReachTestOptimization;
        if (crowd_ != nullptr) {
            crowd_->setEarlyReachTestOptimization(current_.earlyReachTestOptimization);
        }
    }

    if (read.allowPathReplan != lastRead_.allowPathReplan) {
        lastRead_.allowPathReplan = current_.allowPathReplan = read.allowPathReplan;
    }

    if (read.resolveCollisions != lastRead_.resolveCollisions) {
        lastRead_.resolveCollisions = current_.resolveCollisions = read.resolveCollisions;
    }

    for (uint32 i = 0; i < NavCrowdMaxAvoidanceConfigs; ++i) {
        const NavCrowdAvoidanceConfig config = read.AvoidanceConfigAt(i);
        if (SameAvoidance(config, lastRead_.avoidance[i])) {
            continue;
        }

        lastRead_.avoidance[i] = current_.avoidance[i] = config;
        // 패턴이 함께 바뀌었으면 다시 만들기가 넣는다(옛 crowd는 새 패턴 번호를 모른다).
        if (crowd_ != nullptr && !recreateRequested_) {
            if (auto applied = ApplyAvoidance(i); !applied) {
                recreateRequested_ = true;
            }
        }
    }
}

bool NavCrowdManager::TryRebind() noexcept {
    if (crowd_ == nullptr || recreateRequested_ || ended_) {
        return false;
    }

    const NavMesh::State* state = CurrentState();
    if (state == nullptr || state->mesh == nullptr || state->detourMeshSerial == crowdMeshSerial_ ||
        state->buildSerial != crowdBuildSerial_) {
        return false;
    }

    if (!crowd_->rebindNavMesh(state->mesh)) {
        Log::Warning(LogNavigation, "Crowd rebind to the grown navmesh tile pool failed; the "
                                    "crowd is recreated on the next tick");
        recreateRequested_ = true;
        return false;
    }

    crowdMeshSerial_ = state->detourMeshSerial;
    Log::Debug(LogNavigation, "Crowd rebound to the grown navmesh tile pool");
    return true;
}

dtCrowd* NavCrowdManager::LiveCrowd() noexcept {
    if (!ticking_ && queryDepth_ == 0) {
        (void)TryRebind();
    }

    return UsableCrowd();
}

void NavCrowdManager::EnsureCrowd() noexcept {
    // 자리 키우기는 다시 만들지 않고 다시 묶는다(통로·대기열 요청 유지 — 7.6절 NV7b2b2).
    (void)TryRebind();
    const NavMesh::State* state = CurrentState();
    const bool hasMesh = state != nullptr && state->mesh != nullptr;
    const bool stale =
        crowd_ != nullptr && (!hasMesh || state->detourMeshSerial != crowdMeshSerial_);
    if (crowd_ != nullptr && !stale && !recreateRequested_) {
        return;
    }

    if (crowd_ == nullptr && !hasMesh) {
        recreateRequested_ = false;
        return;
    }

    for (Record& record : records_) {
        record.wasInCrowd = record.index != NavCrowdNoIndex;
        record.index = NavCrowdNoIndex;
    }

    DestroyCrowd();
    recreateRequested_ = false;
    Result<void> created = hasMesh ? CreateCrowd(*state) : Result<void>::Success();
    if (!hasMesh || !created) {
        if (!created && !creationWarned_) {
            Log::Warning(LogNavigation, "Crowd creation failed: {Error}; retrying on the next tick",
                         ErrorCodeName(created.Error()));
            creationWarned_ = true;
        }

        if (!created) {
            DestroyCrowd();
            recreateRequested_ = true;
        }

        // crowd를 잃은 agent는 이동 요청이 없다(ND39).
        for (const Record& record : records_) {
            if (record.wasInCrowd) {
                QueueNotice(record.id, NoticeKind::Reset);
            }
        }

        return;
    }

    creationWarned_ = false;
    ++creationCount_;
    // 넣기를 모두 끝낸 뒤 id 차례로 알린다(만들기로 들어간 agent는 Reset, 못 들어가면 Rejected).
    for (Record& record : records_) {
        if (record.agent == nullptr) {
            continue;
        }

        QueueNotice(record.id, Insert(record) ? NoticeKind::Reset : NoticeKind::Rejected);
    }
}

Result<void> NavCrowdManager::CreateCrowd(const NavMesh::State& state) noexcept {
    if (const NavTileJobTestHooks* hooks = TileJobHooksForTesting();
        hooks != nullptr && hooks->failCrowdCreation != ErrorCode::None) {
        return Result<void>::Failure(hooks->failCrowdCreation);
    }

    // UE CreateCrowdManager 차례다(7.6절 NV7b2).
    crowd_ = dtAllocCrowd();
    if (crowd_ == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (!crowd_->init(current_.maxAgents, current_.maxAgentRadius, state.mesh)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    crowd_->setAgentCheckInterval(current_.navmeshCheckInterval);
    if (!crowd_->setSeparationFilter(current_.separationDirClamp) ||
        !crowd_->setPathOffsetRadiusMultiplier(current_.pathOffsetRadiusMultiplier)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    crowd_->setSingleAreaVisibilityOptimization(current_.singleAreaVisibilityOptimization);
    crowd_->setPruneStartedOffmeshConnections(current_.pruneStartedOffmeshConnections);
    crowd_->setEarlyReachTestOptimization(current_.earlyReachTestOptimization);
    const int32 patternCount = static_cast<int32>(current_.patterns.Size());
    if (!crowd_->initAvoidance(current_.maxAvoidedAgents, current_.maxAvoidedWalls,
                               patternCount > 1 ? patternCount : 1)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (int32 i = 0; i < patternCount; ++i) {
        const Pattern& pattern = current_.patterns[static_cast<usize>(i)];
        if (!crowd_->setObstacleAvoidancePattern(i, pattern.angles, pattern.radii,
                                                 static_cast<int>(pattern.count))) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // initAvoidance가 회피 설정을 기본으로 되돌리므로 그 뒤에 넣는다(UE UpdateAvoidanceConfig).
    for (uint32 i = 0; i < NavCrowdMaxAvoidanceConfigs; ++i) {
        if (ApplyAvoidance(i)) {
            continue;
        }

        // setter 값이 바뀐 패턴 수 밖의 사용자 패턴을 가리킨다: 설정 값으로 되돌린다.
        Log::Warning(LogNavigation,
                     "Crowd avoidance config {Index} uses sampling pattern {Pattern} that does not "
                     "exist; using the configured value for that index",
                     i, static_cast<uint32>(current_.avoidance[i].customPatternIndex));
        current_.avoidance[i] = lastRead_.avoidance[i];
        if (auto applied = ApplyAvoidance(i); !applied) {
            return applied;
        }
    }

    if (!agentFlags_.TryResize(static_cast<usize>(current_.maxAgents))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint8& flags : agentFlags_) {
        flags = 0;
    }

    // crowd는 filter 포인터를 쥔다(옛 crowd는 지운 뒤라 바꿔도 된다).
    // 새 dtCrowd 칸은 비어 있다(사본은 칸을 고를 때 쓴다).
    defaultCosts_ = state.filter.Costs();
    generationHeuristicScale_ = state.generation.heuristicScale;
    origin_ = state.origin;
    crowdMeshSerial_ = state.detourMeshSerial;
    crowdBuildSerial_ = state.buildSerial;
    return Result<void>::Success();
}

void NavCrowdManager::DestroyCrowd() noexcept {
    if (crowd_ != nullptr) {
        dtFreeCrowd(crowd_);
        crowd_ = nullptr;
    }

    crowdMeshSerial_ = 0;
    crowdBuildSerial_ = 0;
}

Result<void> NavCrowdManager::ApplyAvoidance(uint32 index) noexcept {
    dtObstacleAvoidanceParams params;
    ToDetourAvoidance(current_.avoidance[index], params);
    if (!crowd_->setObstacleAvoidanceParams(static_cast<int>(index), &params)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

bool NavCrowdManager::Insert(Record& record) noexcept {
    NavCrowdAgentParams params;
    dtCrowdAgentParams detour;
    Vec3d location;
    const char* reason = nullptr;
    {
        CrowdQueryScope query(queryDepth_);
        reason = ReadAgentParams(*record.agent, current_.maxAgentRadius, params, detour);
        if (reason == nullptr) {
            location = record.agent->CrowdLocation();
        }
    }

    if (reason != nullptr) {
        WarnRejected(record.id, reason);
        return false;
    }

    if (!location.IsFinite()) {
        WarnRejected(record.id, "location is not finite");
        return false;
    }

    float position[3];
    ToRecastPoint(location, origin_, position);
    // 배율이 맞지 않으면 칸을 비우기 전에 거부한다(dtCrowd가 거부하면 빈 칸이 남는다).
    const float scale = defaultCosts_.HeuristicScale(generationHeuristicScale_);
    if (!math::IsFinite(scale) || scale <= 0.0f) {
        WarnRejected(record.id, "navmesh heuristic scale is not finite and positive");
        return false;
    }

    const NavDetourFilter* filter = TakeFilterSlot(*crowd_, -1, defaultCosts_, record.id);
    if (filter == nullptr) {
        return false;
    }

    const int index = crowd_->addAgent(position, &detour, filter, scale);
    if (index < 0) {
        Log::Warning(LogNavigation,
                     "Crowd agent {Id} is left out of the crowd: no free crowd slot (maxAgents "
                     "{Max})",
                     record.id, current_.maxAgents);
        return false;
    }

    if (!SlotMatches(*crowd_, index, filter, record.id)) {
        crowd_->removeAgent(index);
        return false;
    }

    record.index = index;
    record.simulated =
        params.collisionQueryRange > 0.0f && params.simulation == NavCrowdSimulation::Enabled;
    record.enabledNow = params.simulation == NavCrowdSimulation::Enabled;
    record.wantsPathOptimization = (detour.updateFlags & DT_CROWD_OPTIMIZE_VIS) != 0;
    record.invalidInputWarned = false;
    record.invalidGoalWarned = false;
    return true;
}

void NavCrowdManager::QueueNotice(NavCrowdAgentId id, NoticeKind kind) noexcept {
    usize position = notices_.Size();
    while (position > 0 && notices_[position - 1].id > id) {
        --position;
    }

    if (position > 0 && notices_[position - 1].id == id) {
        notices_[position - 1].kind = kind;
        return;
    }

    Notice notice;
    notice.id = id;
    notice.kind = kind;
    if (!notices_.TryInsert(notice, position)) {
        Log::Warning(LogNavigation, "Crowd notice for agent {Id} is dropped: out of memory", id);
    }
}

bool NavCrowdManager::RejectInQuery(const char* operation) const noexcept {
    if (queryDepth_ == 0) {
        return false;
    }

    Log::Error(LogNavigation,
               "Crowd {Operation} rejected: called from a crowd agent query (CrowdLocation, "
               "CrowdParams and the other Crowd queries must not change the crowd)",
               StringView(operation, strlen(operation)));
    return true;
}

void NavCrowdManager::DeliverNotices() noexcept {
    // 보내는 동안 콜백이 알림을 더할 수 없다(등록은 Tick 끝에 반영 — 그 거부는 다음 Tick).
    Array<Notice> notices = Move(notices_);
    notices_ = Array<Notice>(NavigationAllocator());
    for (const Notice& notice : notices) {
        Record* record = Find(notice.id);
        if (record == nullptr || record->agent == nullptr) {
            continue;
        }

        if (notice.kind == NoticeKind::Reset) {
            record->agent->OnCrowdReset();
        } else if (record->index == NavCrowdNoIndex) {
            // 뒤에 다시 만들어 들어갔으면 낡은 거부다(그때는 Reset이 같은 id 자리를 바꾼다).
            record->agent->OnCrowdRejected();
        }
    }
}

void NavCrowdManager::RunSteps(dtCrowd& crowd, float deltaSeconds) noexcept {
    // UE UCrowdManager::Tick 차례다(7.1절).
    if (crowd.cacheActiveAgents() == 0) {
        return;
    }

    for (Record& record : records_) {
        if (record.agent != nullptr && record.index != NavCrowdNoIndex) {
            PrepareAgentStep(crowd, record, deltaSeconds);
        }
    }

    crowd.updateStepCorridor(deltaSeconds, nullptr);
    if (current_.allowPathReplan) {
        crowd.updateStepPaths(deltaSeconds, nullptr);
    }

    crowd.updateStepProximityData(deltaSeconds, nullptr);
    crowd.updateStepNextMovePoint(deltaSeconds, nullptr);
    PostMovePointUpdate(crowd);
    // 콜백의 게임 코드가 navmesh를 바꿨으면 남은 단계를 멈춘다(옛 Detour navmesh를 읽지 않는다).
    if (UsableCrowd() == nullptr) {
        Log::Debug(LogNavigation,
                   "Crowd tick stopped: the navmesh changed during a crowd callback");
        return;
    }

    crowd.updateStepSteering(deltaSeconds, nullptr);
    crowd.updateStepAvoidance(deltaSeconds, nullptr);
    if (current_.resolveCollisions) {
        crowd.updateStepMove(deltaSeconds, nullptr);
    }

    UpdateAgentPaths(crowd);
    if (UsableCrowd() == nullptr) {
        Log::Debug(LogNavigation,
                   "Crowd tick stopped: the navmesh changed during a crowd callback");
        return;
    }

    crowd.updateStepOffMeshVelocity(deltaSeconds, nullptr);
    for (Record& record : records_) {
        if (record.agent != nullptr && record.index != NavCrowdNoIndex && record.simulated &&
            record.enabledNow) {
            ApplyVelocity(crowd, record);
        }
    }
}

void NavCrowdManager::PrepareAgentStep(dtCrowd& crowd, Record& record,
                                       float deltaSeconds) noexcept {
    dtCrowdAgent* agent = crowd.getEditableAgent(record.index);
    float maxSpeed = 0.0f;
    Vec3d location;
    Vec3d velocity;
    {
        CrowdQueryScope query(queryDepth_);
        maxSpeed = record.agent->CrowdMaxSpeed();
        location = record.agent->CrowdLocation();
        velocity = record.agent->CrowdVelocity();
    }

    if (!IsFiniteNonNegative(maxSpeed) || !location.IsFinite() || !velocity.IsFinite()) {
        // 비유한 값은 격자·회피를 망치므로 넣지 않는다(Detour 값은 그대로).
        if (!record.invalidInputWarned) {
            Log::Warning(LogNavigation,
                         "Crowd agent {Id} has a non-finite location or velocity or an invalid "
                         "maximum speed; its crowd state is not updated",
                         record.id);
            record.invalidInputWarned = true;
        }
    } else {
        record.invalidInputWarned = false;
        agent->params.maxSpeed = maxSpeed;
        ToRecastPoint(location, origin_, agent->npos);
        ToRecastVector(velocity, agent->vel);
    }

    if (record.wantsPathOptimization) {
        record.pathOptimizationRemaining -= deltaSeconds;
        if (record.pathOptimizationRemaining > 0.0f) {
            agent->params.updateFlags =
                static_cast<unsigned short>(agent->params.updateFlags & ~DT_CROWD_OPTIMIZE_VIS);
        } else {
            agent->params.updateFlags =
                static_cast<unsigned short>(agent->params.updateFlags | DT_CROWD_OPTIMIZE_VIS);
            record.pathOptimizationRemaining = current_.pathOptimizationInterval;
        }
    }
}

void NavCrowdManager::PostMovePointUpdate(dtCrowd& crowd) noexcept {
    // 경로 끝이 움직이는 목표면 Detour 목표를 옮긴다(UE PostMovePointUpdate — crowd 안 agent마다).
    for (Record& record : records_) {
        if (record.agent == nullptr || record.index == NavCrowdNoIndex) {
            continue;
        }

        Vec3d goal;
        bool tracking = false;
        {
            CrowdQueryScope query(queryDepth_);
            tracking = record.agent->CrowdTrackMovingGoal(goal);
        }

        if (!tracking) {
            continue;
        }

        if (!goal.IsFinite()) {
            if (!record.invalidGoalWarned) {
                Log::Warning(LogNavigation,
                             "Crowd agent {Id} tracks a non-finite moving goal; the goal is "
                             "ignored",
                             record.id);
                record.invalidGoalWarned = true;
            }

            continue;
        }

        record.invalidGoalWarned = false;
        record.agent->OnCrowdMovingGoalUpdated(goal);
        dtCrowdAgent* agent = crowd.getEditableAgent(record.index);
        ToRecastPoint(goal, origin_, agent->targetPos);
        uint8& flags = agentFlags_[static_cast<usize>(record.index)];
        flags = static_cast<uint8>(flags | NavCrowdUpdateDestinationFlag);
    }

    dtCrowdAgent** active = crowd.getActiveAgents();
    for (int i = 0; i < crowd.getNumActiveAgents(); ++i) {
        dtCrowdAgent* agent = active[i];
        if (agent->state == DT_CROWDAGENT_STATE_WALKING && agent->ncorners == 1 &&
            agent->corridor.getPathCount() < NavCrowdMovingGoalMaxCorridor &&
            (agent->cornerFlags[0] & DT_STRAIGHTPATH_OFFMESH_CONNECTION) == 0) {
            const int index = crowd.getAgentIndex(agent);
            if ((agentFlags_[static_cast<usize>(index)] & NavCrowdUpdateDestinationFlag) != 0) {
                dtVcopy(agent->cornerVerts, agent->targetPos);
            }
        }
    }

    for (uint8& flags : agentFlags_) {
        flags = static_cast<uint8>(flags & ~NavCrowdUpdateDestinationFlag);
    }
}

void NavCrowdManager::UpdateAgentPaths(dtCrowd& crowd) noexcept {
    // 시뮬레이션 agent마다 막 시작한 smart link를 알리고(UE 차례 — 6.11절 ND50) 현재 다각형 바뀜을
    // 알린다(UE UpdateAgentPaths).
    const dtCrowdAgentAnimation* anims = crowd.getAgentAnims();
    const NavMesh& navMesh = owner_.AgentNavMesh(0);
    for (Record& record : records_) {
        if (record.agent == nullptr || record.index == NavCrowdNoIndex || !record.simulated) {
            continue;
        }

        const dtCrowdAgent* agent = crowd.getAgent(record.index);
        const dtCrowdAgentAnimation& anim = anims[record.index];
        if (anim.active && anim.t == 0.0f) {
            const NavLinkId linkId = navMesh.CustomLinkIdOf(anim.polyRef);
            const ObjectHandle link = linkId.IsValid() ? owner_.CustomLink(linkId) : ObjectHandle();
            if (!link.IsNull()) {
                (void)crowd.setAgentWaiting(record.index);
                (void)crowd.resetAgentVelocity(record.index);
                const bool handled = record.agent->OnCrowdCustomLinkStarted(
                    link, FromRecastPoint(anim.endPos, origin_));
                // 알림 안에서 해제했으면 더 부르지 않는다.
                if (record.agent == nullptr) {
                    continue;
                }

                // 맡지 않았으면 기다리지 않고 link를 지난다.
                if (!handled) {
                    (void)crowd.setAgentBackOnLink(record.index);
                }
            }
        }

        const NavPolyRef poly = anim.active ? anim.polyRef : agent->corridor.getFirstPoly();
        if (poly != record.previousPoly) {
            const NavPolyRef previous = record.previousPoly;
            record.previousPoly = poly;
            record.agent->OnCrowdPolyChanged(poly, previous, agent->corridor.getPathCount());
        }
    }
}

void NavCrowdManager::ApplyVelocity(dtCrowd& crowd, Record& record) noexcept {
    // UE ApplyVelocity(7.6절 NV7b2).
    const dtCrowdAgent* agent = crowd.getAgent(record.index);
    const dtCrowdAgentAnimation& anim = crowd.getAgentAnims()[record.index];
    const float* corner = anim.active       ? anim.endPos
                          : agent->ncorners ? &agent->cornerVerts[0]
                                            : &agent->npos[0];
    const bool nearEnd =
        agent->ncorners == 1 && (agent->cornerFlags[0] & DT_STRAIGHTPATH_OFFMESH_CONNECTION) == 0;
    record.agent->ApplyCrowdVelocity(FromRecastVector(agent->nvel),
                                     FromRecastPoint(corner, origin_), anim.active, nearEnd);
    // 콜백 안에서 해제했으면 더 부르지 않는다.
    if (current_.resolveCollisions && record.agent != nullptr) {
        record.agent->ApplyCrowdPosition(FromRecastPoint(agent->npos, origin_));
    }
}

void NavCrowdManager::FlushPending() noexcept {
    for (usize i = records_.Size(); i > 0; --i) {
        if (records_[i - 1].agent == nullptr) {
            RemoveRecordAt(i - 1);
        }
    }

    if (pendingRecords_.IsEmpty()) {
        return;
    }

    Array<Record> pending = Move(pendingRecords_);
    pendingRecords_ = Array<Record>(NavigationAllocator());
    // 등록할 때 모두 담을 자리를 잡아 두었다.
    nextRecords_.Clear();
    if (nextRecords_.TryAppend(records_.View())) {
        Array<Record> previous = Move(records_);
        records_ = Move(nextRecords_);
        nextRecords_ = Move(previous);
        nextRecords_.Clear();
    }

    // Tick 콜백 안 자리 키우기 뒤 같은 Tick 등록도 여기서 다시 묶어 넣는다(다음 Tick EnsureCrowd는
    // 다시 묶은 crowd를 낡지 않았다고 보고 넣지 않는다 — 7.6절 NV7b2b2a).
    dtCrowd* crowd = ended_ ? nullptr : LiveCrowd();
    for (const Record& source : pending) {
        if (!records_.TryPushBack(source)) {
            Log::Warning(LogNavigation, "Crowd agent {Id} registration is dropped: out of memory",
                         source.id);
            continue;
        }

        if (crowd != nullptr && !Insert(records_.Last())) {
            QueueNotice(source.id, NoticeKind::Rejected);
        }
    }
}

void NavCrowdManager::RemoveRecordAt(usize position) noexcept {
    const Record& record = records_[position];
    if (record.index != NavCrowdNoIndex && crowd_ != nullptr) {
        crowd_->removeAgent(record.index);
    }

    (void)records_.TryRemoveAt(position);
}

void NavCrowdManager::EndPlay() noexcept {
    const usize count = records_.Size() + pendingRecords_.Size();
    ended_ = true;
    DestroyCrowd();
    records_.Clear();
    pendingRecords_.Clear();
    notices_.Clear();
    Log::Debug(LogNavigation, "Crowd cleared {Count} agents at EndPlay", count);
}

NavCrowdAgentId NavCrowdManager::RegisterAgent(INavCrowdAgent& agent) noexcept {
    if (RejectInQuery("registration")) {
        return InvalidNavCrowdAgentId;
    }

    if (IsRegistered(agent)) {
        Log::Warning(LogNavigation, "Crowd agent registration rejected: the agent is already "
                                    "registered");
        return InvalidNavCrowdAgentId;
    }

    Record record;
    record.id = nextId_++;
    record.agent = &agent;
    // Tick 안이면 Tick 끝에 넣는다(그 Tick의 단계 목록을 바꾸지 않는다 — ND45).
    // Tick 끝 반영이 실패하지 않게 모두 담을 자리도 미리 잡는다.
    Array<Record>& target = ticking_ ? pendingRecords_ : records_;
    if (!target.TryPushBack(record)) {
        Log::Warning(LogNavigation, "Crowd agent registration failed: out of memory");
        return InvalidNavCrowdAgentId;
    }

    if (ticking_ && !nextRecords_.TryEnsureCapacity(records_.Size() + pendingRecords_.Size())) {
        (void)pendingRecords_.TryPopBack();
        Log::Warning(LogNavigation, "Crowd agent registration failed: out of memory");
        return InvalidNavCrowdAgentId;
    }

    if (!ticking_ && !ended_) {
        if (LiveCrowd() != nullptr && !Insert(records_.Last())) {
            QueueNotice(record.id, NoticeKind::Rejected);
        }
    }

    return record.id;
}

bool NavCrowdManager::UnregisterAgent(NavCrowdAgentId id) noexcept {
    if (RejectInQuery("unregistration")) {
        return false;
    }

    if (id == InvalidNavCrowdAgentId) {
        return false;
    }

    for (usize i = 0; i < pendingRecords_.Size(); ++i) {
        if (pendingRecords_[i].id == id) {
            (void)pendingRecords_.TryRemoveAt(i);
            return true;
        }
    }

    Record* record = Find(id);
    if (record == nullptr || record->agent == nullptr) {
        return false;
    }

    // 접점은 바로 끊는다(수명 계약 — 돌아온 뒤 객체를 풀어도 된다). Tick 안이면 Detour 빼기와
    // 기록 지우기는 Tick 끝이다.
    record->agent = nullptr;
    if (!ticking_) {
        RemoveRecordAt(static_cast<usize>(record - records_.Data()));
    }

    return true;
}

bool NavCrowdManager::UpdateAgentParams(NavCrowdAgentId id) noexcept {
    if (RejectInQuery("parameter update")) {
        return false;
    }

    Record* record = FindInCrowd(id);
    dtCrowd* crowd = LiveCrowd();
    if (record == nullptr || crowd == nullptr) {
        return false;
    }

    NavCrowdAgentParams params;
    dtCrowdAgentParams detour;
    const char* reason = nullptr;
    {
        CrowdQueryScope query(queryDepth_);
        reason = ReadAgentParams(*record->agent, current_.maxAgentRadius, params, detour);
    }

    if (reason != nullptr) {
        Log::Warning(LogNavigation, "Crowd agent {Id} parameter update rejected: {Reason}", id,
                     StringView(reason, strlen(reason)));
        return false;
    }

    if (!crowd->updateAgentParameters(record->index, &detour)) {
        return false;
    }

    // 시뮬레이션 여부는 넣을 때 값이다(UE). 속도 받기는 지금 Enabled로 거른다.
    record->wantsPathOptimization = (detour.updateFlags & DT_CROWD_OPTIMIZE_VIS) != 0;
    record->enabledNow = params.simulation == NavCrowdSimulation::Enabled;
    return true;
}

bool NavCrowdManager::UpdateAgentState(NavCrowdAgentId id) noexcept {
    if (RejectInQuery("state update")) {
        return false;
    }

    Record* record = FindInCrowd(id);
    dtCrowd* crowd = LiveCrowd();
    if (record == nullptr || crowd == nullptr) {
        return false;
    }

    return crowd->updateAgentState(record->index, false);
}

NavCrowdManager::Record* NavCrowdManager::RequestTarget(NavCrowdAgentId id, const char* operation,
                                                        dtCrowd*& crowd) noexcept {
    if (RejectInQuery(operation)) {
        return nullptr;
    }

    Record* record = FindInCrowd(id);
    crowd = LiveCrowd();
    if (record == nullptr || crowd == nullptr || !record->simulated) {
        return nullptr;
    }

    return record;
}

bool NavCrowdManager::ResolveCosts(const NavQueryFilter* filter, NavFilterCosts& out) noexcept {
    NavMesh::State* state = NavMeshInternal::MutableStateOf(owner_.AgentNavMesh(0));
    if (filter == nullptr) {
        out = state->filter.Costs();
        return true;
    }

    switch (ApplyQueryFilter(state->filter.Costs(), state->areas, *filter, out)) {
    case NavFilterResolution::Default:
        out = state->filter.Costs();
        return true;
    case NavFilterResolution::Applied:
        return true;
    case NavFilterResolution::Invalid:
        break;
    }

    if (platform::AtomicExchange(&state->filterWarningLogged, 1u) == 0u) {
        Log::Warning(LogNavigation,
                     "Navmesh crowd move request filter rejected: unknown area name or non-finite "
                     "cost override (logged once per navmesh)");
    }

    return false;
}

const NavDetourFilter* NavCrowdManager::TakeFilterSlot(dtCrowd& crowd, int agentIndex,
                                                       const NavFilterCosts& costs,
                                                       NavCrowdAgentId id) noexcept {
    // 활성 agent가 쓰는 칸이다(옮길 agent는 따로 — 그 칸도 같은 비용이면 다시 쓴다).
    bool usedByOthers[NavCrowdFilterSlotCount] = {};
    bool usedBySelf[NavCrowdFilterSlotCount] = {};
    for (int i = 0; i < crowd.getAgentCount(); ++i) {
        const dtCrowdAgent* agent = crowd.getAgent(i);
        if (!agent->active) {
            continue;
        }

        bool* used = i == agentIndex ? usedBySelf : usedByOthers;
        used[agent->params.queryFilterType] = true;
    }

    for (int i = 0; i < NavCrowdFilterSlotCount; ++i) {
        if ((usedByOthers[i] || usedBySelf[i]) && crowd.getFilter(i) == &filterSlots_[i] &&
            filterSlots_[i].Costs() == costs) {
            return &filterSlots_[i];
        }
    }

    // dtCrowd updateAgentFilter의 빈 칸 고르기와 같은 차례다(다른 활성 agent가 쓰지 않는 첫 칸).
    for (int i = 0; i < NavCrowdFilterSlotCount; ++i) {
        if (!usedByOthers[i]) {
            crowd.releaseFilter(i);
            filterSlots_[i].Assign(costs);
            return &filterSlots_[i];
        }
    }

    Log::Warning(
        LogNavigation,
        "Crowd agent {Id} request rejected: no free crowd filter slot (every one of the {Count} "
        "slots holds other costs)",
        id, NavCrowdFilterSlotCount);
    return nullptr;
}

bool NavCrowdManager::SlotMatches(dtCrowd& crowd, int agentIndex, const NavDetourFilter* slot,
                                  NavCrowdAgentId id) noexcept {
    const int expected = static_cast<int>(slot - filterSlots_);
    const int actual = crowd.getAgent(agentIndex)->params.queryFilterType;
    if (actual == expected) {
        return true;
    }

    Log::Error(LogNavigation,
               "Crowd agent {Id} filter slot mismatch: the manager chose slot {Expected} but "
               "Detour chose slot {Actual}; the crowd is recreated on the next tick",
               id, expected, actual);
    // 사본 표와 dtCrowd 칸이 어긋났다(불변식 깨짐) — 다음 Tick에 깨끗이 다시 만든다.
    recreateRequested_ = true;
    return false;
}

bool NavCrowdManager::ApplyAgentFilter(dtCrowd& crowd, const Record& record,
                                       const NavQueryFilter* filter) noexcept {
    NavFilterCosts costs;
    if (!ResolveCosts(filter, costs)) {
        return false;
    }

    // 배율이 맞지 않으면 칸을 비우기 전에 거부한다(dtCrowd가 거부하면 자기 칸이 빈 채 남는다).
    const float scale = costs.HeuristicScale(generationHeuristicScale_);
    if (!math::IsFinite(scale) || scale <= 0.0f) {
        Log::Warning(LogNavigation,
                     "Crowd agent {Id} request rejected: the filter heuristic scale is not finite "
                     "and positive",
                     record.id);
        return false;
    }

    const NavDetourFilter* slot = TakeFilterSlot(crowd, record.index, costs, record.id);
    return slot != nullptr && crowd.updateAgentFilter(record.index, slot, scale) &&
           SlotMatches(crowd, record.index, slot, record.id);
}

bool NavCrowdManager::SetAgentMovePath(NavCrowdAgentId id, const NavPath& path, int32 sectionStart,
                                       int32 sectionEnd, const Vec3d& sectionEndLocation,
                                       const NavQueryFilter* filter) noexcept {
    // UE SetAgentMovePath(7.6절 NV7b2b1).
    dtCrowd* crowd = nullptr;
    Record* record = RequestTarget(id, "move path request", crowd);
    const usize corridorCount = path.corridor.Size();
    if (record == nullptr || path.agentIndex != AgentIndex() ||
        path.navMeshBuildSerial != BuildSerial() || path.points.Size() < 2 || sectionStart < 0 ||
        sectionStart > sectionEnd || static_cast<usize>(sectionEnd) >= corridorCount ||
        !sectionEndLocation.IsFinite()) {
        return false;
    }

    Vec3d target = sectionEndLocation;
    if (static_cast<usize>(sectionEnd) + 1 < corridorCount) {
        Result<Vec3d> center =
            owner_.AgentNavMesh(0).PolyCenter(path.corridor[static_cast<usize>(sectionEnd)]);
        if (!center) {
            return false;
        }

        target = center.Value();
    }

    // Detour 통로 배열로 옮긴다(UE PathRefs — NavPolyRef와 dtPolyRef는 크기만 같다).
    const int count = sectionEnd - sectionStart + 1;
    Array<dtPolyRef> refs(NavigationAllocator());
    if (!refs.TryResize(static_cast<usize>(count))) {
        Log::Warning(LogNavigation, "Crowd agent {Id} move path request failed: out of memory", id);
        return false;
    }

    for (int i = 0; i < count; ++i) {
        refs[static_cast<usize>(i)] = path.corridor[static_cast<usize>(sectionStart + i)];
    }

    if (!ApplyAgentFilter(*crowd, *record, filter)) {
        return false;
    }

    (void)crowd->updateAgentState(record->index, false);
    float position[3];
    ToRecastPoint(target, origin_, position);
    return crowd->requestMoveTarget(record->index, refs.Last(), position) &&
           crowd->setAgentCorridor(record->index, refs.Data(), count);
}

bool NavCrowdManager::SetAgentMoveTarget(NavCrowdAgentId id, const Vec3d& target,
                                         const NavQueryFilter* filter) noexcept {
    // UE SetAgentMoveTarget(7.6절 NV7b2b1 — Detour 목표 위치는 투영 전 target).
    dtCrowd* crowd = nullptr;
    Record* record = RequestTarget(id, "move target request", crowd);
    if (record == nullptr || !target.IsFinite()) {
        return false;
    }

    // UE 차례: 투영 결과와 상관없이 filter·상태를 바꾸고, 투영이 실패하면 목표 요청만 거짓이다.
    Result<NavLocation> projected = owner_.AgentNavMesh(0).ProjectPoint(target, {}, filter);
    if (!ApplyAgentFilter(*crowd, *record, filter)) {
        return false;
    }

    (void)crowd->updateAgentState(record->index, false);
    if (!projected) {
        return false;
    }

    float position[3];
    ToRecastPoint(target, origin_, position);
    return crowd->requestMoveTarget(record->index, projected.Value().polyRef, position);
}

bool NavCrowdManager::SetAgentMoveDirection(NavCrowdAgentId id, const Vec3d& direction) noexcept {
    // UE SetAgentMoveDirection(정규화하지 않는다).
    dtCrowd* crowd = nullptr;
    Record* record = RequestTarget(id, "move direction request", crowd);
    if (record == nullptr || !direction.IsFinite()) {
        return false;
    }

    float maxSpeed = 0.0f;
    {
        CrowdQueryScope query(queryDepth_);
        maxSpeed = record->agent->CrowdMaxSpeed();
    }

    // 조회 안에서 해제할 수 없다(조회 계약) — 기록은 그대로다.
    if (!IsFiniteNonNegative(maxSpeed)) {
        Log::Warning(LogNavigation,
                     "Crowd agent {Id} move direction request rejected: the maximum speed is "
                     "not finite and non-negative",
                     id);
        return false;
    }

    (void)crowd->updateAgentState(record->index, false);
    float velocity[3];
    ToRecastVector(direction * static_cast<double>(maxSpeed), velocity);
    return crowd->requestMoveVelocity(record->index, velocity);
}

bool NavCrowdManager::ClearAgentMoveTarget(NavCrowdAgentId id) noexcept {
    dtCrowd* crowd = nullptr;
    Record* record = RequestTarget(id, "move target clear", crowd);
    if (record == nullptr) {
        return false;
    }

    (void)crowd->resetMoveTarget(record->index);
    (void)crowd->resetAgentVelocity(record->index);
    return true;
}

bool NavCrowdManager::PauseAgent(NavCrowdAgentId id) noexcept {
    dtCrowd* crowd = nullptr;
    Record* record = RequestTarget(id, "pause", crowd);
    if (record == nullptr) {
        return false;
    }

    (void)crowd->setAgentWaiting(record->index);
    (void)crowd->resetAgentVelocity(record->index);
    return true;
}

bool NavCrowdManager::ResumeAgent(NavCrowdAgentId id, bool replan) noexcept {
    dtCrowd* crowd = nullptr;
    Record* record = RequestTarget(id, "resume", crowd);
    if (record == nullptr) {
        return false;
    }

    return crowd->updateAgentState(record->index, replan);
}

bool NavCrowdManager::OnAgentFinishedCustomLink(NavCrowdAgentId id) noexcept {
    // UE OnAgentFinishedCustomLink: 대기 중 link 이동을 OFFMESH로 되돌린다.
    dtCrowd* crowd = nullptr;
    Record* record = RequestTarget(id, "finish a custom link", crowd);
    if (record == nullptr) {
        return false;
    }

    return crowd->setAgentBackOnLink(record->index);
}

bool NavCrowdManager::IsAgentValid(NavCrowdAgentId id) const noexcept {
    return FindInCrowd(id) != nullptr;
}

int32 NavCrowdManager::NearbyAgentCount(NavCrowdAgentId id) const noexcept {
    const Record* record = FindInCrowd(id);
    if (record == nullptr || !record->simulated) {
        return 0;
    }

    return crowd_->getAgent(record->index)->nneis;
}

int32 NavCrowdManager::NearbyAgentLocations(NavCrowdAgentId id, Array<Vec3d>& out) const noexcept {
    const Record* record = FindInCrowd(id);
    if (record == nullptr || !record->simulated) {
        return 0;
    }

    const dtCrowdAgent* agent = crowd_->getAgent(record->index);
    int32 added = 0;
    for (int i = 0; i < agent->nneis; ++i) {
        const dtCrowdAgent* neighbour = crowd_->getAgent(agent->neis[i].idx);
        if (neighbour == nullptr || !out.TryPushBack(FromRecastPoint(neighbour->npos, origin_))) {
            continue;
        }

        ++added;
    }

    return added;
}

uint32 NavCrowdManager::AgentCount() const noexcept {
    uint32 count = 0;
    for (const Record& record : records_) {
        if (record.agent != nullptr) {
            ++count;
        }
    }

    return count;
}

uint32 NavCrowdManager::AgentIndex() const noexcept {
    return 0;
}

bool NavCrowdManager::IsRebuildPending() const noexcept {
    // EnsureCrowd가 다음 Tick에 다시 만드는 조건이다(7.3절 개정 92).
    if (recreateRequested_) {
        return true;
    }

    const NavMesh::State* state = CurrentState();
    const bool hasMesh = state != nullptr && state->mesh != nullptr;
    if (crowd_ == nullptr) {
        return hasMesh;
    }

    return !hasMesh || state->detourMeshSerial != crowdMeshSerial_;
}

uint64 NavCrowdManager::BuildSerial() const noexcept {
    if (owner_.AgentCount() == 0) {
        return 0;
    }

    return owner_.AgentNavMesh(0).BuildSerial();
}

bool NavCrowdManager::AvoidanceConfig(uint32 index, NavCrowdAvoidanceConfig& out) const noexcept {
    if (index >= NavCrowdMaxAvoidanceConfigs) {
        return false;
    }

    out = current_.avoidance[index];
    return true;
}

bool NavCrowdManager::SetAvoidanceConfig(uint32 index,
                                         const NavCrowdAvoidanceConfig& config) noexcept {
    if (index >= NavCrowdMaxAvoidanceConfigs ||
        !NavCrowdSettings::IsValidAvoidanceConfig(config, current_.patterns.Size())) {
        return false;
    }

    const NavCrowdAvoidanceConfig previous = current_.avoidance[index];
    current_.avoidance[index] = config;
    if (crowd_ != nullptr && !ApplyAvoidance(index).IsOk()) {
        current_.avoidance[index] = previous;
        return false;
    }

    return true;
}

void NavCrowdManager::SetOffmeshConnectionPruning(bool prune) noexcept {
    current_.pruneStartedOffmeshConnections = prune;
    if (crowd_ != nullptr) {
        crowd_->setPruneStartedOffmeshConnections(prune);
    }
}

void NavCrowdManager::SetSingleAreaVisibilityOptimization(bool enable) noexcept {
    current_.singleAreaVisibilityOptimization = enable;
    if (crowd_ != nullptr) {
        crowd_->setSingleAreaVisibilityOptimization(enable);
    }
}

} // namespace rocks::navigation
