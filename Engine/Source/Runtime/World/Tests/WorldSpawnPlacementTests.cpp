// 이미 있는 root가 Spawn Transform을 Component 등록 전에 받는지 보는
// 시험이다(Docs/Design/EngineRuntime 17.3절 ERD196): OnRegister와 Actor OnAwake가 옮긴 위치를 봄,
// 등록 뒤 이동 통지 없음, OnRegister가 만든 root는 등록 hook부터 옮긴 위치, OnAwake가 바꾼 root는
// 받지 않음, 합성 실패와 이동 통지 안 파괴는 등록 없이 정리.
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

namespace rocks::test::world_spawn_placement_tests_file {

namespace {

constexpr double PlacementStep = 1.0 / 60.0;
constexpr uint64 PlacementContext = 0x53504c43ull;
const Vec3d SpawnPlace(100.0, -50.0, 25.0);
// root가 기본으로 갖는 offset이다.
const Vec3d RootOffset(0.0, 0.0, 10.0);

// 등록 때 본 위치와 등록된 뒤의 이동 통지를 센다.
class PlacementProbe final : public SceneComponent {
    ROCKS_NATIVE_TYPE(PlacementProbe, SceneComponent, 0x3c5e81b7f2a94d06ull, 0xa8d13f7462c0e95bull)

public:
    explicit PlacementProbe(Allocator& allocator) noexcept : SceneComponent(allocator) {
    }

    static void ResetCounts() noexcept {
        registers = 0;
        unregisters = 0;
        moves = 0;
        atRegister = Vec3d::Zero();
        becomesRoot = false;
        destroysOwner = false;
    }

    static inline uint32 registers = 0;
    static inline uint32 unregisters = 0;
    static inline uint32 moves = 0;
    static inline Vec3d atRegister{};
    // OnRegister에서 자기를 소유 Actor의 root로 둔다.
    static inline bool becomesRoot = false;
    // 이동 통지에서 소유 Actor의 파괴를 요청한다.
    static inline bool destroysOwner = false;

protected:
    Result<void> OnRegister() noexcept override {
        ++registers;
        atRegister = WorldLocation();
        if (becomesRoot) {
            auto set = GetWorld().With<Actor>(GetOwner(), [this](Actor& owner) noexcept {
                return owner.SetRootComponent(Handle());
            });
            if (!set) {
                return set;
            }
        }

        return SceneComponent::OnRegister();
    }

    void OnUnregister() noexcept override {
        ++unregisters;
        SceneComponent::OnUnregister();
    }

    void OnTransformUpdated() noexcept override {
        SceneComponent::OnTransformUpdated();
        moves += registers != 0 ? 1u : 0u;
        if (destroysOwner) {
            destroysOwner = false;
            CHECK(GetWorld().DestroyActor(GetOwner()).IsOk());
        }
    }
};

// OnAwake가 본 위치를 적고, 고르면 거기서 root를 새 Component로 바꾼다.
class PlacementActor final : public Actor {
    ROCKS_NATIVE_TYPE(PlacementActor, Actor, 0x71f0a6d4c83b2e59ull, 0x9be4275d10fc683aull)

public:
    explicit PlacementActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

    void OnFrameworkComponentsRegistered() noexcept override {
        atHook = ActorLocation();
    }

    Result<void> OnAwake() noexcept override {
        ++awakes;
        atAwake = ActorLocation();
        if (!replacesRoot) {
            return Result<void>::Success();
        }

        auto root = GetWorld().AddComponent<SceneComponent>(Handle());
        return root ? SetRootComponent(root.Value()) : Result<void>::Failure(root.Error());
    }

    void OnDestroy(EndPlayReason) noexcept override {
        ++destroys;
    }

    static void ResetCounts() noexcept {
        awakes = 0;
        destroys = 0;
        atHook = Vec3d::Zero();
        atAwake = Vec3d::Zero();
    }

    static inline uint32 awakes = 0;
    static inline uint32 destroys = 0;
    static inline Vec3d atHook{};
    static inline Vec3d atAwake{};
    static inline bool replacesRoot = false;
};

struct PlacementWorld {
    explicit PlacementWorld(WorldKind kind) noexcept : types(allocator), modules(types, allocator) {
        const bool registered = RegisterWorldTypes(modules).IsOk() && Register<PlacementProbe>() &&
                                Register<PlacementActor>();
        WorldDesc desc;
        desc.name = "SpawnPlacement";
        desc.context = {PlacementContext, static_cast<uint64>(kind) + 1};
        desc.timeStep = {PlacementStep, 0.25, 8};
        desc.kind = kind;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
            ready = world->Initialize().IsOk() && registered;
        }

        PlacementProbe::ResetCounts();
        PlacementActor::ResetCounts();
    }

