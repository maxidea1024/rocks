// World 내비게이션 시스템(Docs/Design/Navigation 4.6절 NV2e — UE UNavigationSystemV1).
#include <Navigation/NavigationWorldSubsystem.h>

#include "NavigationLog.h"

#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Navigation/NavGeometryExport.h>
#include <Navigation/NavMeshBuilder.h>
#include <Navigation/NavigationAllocator.h>
#include <Navigation/NavigationSettings.generated.h>
#include <Navigation/NavigationSettings.h>
#include <Physics/PhysicsSettings.generated.h>
#include <Physics/PhysicsSettings.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::NavigationWorldSubsystem)

namespace rocks {

namespace {

// 내비게이션을 두는 World 종류다(Game·Tryout·Editor — Preview·Inactive 제외).
bool WantsNavigation(const void* owner) noexcept {
    const WorldKind kind = static_cast<const World*>(owner)->Kind();
    return kind == WorldKind::Game || kind == WorldKind::Tryout || kind == WorldKind::Editor;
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
    if (const NavigationSettings* settings = FindRegisteredSettings<NavigationSettings>(world);
        settings != nullptr) {
        if (auto copied = agents_.TryAppend(settings->supportedAgents.View()); !copied) {
            return copied;
        }

        skipHeightCheck_ = settings->skipAgentHeightCheckWhenPickingNavData;
    }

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
    return Result<void>::Success();
}

void NavigationWorldSubsystem::OnWorldBeginPlay(World& world) noexcept {
    if (!BuildsOnBeginPlay(world.Kind())) {
        return;
    }

    if (Result<void> built = Rebuild(); !built) {
        Log::Warning(navigation::LogNavigation, "Navmesh build at BeginPlay failed: {Error}",
                     ErrorCodeName(built.Error()));
    }
}

void NavigationWorldSubsystem::Deinitialize(World& world) noexcept {
    if (world_ != nullptr) {
        (void)world.SetNavigationSystem(nullptr);
    }

    navMeshes_.Clear();
    agents_.Clear();
    world_ = nullptr;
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
        Log::Warning(navigation::LogNavigation, "Navmesh rebuild failed: {Error}",
                     ErrorCodeName(built.Error()));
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
    if (auto collected =
            CollectNavGeometry(world, physics != nullptr ? *physics : defaultPhysics, geometry);
        !collected) {
        return collected;
    }

    // 이 빌드가 지금까지의 형상 바뀜을 담는다.
    built_ = true;
    dirty_ = false;
    if (bounds.IsEmpty()) {
        Log::Info(navigation::LogNavigation,
                  "No NavMeshBoundsVolume in the world; no navmesh is built");
        for (NavMesh& navMesh : navMeshes_) {
            navMesh = NavMesh();
        }

        return Result<void>::Success();
    }

    for (usize i = 0; i < agents_.Size(); ++i) {
        Result<NavMesh> built = NavMeshBuilder::Build(geometry, bounds.View(), agents_[i].agent,
                                                      agents_[i].generation, world.GcScheduler());
        if (!built) {
            Log::Warning(navigation::LogNavigation,
                         "Navmesh of supported agent {Index} was not built: {Error}", i,
                         ErrorCodeName(built.Error()));
            navMeshes_[i] = NavMesh();
            continue;
        }

        navMeshes_[i] = Move(built.Value());
    }

    return Result<void>::Success();
}

usize NavigationWorldSubsystem::SelectAgent(const NavAgentProperties& properties) const noexcept {
    bool available[1] = {true};
    Array<bool> availability(NavigationAllocator());
    Span<const bool> view(available, 1);
    if (navMeshes_.Size() > 1) {
        if (!availability.TryResize(navMeshes_.Size())) {
            return 0;
        }

        for (usize i = 0; i < navMeshes_.Size(); ++i) {
            availability[i] = navMeshes_[i].IsValid();
        }

        view = Span<const bool>(availability.Data(), availability.Size());
    }

    return SelectNavAgent(Span<const NavAgentConfig>(agents_.Data(), agents_.Size()), view,
                          properties, skipHeightCheck_);
}

NavMesh& NavigationWorldSubsystem::Selected(const NavAgentProperties& properties) noexcept {
    return navMeshes_[SelectAgent(properties)];
}

NavPathResult NavigationWorldSubsystem::FindPath(const NavPathQuery& query,
                                                 const NavAgentProperties& agent) noexcept {
    return Selected(agent).FindPath(query);
}

Result<NavLocation>
NavigationWorldSubsystem::ProjectPoint(const Vec3d& point, const Optional<Vec3d>& extent,
                                       const NavAgentProperties& agent) noexcept {
    return Selected(agent).ProjectPoint(point, extent);
}

NavRaycastResult NavigationWorldSubsystem::Raycast(const Vec3d& start, const Vec3d& end,
                                                   const NavAgentProperties& agent) noexcept {
    return Selected(agent).Raycast(start, end);
}

Result<NavLocation>
NavigationWorldSubsystem::RandomReachablePointInRadius(const Vec3d& origin, double radius,
                                                       RandomStream& random,
                                                       const NavAgentProperties& agent) noexcept {
    return Selected(agent).RandomReachablePointInRadius(origin, radius, random);
}

void NavigationWorldSubsystem::OnNavigationGeometryChanged(PrimitiveComponent&) noexcept {
    dirty_ = true;
}

} // namespace rocks
