// World 내비게이션 시스템(Docs/Design/Navigation 4.6절 NV2e — UE UNavigationSystemV1).
#include <Navigation/NavigationWorldSubsystem.h>

#include "NavigationLog.h"

#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Navigation/NavAreaDefinition.generated.h>
#include <Navigation/NavGeometryExport.h>
#include <Navigation/NavMeshBoundsVolume.h>
#include <Navigation/NavModifierVolume.h>
#include <Navigation/NavMeshBoundsVolume.generated.h>
#include <Navigation/NavModifierVolume.generated.h>
#include <Navigation/NavMeshBuilder.h>
#include <Navigation/NavigationAllocator.h>
#include <Navigation/NavigationSettings.generated.h>
#include <Navigation/NavigationSettings.h>
#include <Physics/PhysicsSettings.generated.h>
#include <Physics/PhysicsSettings.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <string.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::NavigationWorldSubsystem)

namespace rocks {

namespace {

// 내비게이션을 두는 World 종류다(Game·Tryout·Editor — Preview·Inactive 제외).
bool WantsNavigation(const void* owner) noexcept {
    const WorldKind kind = static_cast<const World*>(owner)->Kind();
    return kind == WorldKind::Game || kind == WorldKind::Tryout || kind == WorldKind::Editor;
}

// 따라가는 Primitive의 종류다(NV4a1 — NV4a3 색인이 종류를 쥔다).
enum class NavTrackedKind : uint8 {
    None,
    Geometry,
    Obstacle,
    ModifierVolume,
    Bounds,
};

// primitive가 navmesh에 무엇을 내는지다. volume 상자는 충돌 없음이라 관여가 아니어도 따라간다.
NavTrackedKind ClassifyElement(PrimitiveComponent& primitive) noexcept {
    World& world = primitive.GetWorld();
    const ObjectHandle self = primitive.Handle();
    const ObjectHandle owner = primitive.GetOwner();
    NavTrackedKind kind = NavTrackedKind::None;
    (void)world.With<NavModifierVolume>(owner, [&](NavModifierVolume& volume) noexcept {
        if (volume.VolumeComponentHandle() == self) {
            kind = NavTrackedKind::ModifierVolume;
        }
    });
    (void)world.With<NavMeshBoundsVolume>(owner, [&](NavMeshBoundsVolume& volume) noexcept {
        if (volume.BoundsComponentHandle() == self) {
            kind = NavTrackedKind::Bounds;
        }
    });
    if (kind != NavTrackedKind::None || !primitive.IsNavigationRelevant()) {
        return kind;
    }

    return primitive.IsNavigationObstacle() ? NavTrackedKind::Obstacle : NavTrackedKind::Geometry;
}

// 갱신 방식이 이 종류의 바뀜을 받는지다(DynamicModifiersOnly는 장애물·modifier volume만).
bool AcceptsKind(NavRuntimeGeneration generation, NavTrackedKind kind) noexcept {
    switch (generation) {
    case NavRuntimeGeneration::Static:
        return false;
    case NavRuntimeGeneration::DynamicModifiersOnly:
        return kind == NavTrackedKind::Obstacle || kind == NavTrackedKind::ModifierVolume;
    case NavRuntimeGeneration::Dynamic:
        return kind != NavTrackedKind::None;
    }

    return false;
}

// BeginPlay에서 짓는 World 종류다.
bool BuildsOnBeginPlay(WorldKind kind) noexcept {
    return kind == WorldKind::Game || kind == WorldKind::Tryout;
}

template <class T>
const T* FindRegisteredSettings(World& world) noexcept {
    if (config::ConfigContext* context = world.Settings(); context != nullptr) {
        return static_cast<const T*>(context->FindSettings(GeneratedType<T>::Id()));
    }

    return nullptr;
}

// project area 이름을 World pool에 문자열로 다시 넣는다(설정 문맥 pool이 다를 때 — World 쪽
// Name(장애물·volume·질의 filter)이 project area를 찾게). renamed는 NavMaxProjectAreas개 자리다.
Result<Span<const NavAreaDefinition>> ReinternAreaNames(Span<const NavAreaDefinition> project,
                                                        NamePool& from, NamePool& to,
                                                        NavAreaDefinition* renamed) noexcept {
    if (project.Size() > NavMaxProjectAreas) {
        return Result<Span<const NavAreaDefinition>>::Success(project);
    }

    for (usize i = 0; i < project.Size(); ++i) {
        renamed[i] = project[i];
        if (project[i].name.IsNone()) {
            continue;
        }

        auto lease = from.Acquire(project[i].name);
        if (!lease) {
            return Result<Span<const NavAreaDefinition>>::Failure(lease.Error());
        }

        auto interned = to.TryIntern(lease.Value().View());
        if (!interned) {
            return Result<Span<const NavAreaDefinition>>::Failure(interned.Error());
        }

        renamed[i].name = interned.Value();
    }

    return Result<Span<const NavAreaDefinition>>::Success(
        Span<const NavAreaDefinition>(renamed, project.Size()));
}

// 설정 area로 표를 만든다. 이름은 World registry pool로 해석한다 — 설정 문맥 pool이 다르면 project
// area 이름을 World pool에 다시 넣는다(Warning — 설정 Name과 World Name을 직접 비교하는 다른
// 소비자는 어긋날 수 있다). World pool이 없으면 이름으로 찾을 수 없다(Warning — 번호로 쓰는 기본
// area만). 설정 area가 표를 만들지 못하면 기본 area만 쓴다.
Result<NavAreaTable> CreateAreaTable(World& world, const NavigationSettings* settings) noexcept {
    NamePool* worldNames = world.Objects().Names();
    const config::ConfigContext* context = world.Settings();
    NamePool* settingsNames = context != nullptr ? context->Names() : nullptr;
    Span<const NavAreaDefinition> project =
        settings != nullptr ? settings->areas.View() : Span<const NavAreaDefinition>();
    NavAreaDefinition renamed[NavMaxProjectAreas];
    if (worldNames == nullptr) {
        Log::Warning(navigation::LogNavigation,
                     "The world object registry has no name pool; navigation areas cannot be "
                     "found by name");
    } else if (settingsNames != nullptr && settingsNames != worldNames) {
        Log::Warning(navigation::LogNavigation,
                     "The settings context uses a different name pool from the world object "
                     "registry; navigation area names are interned again in the world pool");
        Result<Span<const NavAreaDefinition>> reinterned =
            ReinternAreaNames(project, *settingsNames, *worldNames, renamed);
        if (!reinterned) {
            if (reinterned.Error() == ErrorCode::OutOfMemory) {
                return Result<NavAreaTable>::Failure(reinterned.Error());
            }

            Log::Warning(navigation::LogNavigation,
                         "Navigation settings area names could not be read ({Error}); using the "
                         "built-in areas only",
                         ErrorCodeName(reinterned.Error()));
            return NavAreaTable::Create(worldNames, Span<const NavAreaDefinition>());
        }

        project = reinterned.Value();
    }

    Result<NavAreaTable> table = NavAreaTable::Create(worldNames, project);
    if (table || project.IsEmpty() || table.Error() == ErrorCode::OutOfMemory) {
        return table;
    }

    Log::Warning(navigation::LogNavigation,
                 "Navigation settings areas were rejected ({Error}); using the built-in areas only",
                 ErrorCodeName(table.Error()));
    return NavAreaTable::Create(worldNames, Span<const NavAreaDefinition>());
}

} // namespace

NavigationWorldSubsystem::NavigationWorldSubsystem(Allocator& allocator) noexcept
    : agents_(allocator), navMeshes_(allocator) {
}

NavigationWorldSubsystem::~NavigationWorldSubsystem() = default;

WorldSubsystemType NavigationWorldSubsystem::Type() noexcept {
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<NavigationWorldSubsystem>();
    type.name = "Navigation";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<NavigationWorldSubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };
    type.shouldCreate = &WantsNavigation;
    return type;
}