    ~PlacementWorld() {
        PlacementActor::replacesRoot = false;
        world.Reset();
        while (tokenCount != 0) {
            CHECK(types.Unregister(tokens[--tokenCount]).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    template <class T>
    bool Register() noexcept {
        auto token = RegisterNativeClass<T>(types);
        if (!token || tokenCount == TokenCapacity) {
            return false;
        }

        tokens[tokenCount++] = token.Value();
        return true;
    }

    // 상대 Transform이 relative인 root를 가진 Actor를 spawn에 놓는다. 깨우기 전에 actor와 root를
    // 준다.
    Result<void> Spawn(const Transform& relative, const Transform& spawn, ObjectHandle& actor,
                       ObjectHandle& root) noexcept {
        auto spawned = world->SpawnActorDeferred<PlacementActor>(SpawnParams::At(spawn));
        if (!spawned) {
            return Result<void>::Failure(spawned.Error());
        }

        actor = spawned.Value();
        auto added = world->AddComponent<PlacementProbe>(actor);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        root = added.Value();
        const bool prepared =
            world
                ->With<SceneComponent>(root,
                                       [&](SceneComponent& scene) noexcept {
                                           return scene.SetRelativeTransform(relative);
                                       })
                .IsOk() &&
            (PlacementProbe::becomesRoot ||
             world
                 ->With<Actor>(actor,
                               [&](Actor& value) noexcept { return value.SetRootComponent(root); })
                 .IsOk());
        return prepared ? world->FinishSpawning(actor)
                        : Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Vec3d LocationOf(ObjectHandle component) noexcept {
        auto location = world->With<SceneComponent>(
            component, [](SceneComponent& scene) noexcept { return scene.WorldLocation(); });
        return location ? location.Value() : Vec3d::Zero();
    }

    static constexpr uint32 TokenCapacity = 2;
    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken tokens[TokenCapacity];
    uint32 tokenCount = 0;
    bool ready = false;
    UniquePtr<World> world;
};

Transform At(const Vec3d& location) noexcept {
    return Transform(Quatd::Identity(), location, Vec3d::One());
}

} // namespace

TEST(WorldSpawnPlacement_ExistingRootIsPlacedBeforeRegistration) {
    for (const WorldKind kind : {WorldKind::Game, WorldKind::Editor}) {
        PlacementWorld fixture(kind);
        REQUIRE(fixture.ready);
        ObjectHandle actor;
        ObjectHandle root;
        REQUIRE(fixture.Spawn(At(RootOffset), At(SpawnPlace), actor, root));
        const Vec3d placed = RootOffset + SpawnPlace;
        CHECK(PlacementProbe::registers == 1u);
        CHECK(PlacementProbe::atRegister == placed);
        CHECK(PlacementProbe::moves == 0u);
        CHECK(fixture.LocationOf(root) == placed);
        CHECK(PlacementActor::atHook == placed);
        // 편집 World는 OnAwake를 부르지 않는다.
        CHECK(PlacementActor::atAwake == (kind == WorldKind::Game ? placed : Vec3d::Zero()));
        REQUIRE(fixture.world->Shutdown());
    }
}

// root가 없던 Actor의 Component가 OnRegister에서 root가 되면 등록을 마친 뒤 한 번 옮긴다. 등록
// hook과 OnAwake는 옮긴 위치를 본다.
TEST(WorldSpawnPlacement_RootMadeInRegisterIsPlacedBeforeTheHook) {
    for (const WorldKind kind : {WorldKind::Game, WorldKind::Editor}) {
        PlacementWorld fixture(kind);
        REQUIRE(fixture.ready);
        PlacementProbe::becomesRoot = true;
        ObjectHandle actor;
        ObjectHandle root;
        REQUIRE(fixture.Spawn(At(RootOffset), At(SpawnPlace), actor, root));
        const Vec3d placed = RootOffset + SpawnPlace;
        CHECK(PlacementProbe::registers == 1u);
        CHECK(PlacementProbe::atRegister == RootOffset);
        CHECK(PlacementProbe::moves == 1u);
        CHECK(fixture.LocationOf(root) == placed);
        CHECK(PlacementActor::atHook == placed);
        CHECK(PlacementActor::atAwake == (kind == WorldKind::Game ? placed : Vec3d::Zero()));
        REQUIRE(fixture.world->Shutdown());
    }
}

// 이동 통지 안에서 Actor 파괴를 요청하면 Spawn이 Destroyed로 실패한다. 등록 전이면 Component
// hook이 없고, OnRegister가 만든 root면 등록한 것을 푼다. OnAwake와 OnDestroy는 부르지 않는다.
TEST(WorldSpawnPlacement_DestroyDuringPlacementFailsTheSpawn) {
    for (const WorldKind kind : {WorldKind::Game, WorldKind::Editor}) {
        for (const bool madeInRegister : {false, true}) {
            PlacementWorld fixture(kind);
            REQUIRE(fixture.ready);
            PlacementProbe::becomesRoot = madeInRegister;
            ObjectHandle actor;
            ObjectHandle root;
            // 상대 Transform을 정하는 준비 단계의 통지가 아니라 배치의 통지에서 파괴한다.
            auto spawned =
                fixture.world->SpawnActorDeferred<PlacementActor>(SpawnParams::At(At(SpawnPlace)));
            REQUIRE(spawned);
            actor = spawned.Value();
            auto added = fixture.world->AddComponent<PlacementProbe>(actor);
            REQUIRE(added);
            root = added.Value();
            if (!madeInRegister) {
                REQUIRE(fixture.world->With<Actor>(
                    actor, [&](Actor& value) noexcept { return value.SetRootComponent(root); }));
            }

            PlacementProbe::destroysOwner = true;
            auto finished = fixture.world->FinishSpawning(actor);
            REQUIRE(!finished);
            CHECK(finished.Error() == ErrorCode::Destroyed);
            CHECK(!PlacementProbe::destroysOwner);
            REQUIRE(fixture.world->Tick(PlacementStep));
            CHECK(!fixture.world->HasActor(actor));
            const uint32 registered = madeInRegister ? 1u : 0u;
            CHECK(PlacementProbe::registers == registered);
            CHECK(PlacementProbe::unregisters == registered);
            CHECK(PlacementActor::atHook == Vec3d::Zero());
            CHECK(PlacementActor::awakes == 0u);
            CHECK(PlacementActor::destroys == 0u);
            REQUIRE(fixture.world->Shutdown());
        }
    }
}

// 이미 놓은 뒤 OnAwake가 바꾼 root는 Spawn Transform을 다시 받지 않는다. 옛 root는 놓인 그대로다.
TEST(WorldSpawnPlacement_ReplacedRootIsNotPlaced) {
    PlacementWorld fixture(WorldKind::Game);
    REQUIRE(fixture.ready);
    PlacementActor::replacesRoot = true;
    ObjectHandle actor;
    ObjectHandle root;
    REQUIRE(fixture.Spawn(At(RootOffset), At(SpawnPlace), actor, root));
    CHECK(PlacementActor::atAwake == RootOffset + SpawnPlace);
    CHECK(fixture.LocationOf(root) == RootOffset + SpawnPlace);
    auto current = fixture.world->With<Actor>(
        actor, [](Actor& value) noexcept { return value.RootComponent(); });
    REQUIRE(current);
    CHECK(!(current.Value() == root));
    CHECK(fixture.LocationOf(current.Value()) == Vec3d::Zero());
    REQUIRE(fixture.world->Shutdown());
}

// 돌린 root에 축마다 다른 배율을 곱하면 Transform으로 나타낼 수 없다. 등록하기 전에 실패하므로
// Component hook이 없고 Actor는 정리된다.
TEST(WorldSpawnPlacement_UnplaceableRootIsNeverRegistered) {
    for (const WorldKind kind : {WorldKind::Game, WorldKind::Editor}) {
        PlacementWorld fixture(kind);
        REQUIRE(fixture.ready);
        auto turned = Quatd::TryFromAxisAngle(Vec3d(0.0, 0.0, 1.0), math::Pi<double> / 4.0);
        REQUIRE(turned);
        const Transform relative(turned.Value(), Vec3d::Zero(), Vec3d::One());
        const Transform stretched(Quatd::Identity(), SpawnPlace, Vec3d(2.0, 1.0, 1.0));
        ObjectHandle actor;
        ObjectHandle root;
        CHECK(!fixture.Spawn(relative, stretched, actor, root));
        REQUIRE(!root.IsNull());
        REQUIRE(fixture.world->Tick(PlacementStep));
        CHECK(!fixture.world->HasActor(actor));
        CHECK(PlacementProbe::registers == 0u);
        CHECK(PlacementProbe::unregisters == 0u);
        REQUIRE(fixture.world->Shutdown());
    }
}

// 크기가 0인 축이 있어도 놓는다. 돌린 자리의 회전과 나머지 크기는 그대로다.
TEST(WorldSpawnPlacement_FlatScaleIsPlaced) {
    for (const Vec3d& scale : {Vec3d(1.0, 1.0, 0.0), Vec3d(-2.0, 0.0, 3.0), Vec3d::Zero()}) {
        PlacementWorld fixture(WorldKind::Game);
        REQUIRE(fixture.ready);
        auto turned = Quatd::TryFromAxisAngle(Vec3d(0.0, 0.0, 1.0), math::Pi<double> / 2.0);
        REQUIRE(turned);
        const Transform flat(turned.Value(), SpawnPlace, scale);
        ObjectHandle actor;
        ObjectHandle root;
        REQUIRE(fixture.Spawn(At(Vec3d::Zero()), flat, actor, root));
        CHECK(fixture.LocationOf(root) == SpawnPlace);
        auto placed = fixture.world->With<SceneComponent>(
            root, [](SceneComponent& scene) noexcept { return scene.RelativeTransform(); });
        REQUIRE(placed);
        CHECK(placed.Value().scale == scale);
        CHECK(placed.Value().rotation.Equals(turned.Value(), 1.0e-9));
        REQUIRE(fixture.world->Shutdown());
    }
}

} // namespace rocks::test::world_spawn_placement_tests_file
