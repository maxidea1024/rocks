// 맵별 내비게이션 설정이다(Docs/Design/Navigation 12장 NV12a — UE UNavigationSystemConfig): 켤
// agent와 갱신 방식을 고르고, navigation을 갖지 않는 World를 다룬다.
#include <Navigation/NavigationWorldSubsystem.h>

#include "NavCrowdManager.h"
#include "NavDynamicState.h"
#include "NavLevelDataAccess.h"
#include "NavLevelDataState.h"
#include "NavMeshState.h"
#include "NavNames.h"
#include "NavRebuildPolicy.h"
#include "NavigationLog.h"

#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Navigation/NavigationAllocator.h>
#include <Navigation/NavigationSettings.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <string.h>

namespace rocks {

using navigation::BuildsOnBeginPlay;

namespace {

constexpr const char* OffByMap = "the map settings turn navigation off";
constexpr const char* OffByAgents =
    "no agent named by the map settings is a supported agent of the project";
constexpr const char* OffByProject =
    "this is a network client and the project does not allow client side navigation "
    "(Navigation.allowClientSideNavigation)";
constexpr const char* OffByMapOnClient =
    "this is a network client and the map settings do not create navigation on clients";

// agents의 자리마다 하나씩 켠 마스크다.
uint32 EveryAgent(usize count) noexcept {
    return count >= NavMaxSupportedAgents ? AllNavAgents : (uint32{1} << count) - 1u;
}

bool SameMapSettings(const WorldNavigationSettings& a, const WorldNavigationSettings& b) noexcept {
    if (a.enabled != b.enabled || a.strictlyStatic != b.strictlyStatic ||
        a.createOnClient != b.createOnClient || !(a.defaultAgent == b.defaultAgent) ||
        a.supportedAgents.Size() != b.supportedAgents.Size()) {
        return false;
    }

    for (usize i = 0; i < a.supportedAgents.Size(); ++i) {
        if (!(a.supportedAgents[i] == b.supportedAgents[i])) {
            return false;
        }
    }

    return true;
}

// 할당에 실패하면 거짓이다(to는 쓸 수 없는 값이다).
bool CopyMapSettings(const WorldNavigationSettings& from, WorldNavigationSettings& to) noexcept {
    to.enabled = from.enabled;
    to.defaultAgent = from.defaultAgent;
    to.strictlyStatic = from.strictlyStatic;
    to.createOnClient = from.createOnClient;
    to.supportedAgents.Clear();
    return to.supportedAgents.TryAppend(from.supportedAgents.View()).IsOk();
}

// world의 유효 맵 설정으로 use(const WorldNavigationSettings&)를 부른다. 유효 WorldSettings가
// 없으면 기본값이다.
template <class Use>
void WithMapSettings(World& world, Use&& use) noexcept {
    auto read = world.WithWorldSettings<WorldSettings>(
        [&](const WorldSettings& settings) noexcept { use(settings.navigation); });
    if (!read) {
        use(WorldNavigationSettings(NavigationAllocator()));
    }
}

// 이름의 agent 번호다. 없으면 agents.Size()다.
usize FindAgentNamed(Span<const NavAgentConfig> agents, const Name& name) noexcept {
    usize index = 0;
    while (index < agents.Size() && !(agents[index].name == name)) {
        ++index;
    }

    return index;
}

void WarnMapAgent(NamePool* names, const Name& name, const char* problem) noexcept {
    const StringView detail(problem, strlen(problem));
    Result<void> named = navigation::WithAgentName(names, name, [&](StringView text) noexcept {
        Log::Warning(navigation::LogNavigation,
                     "Map navigation settings: agent '{Agent}' {Problem}", text, detail);
    });
    if (!named) {
        Log::Warning(navigation::LogNavigation,
                     "Map navigation settings: an agent whose name could not be read {Problem}",
                     detail);
    }
}

} // namespace

Result<void> NavigationWorldSubsystem::AdoptAgentNames(World& world) noexcept {
    NamePool* const worldNames = world.Objects().Names();
    const config::ConfigContext* const context = world.Settings();
    NamePool* const settingsNames = context != nullptr ? context->Names() : nullptr;
    if (worldNames == nullptr || settingsNames == nullptr) {
        agentNames_ = worldNames != nullptr ? worldNames : settingsNames;
        return Result<void>::Success();
    }

    agentNames_ = worldNames;
    for (usize i = 0; i < agents_.Size(); ++i) {
        Result<Name> name = navigation::ReinternName(*settingsNames, *worldNames, agents_[i].name);
        if (!name && name.Error() == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(name.Error());
        }

        if (!name) {
            Log::Warning(navigation::LogNavigation,
                         "The name of supported agent {Index} could not be read ({Error}); the "
                         "agent can be picked by size only",
                         i, ErrorCodeName(name.Error()));
        }

        agents_[i].name = name ? name.Value() : Name();
    }

    return Result<void>::Success();
}

Result<void>
NavigationWorldSubsystem::ConfigureGeneration(World& world,
                                              NavRuntimeGeneration generation) noexcept {
    if (dynamic_) {
        DiscardTileJobs();
    }

    dynamic_.Reset();
    runtimeGeneration_ = NavRuntimeGeneration::Static;
    activeTiles_ = false;

    // Static이 아니면 색인·dirty 영역·agent별 대기를 둔다(Static은 색인이 없다 — UE
    // RequiresNavOctree).
    UniquePtr<navigation::NavDynamicState> dynamic;
    if (generation != NavRuntimeGeneration::Static) {
        auto made = UniquePtr<navigation::NavDynamicState>::TryMake(NavigationAllocator());
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        dynamic = Move(made.Value());
        if (!dynamic->pending.TryReserve(agents_.Size())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (usize i = 0; i < agents_.Size(); ++i) {
            (void)dynamic->pending.TryPushBack(navigation::NavPendingTiles());
        }
    }

    // 활성 tile 모드는 Game·Tryout World의 실행 중 갱신만이다(4.10절 NV4c — Editor는 전체, 차이
    // 24).
    const bool activeTiles =
        generateOnlyAroundInvokers_ && dynamic && BuildsOnBeginPlay(world.Kind());
    // 레벨 navigation 데이터는 Static·DynamicModifiersOnly Game·Tryout World만 붙인다(5.2절 ND19 —
    // 활성 tile 모드 제외).
    const bool attachesData =
        generation == NavRuntimeGeneration::Static ||
        (generation == NavRuntimeGeneration::DynamicModifiersOnly && !activeTiles);
    if (!attachesData || !BuildsOnBeginPlay(world.Kind())) {
        levelData_.Reset();
    } else if (!levelData_) {
        auto made = UniquePtr<navigation::NavLevelDataState>::TryMake(NavigationAllocator());
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (!made.Value()->agents.TryReserve(agents_.Size())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (usize i = 0; i < agents_.Size(); ++i) {
            (void)made.Value()->agents.TryPushBack(navigation::NavAgentLevelState());
        }

        levelData_ = Move(made.Value());
    }

    dynamic_ = Move(dynamic);
    runtimeGeneration_ = generation;
    activeTiles_ = activeTiles;
    return Result<void>::Success();
}

void NavigationWorldSubsystem::ResetMapSettings() noexcept {
    enabledAgents_ = EveryAgent(agents_.Size());
    defaultAgent_ = NoDefaultNavAgent;
    mapSettingsKnown_ = false;
    mapRebuildPending_ = false;
    waitingForSettings_ = false;
    settingsWait_ = 0.0;
    warnedSettings_ = {};
    navigationOff_ = "";
}

usize NavigationWorldSubsystem::CrowdAgent() const noexcept {
    if (IsAgentEnabled(defaultAgent_)) {
        return defaultAgent_;
    }

    for (usize i = 0; i < agents_.Size(); ++i) {
        if (IsAgentEnabled(i)) {
            return i;
        }
    }

    return 0;
}

uint32 NavigationWorldSubsystem::ResolveMapAgents(const WorldNavigationSettings& settings,
                                                  bool authority) noexcept {
    if (!settings.enabled) {
        navigationOff_ = OffByMap;
        return 0;
    }

    if (!authority && !allowClientSideNavigation_) {
        navigationOff_ = OffByProject;
        return 0;
    }

    if (!authority && !settings.createOnClient) {
        navigationOff_ = OffByMapOnClient;
        return 0;
    }

    uint32 enabled = 0;
    bool named = false;
    for (const Name& name : settings.supportedAgents) {
        // 편집 중에 막 더한 빈 칸이다.
        if (name.IsNone()) {
            continue;
        }

        named = true;
        const usize index = FindAgentNamed(agents_.View(), name);
        if (index < agents_.Size()) {
            enabled |= uint32{1} << index;
        } else {
            WarnMapAgent(agentNames_, name, "is not a supported agent of the project; ignored");
        }
    }

    if (!named) {
        return EveryAgent(agents_.Size());
    }

    // 모든 agent로 넓히지 않는다(ND98 — 이름을 잘못 쓴 맵이 뜻과 다른 navmesh를 갖지 않게).
    if (enabled == 0) {
        navigationOff_ = OffByAgents;
    }

    return enabled;
}

usize NavigationWorldSubsystem::ResolveDefaultAgent(const WorldNavigationSettings& settings,
                                                    uint32 enabledAgents) const noexcept {
    if (settings.defaultAgent.IsNone() || enabledAgents == 0) {
        return NoDefaultNavAgent;
    }

    const usize index = FindAgentNamed(agents_.View(), settings.defaultAgent);
    if (index < agents_.Size() && ((enabledAgents >> index) & 1u) != 0) {
        return index;
    }

    WarnMapAgent(agentNames_, settings.defaultAgent,
                 index < agents_.Size()
                     ? "is the default agent but the map does not use it; no default agent is set"
                     : "is the default agent but not a supported agent of the project; no default "
                       "agent is set");
    return NoDefaultNavAgent;
}

void NavigationWorldSubsystem::ApplyMapSettings() noexcept {
    if (world_ == nullptr || (playing_ && BuildsOnBeginPlay(world_->Kind()))) {
        return;
    }

    waitingForSettings_ = false;
    const bool authority = world_->HasAuthority();
    uint32 enabledAgents = enabledAgents_;
    NavRuntimeGeneration generation = runtimeGeneration_;
    WithMapSettings(*world_, [&](const WorldNavigationSettings& settings) noexcept {
        if (mapSettingsKnown_ && authority == mapAuthority_ &&
            SameMapSettings(settings, mapSettings_)) {
            return;
        }

        enabledAgents = ResolveMapAgents(settings, authority);
        defaultAgent_ = ResolveDefaultAgent(settings, enabledAgents);
        // 편집 World는 늘 편집을 따라간다.
        generation = settings.strictlyStatic && BuildsOnBeginPlay(world_->Kind())
                         ? NavRuntimeGeneration::Static
                         : projectGeneration_;
        mapAuthority_ = authority;
        // 사본을 두지 못하면 다음에 다시 읽는다.
        mapSettingsKnown_ = CopyMapSettings(settings, mapSettings_);
    });
    if (enabledAgents != enabledAgents_ || generation != runtimeGeneration_) {
        SwitchNavigation(enabledAgents, generation);
    }
}

void NavigationWorldSubsystem::DropNavigation() noexcept {
    StopAsyncQueries();
    if (dynamic_) {
        StopFollowingChanges();
    }

    for (NavMesh& navMesh : navMeshes_) {
        navMesh = NavMesh();
    }

    fullRebuildRequested_ = false;
    mapRebuildPending_ = false;
    buildRetrying_ = false;
}

void NavigationWorldSubsystem::PollMapSettings(double seconds) noexcept {
    if (world_ == nullptr || BuildsOnBeginPlay(world_->Kind())) {
        return;
    }

    bool ready = false;
    WithMapSettings(*world_, [&](const WorldNavigationSettings& settings) noexcept {
        if (mapSettingsKnown_ && mapAuthority_ == world_->HasAuthority() &&
            SameMapSettings(settings, mapSettings_)) {
            waitingForSettings_ = false;
            return;
        }

        // 다시 지을 navmesh가 없으면 기다릴 것도 없다.
        if (!built_) {
            ready = true;
            return;
        }

        if (!waitingForSettings_ || !SameMapSettings(settings, waitingSettings_)) {
            settingsWait_ = navigation::NavBoundsRebuildDelay;
            waitingForSettings_ = CopyMapSettings(settings, waitingSettings_);
            ready = !waitingForSettings_;
            return;
        }

        settingsWait_ -= seconds;
        ready = settingsWait_ <= 0.0;
    });
    if (ready) {
        ApplyMapSettings();
    }
}

void NavigationWorldSubsystem::OnWorldSettingsChanged(void* owner, World& world, ObjectHandle,
                                                      ObjectHandle current) noexcept {
    NavigationWorldSubsystem& self = *static_cast<NavigationWorldSubsystem*>(owner);
    // 편집 World는 Tick이 본다.
    if (self.world_ == nullptr || !BuildsOnBeginPlay(world.Kind())) {
        return;
    }

    if (!self.playing_) {
        self.ApplyMapSettings();
        return;
    }

    // 플레이 중에는 받지 않는다(ND99). 새 주 Level의 설정이 다르면 알린다.
    // 예약한 주 Level은 아직 MainLevel()이 아니고, 편입해도 유효 설정이 그대로라 다시 불리지
    // 않는다.
    const bool main = !current.IsNull() && (!world.ReservedMainLevel().IsNull() ||
                                            current == world.LevelWorldSettings(world.MainLevel()));
    if (!main || current == self.warnedSettings_) {
        return;
    }

    WithMapSettings(world, [&](const WorldNavigationSettings& settings) noexcept {
        if (self.mapSettingsKnown_ && SameMapSettings(settings, self.mapSettings_)) {
            return;
        }

        self.warnedSettings_ = current;
        Log::Warning(navigation::LogNavigation,
                     "The new main level has different map navigation settings; a world that is "
                     "playing keeps the settings it started with");
    });
}

void NavigationWorldSubsystem::LogNavigationOff() const noexcept {
    Log::Info(navigation::LogNavigation, "This world has no navigation: {Reason}",
              StringView(navigationOff_, strlen(navigationOff_)));
}

} // namespace rocks