Result<void> NavigationWorldSubsystem::Initialize(World& world) noexcept {
    // 설정 문맥의 값을 쓰고, 없거나 agent가 비면 기본 agent 하나다. 문맥은 Validate 훅을 통과한
    // 값만 게시한다(어긴 층은 얹을 때 거부한다).
    agents_.Clear();
    skipHeightCheck_ = false;
    const NavigationSettings* settings = FindRegisteredSettings<NavigationSettings>(world);
    Result<NavAreaTable> areas = CreateAreaTable(world, settings);
    if (!areas) {
        return Result<void>::Failure(areas.Error());
    }

    areas_ = areas.Value();
    if (settings != nullptr) {
        if (auto copied = agents_.TryAppend(settings->supportedAgents.View()); !copied) {
            return copied;
        }

        skipHeightCheck_ = settings->skipAgentHeightCheckWhenPickingNavData;
    }

    // Editor World는 편집을 따라가야 하므로 늘 Dynamic이다(UE 편집기 자동 갱신).
    staticNoticeLogged_ = false;
    runtimeGeneration_ = world.Kind() == WorldKind::Editor ? NavRuntimeGeneration::Dynamic
                         : settings != nullptr             ? settings->runtimeGeneration
                                                           : NavRuntimeGeneration::Static;

    if (agents_.IsEmpty()) {
        if (auto added = agents_.TryPushBack(NavAgentConfig{}); !added) {
            return added;
        }
    }

    navMeshes_.Clear();
    if (!navMeshes_.TryReserve(agents_.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize i = 0; i < agents_.Size(); ++i) {
        (void)navMeshes_.TryPushBack(NavMesh());
    }

    if (auto plugged = world.SetNavigationSystem(this); !plugged) {
        return plugged;
    }

    world_ = &world;
    built_ = false;
    dirty_ = false;
    warnedUnknownName_ = false;
    warnedUnknownSize_ = false;
    return Result<void>::Success();
}

void NavigationWorldSubsystem::OnWorldBeginPlay(World& world) noexcept {
    if (!BuildsOnBeginPlay(world.Kind())) {
        return;
    }

    if (Result<void> built = Rebuild(); !built) {
        RetryOnNextTick("at BeginPlay", built.Error());
    }
}

void NavigationWorldSubsystem::RetryOnNextTick(const char* when, ErrorCode error) noexcept {
    Log::Warning(navigation::LogNavigation,
                 "Navmesh build {When} failed: {Error}; retrying on the next tick",
                 StringView(when, strlen(when)), ErrorCodeName(error));
    built_ = true;
    dirty_ = true;
}

void NavigationWorldSubsystem::Deinitialize(World& world) noexcept {
    if (world_ != nullptr) {
        (void)world.SetNavigationSystem(nullptr);
    }

    navMeshes_.Clear();
    agents_.Clear();
    areas_ = NavAreaTable();
    world_ = nullptr;
    buildCount_ = 0;
    built_ = false;
    dirty_ = false;
}

void NavigationWorldSubsystem::OnTick(World&, const TickContext&) noexcept {
    if (!built_ || !dirty_) {
        return;
    }

    Log::Info(navigation::LogNavigation,
              "Navigation geometry changed; rebuilding the navmesh of every agent");
    if (Result<void> built = Rebuild(); !built) {
        RetryOnNextTick("on tick", built.Error());
    }
}

Result<void> NavigationWorldSubsystem::Rebuild() noexcept {
    if (world_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    World& world = *world_;
    Array<Box<double>> bounds(NavigationAllocator());
    if (auto collected = CollectNavBounds(world, bounds); !collected) {
        return collected;
    }

    const PhysicsSettings defaultPhysics;
    const PhysicsSettings* physics = FindRegisteredSettings<PhysicsSettings>(world);
    NavGeometry geometry;
    if (auto collected = CollectNavGeometry(world, physics != nullptr ? *physics : defaultPhysics,
                                            areas_, geometry);
        !collected) {
        return collected;
    }

    // 이 빌드가 지금까지의 형상 바뀜을 담는다.
    built_ = true;
    dirty_ = false;
    ++buildCount_;
    if (bounds.IsEmpty()) {
        Log::Info(navigation::LogNavigation,
                  "No NavMeshBoundsVolume in the world; no navmesh is built");
        for (NavMesh& navMesh : navMeshes_) {
            navMesh = NavMesh();
        }

        return Result<void>::Success();
    }

    for (usize i = 0; i < agents_.Size(); ++i) {
        Result<NavMesh> built =
            NavMeshBuilder::Build(geometry, bounds.View(), agents_[i].agent, agents_[i].generation,
                                  areas_, world.GcScheduler());
        if (!built) {
            // 일시 실패(할당 등)로 쓰던 navmesh를 잃지 않게 이전 것을 둔다.
            Log::Warning(navigation::LogNavigation,
                         "Navmesh of supported agent {Index} was not built: {Error}; keeping the "
                         "previous navmesh ({Kept})",
                         i, ErrorCodeName(built.Error()),
                         navMeshes_[i].IsValid() ? StringView("valid") : StringView("none"));
            continue;
        }

        navMeshes_[i] = Move(built.Value());
    }

    return Result<void>::Success();
}

usize NavigationWorldSubsystem::SelectAgent(const NavAgentProperties& properties) noexcept {
    const NavAgentSelection selection = SelectNavAgent(
        Span<const NavAgentConfig>(agents_.Data(), agents_.Size()), properties, skipHeightCheck_);
    if (selection.unknownName && !warnedUnknownName_) {
        warnedUnknownName_ = true;
        Log::Warning(navigation::LogNavigation,
                     "Navigation agent properties name an unknown supported agent; picking by "
                     "size (reported once per world)");
    }

    if (selection.unknownSize && !warnedUnknownSize_) {
        warnedUnknownSize_ = true;
        Log::Warning(navigation::LogNavigation,
                     "Navigation agent properties have an unknown radius or height; picking the "
                     "closest supported agent (reported once per world)");
    }

    return selection.index;
}

NavMesh& NavigationWorldSubsystem::Selected(const NavAgentProperties& properties) noexcept {
    if (navMeshes_.IsEmpty()) {
        return empty_;
    }

    return navMeshes_[SelectAgent(properties)];
}

NavPathResult NavigationWorldSubsystem::FindPath(const NavPathQuery& query,
                                                 const NavAgentProperties& agent) noexcept {
    return Selected(agent).FindPath(query);
}

Result<NavLocation> NavigationWorldSubsystem::ProjectPoint(const Vec3d& point,
                                                           const Optional<Vec3d>& extent,
                                                           const NavAgentProperties& agent,
                                                           const NavQueryFilter* filter) noexcept {
    return Selected(agent).ProjectPoint(point, extent, filter);
}

NavRaycastResult NavigationWorldSubsystem::Raycast(const Vec3d& start, const Vec3d& end,
                                                   const NavAgentProperties& agent,
                                                   const NavQueryFilter* filter) noexcept {
    return Selected(agent).Raycast(start, end, filter);
}

Result<NavLocation> NavigationWorldSubsystem::RandomReachablePointInRadius(
    const Vec3d& origin, double radius, RandomStream& random, const NavAgentProperties& agent,
    const NavQueryFilter* filter) noexcept {
    return Selected(agent).RandomReachablePointInRadius(origin, radius, random, filter);
}

void NavigationWorldSubsystem::OnNavigationElementChanged(PrimitiveComponent& primitive,
                                                          NavElementChange change) noexcept {
    // NV4a1: 갱신 방식이 받는 종류(관여 형상·장애물·volume 상자)의 Primitive를 표지(종류)로
    // 따라가고, 바뀌면 다음 Tick에 모든 agent를 다시 짓는다(색인·dirty 영역·tile 다시 짓기는 NV4a3
    // — 2.5절).
    if (runtimeGeneration_ == NavRuntimeGeneration::Static) {
        // Static(Game·Tryout 기본)은 따라가지 않는다(UE RequiresNavOctree). 빌드 뒤 버리는 바뀜은
        // 처음 한 번 알린다(BeginPlay 뒤 읽힌 메시 등이 조용히 빠지지 않게).
        if (built_ && !staticNoticeLogged_ && change != NavElementChange::Moved &&
            ClassifyElement(primitive) != NavTrackedKind::None) {
            staticNoticeLogged_ = true;
            Log::Info(navigation::LogNavigation,
                      "Navigation element #{Slot} changed after the navmesh build, but "
                      "Navigation.runtimeGeneration is Static; the navmesh keeps its build (set "
                      "it to Dynamic to follow world changes)",
                      primitive.Handle().slot);
        }

        return;
    }

    // 표지는 받는 종류만 쥔다(DynamicModifiersOnly의 형상은 따라가지 않는다). 해제·값 바뀜은 표지의
    // 이전 종류로 본다(소유 Actor가 먼저 빠지는 해제 순서에도 다시 판정하지 않는다).
    const bool wasAccepted = primitive.IsNavigationTracked();
    auto track = [&](NavTrackedKind kind) noexcept {
        const bool accepted = AcceptsKind(runtimeGeneration_, kind);
        primitive.SetNavigationTrackTag(accepted ? static_cast<uint8>(kind) : uint8{0});
        return accepted;
    };
    switch (change) {
    case NavElementChange::Registered:
        dirty_ = track(ClassifyElement(primitive)) || dirty_;
        break;
    case NavElementChange::Unregistered:
        primitive.SetNavigationTrackTag(0);
        dirty_ = dirty_ || wasAccepted;
        break;
    case NavElementChange::Moved:
        // 받는 종류만 표지가 있어 Moved가 온다.
        dirty_ = true;
        break;
    case NavElementChange::DataChanged:
        // 받는 종류로 바뀌었거나 받던 종류에서 벗어났으면(장애물 끔·관여 → 아님) navmesh가 바뀐다.
        dirty_ = track(ClassifyElement(primitive)) || wasAccepted || dirty_;
        break;
    }
}

} // namespace rocks
