#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/ActorPlacement.h>
#include <World/Component.generated.h>
#include <World/Movement/MovementComponent.generated.h>
#include <World/Movement/PathMoverComponent.generated.h>
#include <World/Movement/PathMoverComponent.h>
#include <World/Movement/ProjectileMovementComponent.generated.h>
#include <World/Movement/ProjectileMovementComponent.h>
#include <World/Movement/RotatingMovementComponent.generated.h>
#include <World/Movement/RotatingMovementComponent.h>
#include <World/Physics/HitResult.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/ScopedMovementUpdate.h>
#include <World/World.h>
#include <math.h>

// 위치의 복제를 위해 World가 하는 일이다(Docs/Design/EngineRuntime 44.15절, 게임 네트워킹 6.29절·
// 6.31–6.33절): 움직인 Actor 찾기, 받은 배치 쓰기, 처음 위치, 서버가 옮기는 루트.
using namespace rocks;
namespace world_placement_tests_file {
namespace {

constexpr double Tolerance = 1.0e-6;
constexpr double FrameSeconds = 1.0 / 60.0;

bool NearVector(const Vec3d& value, const Vec3d& expected) noexcept {
    return fabs(value.x - expected.x) <= Tolerance && fabs(value.y - expected.y) <= Tolerance &&
           fabs(value.z - expected.z) <= Tolerance;
}

Transform At(double x, double y, double z) noexcept {
    return Transform(Quatd::Identity(), Vec3d(x, y, z), Vec3d::One());
}

enum class RootSource : uint8 {
    Before,
    // component의 OnRegister다.
    Registering,
    // Actor가 등록 hook을 받을 때다. 다음에 쓰는 자리는 OnAwake 뒤다.
    Registered,
    OnAwake
};

// 루트를 정해 둔 때에 만들고, 각 hook이 본 자리를 적는다.
struct SpawnLog {
    RootSource source = RootSource::Before;
    Vec3d atRegister;
    Vec3d atAwake;
};

SpawnLog g_spawn;

class LateRootActor final : public Actor {
    ROCKS_NATIVE_TYPE(LateRootActor, Actor, 0x3d5a90c7e1f24b68ull, 0xb72e4c1908ad6f53ull)

public:
    explicit LateRootActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

protected:
    void OnFrameworkComponentsRegistered() noexcept override {
        Actor::OnFrameworkComponentsRegistered();
        if (g_spawn.source == RootSource::Registered) {
            MakeRoot();
        }

        g_spawn.atRegister = ActorLocation();
    }

    Result<void> OnAwake() noexcept override {
        auto done = Actor::OnAwake();
        if (g_spawn.source == RootSource::OnAwake) {
            MakeRoot();
        }

        g_spawn.atAwake = ActorLocation();
        return done;
    }

private:
    void MakeRoot() noexcept {
        auto root = GetWorld().AddComponent<SceneComponent>(Handle());
        CHECK(root && SetRootComponent(root.Value()));
    }
};

// 등록되면서 자기 Actor의 루트를 만든다.
class RootMaker final : public Component {
    ROCKS_NATIVE_TYPE(RootMaker, Component, 0x58c1f09e7ab2463dull, 0xa4376be0d95f1c28ull)

public:
    explicit RootMaker(Allocator& allocator) noexcept : Component(allocator) {
    }

protected:
    Result<void> OnRegister() noexcept override {
        auto root = GetWorld().AddComponent<SceneComponent>(GetOwner());
        CHECK(root && GetWorld().With<Actor>(GetOwner(), [&](Actor& owner) noexcept {
            return owner.SetRootComponent(root.Value());
        }));
        return Component::OnRegister();
    }
};

class CountingScene final : public SceneComponent {
    ROCKS_NATIVE_TYPE(CountingScene, SceneComponent, 0x90b4c65d12ef3a87ull, 0x1f6de0385c7b9a42ull)

public:
    explicit CountingScene(Allocator& allocator) noexcept : SceneComponent(allocator) {
    }

    static inline uint32 updates = 0;

protected:
    void OnTransformUpdated() noexcept override {
        ++updates;
    }
};

struct Fixture {
    explicit Fixture(bool playing = true) noexcept
        : failing(system), types(failing), modules(types, failing) {
        g_spawn = SpawnLog{};
        CountingScene::updates = 0;
        bool ready = RegisterWorldTypes(modules).IsOk() && Register<LateRootActor>() &&
                     Register<CountingScene>() && Register<RootMaker>();
        WorldDesc desc;
        desc.name = "Placement";
        desc.context = {0x504c4143ull, 1};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        auto created = UniquePtr<World>::TryMake(failing, failing, types, desc);
        ready = ready && created;
        if (ready) {
            world = Move(created.Value());
            ready = world->Initialize().IsOk() && (!playing || world->BeginPlay().IsOk());
        }

        valid = ready;
    }

    ~Fixture() {
        world.Reset();
        while (tokenCount != 0) {
            CHECK(types.Unregister(tokens[--tokenCount]).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    template <class T>
    bool Register() noexcept {
        auto token = RegisterNativeClass<T>(types);
        if (!token) {
            return false;
        }

        tokens[tokenCount++] = token.Value();
        return true;
    }

    // relative에 둔 루트를 가진 Actor다. received면 받은 것으로 적고 서버가 옮기게 한다. 이동
    // component가 있으면 configure가 끝내기 전에 더한다.
    template <class Configure>
    ObjectHandle Spawn(const Transform& relative, bool received, Configure&& configure) noexcept {
        auto actor = world->SpawnActorDeferred<Actor>();
        if (!actor || (received && !world->MarkActorReceived(actor.Value()))) {
            return {};
        }

        const ObjectHandle root = Add(actor.Value(), relative);
        auto rooted = world->With<Actor>(
            actor.Value(), [root](Actor& value) noexcept { return value.SetRootComponent(root); });
        configure(actor.Value());
        if (!rooted || (received && !world->SetActorMovedByServer(actor.Value(), true))) {
            return {};
        }

        return world->FinishSpawning(actor.Value()) ? actor.Value() : ObjectHandle{};
    }

    ObjectHandle Spawn(const Transform& relative = Transform::Identity(),
                       bool received = false) noexcept {
        return Spawn(relative, received, [](ObjectHandle) noexcept {});
    }

    ObjectHandle Add(ObjectHandle actor, const Transform& relative) noexcept {
        auto scene = world->AddComponent<CountingScene>(actor);
        CHECK(scene && On(scene.Value(), [&](SceneComponent& value) noexcept {
                  CHECK(value.SetRelativeTransform(relative));
              }));
        return scene ? scene.Value() : ObjectHandle{};
    }

    ObjectHandle Root(ObjectHandle actor) noexcept {
        auto root =
            world->With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
        return root ? root.Value() : ObjectHandle{};
    }

    template <class Call>
    bool On(ObjectHandle scene, Call&& call) noexcept {
        return world
            ->With<SceneComponent>(scene, [&](SceneComponent& value) noexcept { call(value); })
            .IsOk();
    }

    Vec3d LocationOf(ObjectHandle actor) noexcept {
        Vec3d location;
        CHECK(On(Root(actor),
                 [&](SceneComponent& value) noexcept { location = value.WorldLocation(); }));
        return location;
    }

    ObjectHandle ParentOf(ObjectHandle scene) noexcept {
        ObjectHandle parent;
        CHECK(On(scene, [&](SceneComponent& value) noexcept { parent = value.Parent(); }));
        return parent;
    }

    Result<void> Apply(ObjectHandle scene, const ReceivedPlacement& placement) noexcept {
        return world->With<SceneComponent>(scene, [&](SceneComponent& value) noexcept {
            return value.ApplyReceivedPlacement(placement);
        });
    }

    bool Frames(uint32 count) noexcept {
        bool complete = true;
        for (uint32 frame = 0; frame < count; ++frame) {
            complete = world->Tick(FrameSeconds).IsOk() && complete;
        }

        return complete;
    }

    static constexpr uint32 MaxTokens = 3;
    SystemAllocator system;
    test::NFailAllocator failing;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken tokens[MaxTokens];
    uint32 tokenCount = 0;
    UniquePtr<World> world;
    bool valid = false;
};

// 꺼낸 목록이 actor 하나뿐인지 본다. 월드 자리도 읽어 다음 부모의 이동이 적히게 한다.
struct Moves {
    explicit Moves(Fixture& fixture) noexcept : owner(fixture), list(fixture.system) {
    }

    // 이미 없어진 것도 나올 수 있다. 그것은 뺀다.
    usize Take() noexcept {
        Array<MovedActor> taken(owner.system);
        CHECK(owner.world->TakeMovedActors(taken));
        list.Clear();
        for (const MovedActor& moved : taken) {
            if (!owner.world->HasActor(moved.actor)) {
                continue;
            }

            CHECK(list.TryPushBack(moved));
            if (!owner.Root(moved.actor).IsNull()) {
                (void)owner.LocationOf(moved.actor);
            }
        }

        return list.Size();
    }

    bool Only(ObjectHandle actor, bool teleported = false) noexcept {
        return Take() == 1 && list[0].actor == actor && list[0].teleported == teleported;
    }

    Fixture& owner;
    Array<MovedActor> list;
};

// World 범주의 경고를 센다.
class WarningCounter final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        count += event.level == LogLevel::Warning && event.category == StringView("World") ? 1 : 0;
        return Result<void>::Success();
    }

    uint32 count = 0;
};

struct WarningLog {
    WarningLog() noexcept
        : logs(allocator, MakeConfig()), started(logs.Start() && logs.AddSink(counter)),
          installed(logs) {
        CHECK(started);
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Count() noexcept {
        (void)logs.Pump();
        return counter.count;
    }

    SystemAllocator allocator;
    WarningCounter counter;
    LogSystem logs;
    // 시작한 뒤에 설치한다.
    bool started;
    LogInstallScope installed;
};

} // namespace

// 배치를 쓰는 자리마다 한 번 적힌다.
TEST(WorldPlacement_EveryWriteIsTracked) {
    Fixture fixture;
    REQUIRE(fixture.valid);
    World& world = *fixture.world;
    Moves moves(fixture);
    const ObjectHandle actor = fixture.Spawn(At(1.0, 0.0, 0.0));
    const ObjectHandle parent = fixture.Spawn(At(100.0, 0.0, 0.0));
    const ObjectHandle untracked = fixture.Spawn();
    REQUIRE(!actor.IsNull() && !parent.IsNull() && !untracked.IsNull());
    const ObjectHandle root = fixture.Root(actor);
    const ObjectHandle parentRoot = fixture.Root(parent);
    CHECK(world.TrackActorTransform(ObjectHandle{}, ActorTransformTracking::Own).Error() ==
          ErrorCode::StaleHandle);
    REQUIRE(world.TrackActorTransform(actor, ActorTransformTracking::Own));
    CHECK(moves.Take() == 0);

    const auto marks = [&](auto&& write) noexcept {
        CHECK(fixture.On(root, write));
        CHECK(moves.Only(actor));
        CHECK(moves.Take() == 0);
    };
    marks([](SceneComponent& scene) noexcept {
        CHECK(scene.SetRelativeLocation(Vec3d(2.0, 0.0, 0.0)));
    });
    // 월드 행렬을 읽지 않아 이미 dirty여도 적는다.
    CHECK(fixture.On(root, [](SceneComponent& scene) noexcept {
        CHECK(scene.SetRelativeLocation(Vec3d(3.0, 0.0, 0.0)));
    }));
    CHECK(world.TakeMovedActors(moves.list) && moves.list.Size() == 1);
    marks([](SceneComponent& scene) noexcept {
        CHECK(scene.SetRelativeLocation(Vec3d(4.0, 0.0, 0.0)));
    });
    marks([](SceneComponent& scene) noexcept {
        CHECK(scene.SetRelativeRotation(Rotator<double>(0.0, 90.0, 0.0).ToQuaternion()));
    });
    marks([](SceneComponent& scene) noexcept {
        CHECK(scene.SetRelativeScale(Vec3d(2.0, 2.0, 2.0)));
    });
    marks([](SceneComponent& scene) noexcept {
        CHECK(scene.SetWorldLocationAndRotation(Vec3d(5.0, 0.0, 0.0), Quatd::Identity()));
    });
    marks([&](SceneComponent& scene) noexcept { CHECK(scene.AttachTo(parentRoot)); });
    marks([&](SceneComponent& scene) noexcept {
        CHECK(scene.AttachTo(parentRoot, AttachmentRules::KeepRelativeTransform(), "hand"));
    });
    marks([](SceneComponent& scene) noexcept { CHECK(scene.SetAbsolute(false, true, false)); });
    marks([](SceneComponent& scene) noexcept { CHECK(scene.Detach(AttachmentRule::KeepWorld)); });
    marks(
        [](SceneComponent& scene) noexcept { scene.SetComponentVelocity(Vec3d(10.0, 0.0, 0.0)); });
    // 같은 속도는 적지 않는다.
    CHECK(fixture.On(root, [](SceneComponent& scene) noexcept {
        scene.SetComponentVelocity(Vec3d(10.0, 0.0, 0.0));
    }));
    CHECK(moves.Take() == 0);

    // 추적하지 않는 것은 들지 않고, 끄면 남은 표시도 버린다.
    CHECK(fixture.On(fixture.Root(untracked), [](SceneComponent& scene) noexcept {
        CHECK(scene.SetRelativeLocation(Vec3d(1.0, 1.0, 1.0)));
    }));
    world.MarkActorMoved(untracked);
    CHECK(moves.Take() == 0);
    world.MarkActorMoved(actor);
    REQUIRE(world.TrackActorTransform(actor, ActorTransformTracking::None));
    CHECK(moves.Take() == 0);
}

// 제자리로 돌아온 묶은 이동도, 부모가 없어진 것도 적는다. 루트를 바꾸면 새 루트를 따라간다.
TEST(WorldPlacement_TrackingSurvivesScopesDestroysAndRootChanges) {
    Fixture fixture;
    REQUIRE(fixture.valid);
    World& world = *fixture.world;
    Moves moves(fixture);
    const ObjectHandle actor = fixture.Spawn(At(1.0, 0.0, 0.0));
    const ObjectHandle parent = fixture.Spawn(At(100.0, 0.0, 0.0));
    REQUIRE(!actor.IsNull() && !parent.IsNull());
    const ObjectHandle root = fixture.Root(actor);
    REQUIRE(world.TrackActorTransform(actor, ActorTransformTracking::Own));
    {
        const ScopedMovementUpdate scope(world, root);
        CHECK(fixture.On(root, [&](SceneComponent& scene) noexcept {
            CHECK(scene.AttachTo(fixture.Root(parent), AttachmentRules::KeepWorldTransform(),
                                 StringView()));
        }));
    }

    CHECK(moves.Only(actor));
    REQUIRE(world.DestroyActor(parent) && fixture.Frames(1));
    CHECK(fixture.ParentOf(root).IsNull());
    CHECK(moves.Only(actor));
    CHECK(NearVector(fixture.LocationOf(actor), Vec3d(1.0, 0.0, 0.0)));

    const ObjectHandle second = fixture.Add(actor, At(7.0, 0.0, 0.0));
    CHECK(moves.Take() == 0);
    REQUIRE(world.With<Actor>(
        actor, [&](Actor& value) noexcept { return value.SetRootComponent(second); }));
    CHECK(moves.Only(actor));
    CHECK(fixture.On(root, [](SceneComponent& scene) noexcept {
        CHECK(scene.SetRelativeLocation(Vec3d(9.0, 0.0, 0.0)));
    }));
    CHECK(moves.Take() == 0);
    CHECK(fixture.On(second, [](SceneComponent& scene) noexcept {
        CHECK(scene.SetRelativeLocation(Vec3d(8.0, 0.0, 0.0)));
    }));
    CHECK(moves.Only(actor));
    // 루트를 없애면 루트가 없는 것으로 나간다.
    REQUIRE(world.DestroyComponent(second) && fixture.Frames(1));
    CHECK(fixture.Root(actor).IsNull());
    CHECK(moves.Only(actor));
    // 없어진 Actor는 목록에서 빠진다.
    world.MarkActorMoved(actor);
    REQUIRE(world.DestroyActor(actor) && fixture.Frames(1));
    CHECK(moves.Take() == 0);
}

// 부모의 이동은 WithParent만 적고, 읽은 뒤마다 다시 적는다.
TEST(WorldPlacement_ParentMovesAreTrackedOnRequest) {
    Fixture fixture;
    REQUIRE(fixture.valid);
    World& world = *fixture.world;
    Moves moves(fixture);
    const ObjectHandle parent = fixture.Spawn();
    const ObjectHandle middle = fixture.Spawn();
    const ObjectHandle rider = fixture.Spawn(At(1.0, 0.0, 0.0));
    REQUIRE(!parent.IsNull() && !middle.IsNull() && !rider.IsNull());
    const auto attach = [&](ObjectHandle child, ObjectHandle target) noexcept {
        CHECK(fixture.On(fixture.Root(child), [&](SceneComponent& scene) noexcept {
            CHECK(scene.AttachTo(fixture.Root(target)));
        }));
    };
    attach(middle, parent);
    attach(rider, middle);
    double x = 0.0;
    const auto shove = [&]() noexcept {
        x += 1.0;
        CHECK(fixture.On(fixture.Root(parent), [&](SceneComponent& scene) noexcept {
            CHECK(scene.SetRelativeLocation(Vec3d(x, 0.0, 0.0)));
        }));
    };
    REQUIRE(world.TrackActorTransform(rider, ActorTransformTracking::Own));
    (void)fixture.LocationOf(rider);
    shove();
    CHECK(moves.Take() == 0);
    REQUIRE(world.TrackActorTransform(rider, ActorTransformTracking::WithParent));
    (void)fixture.LocationOf(rider);
    for (uint32 round = 0; round < 3; ++round) {
        shove();
        shove();
        CHECK(moves.Only(rider));
    }

    CHECK(NearVector(fixture.LocationOf(rider), Vec3d(x + 1.0, 0.0, 0.0)));
}

// 부모가 움직인 것과 스스로 움직인 것을 가른다. 한 패스에 섞이면 모두 남고, 되돌려 적어도 같다.
TEST(WorldPlacement_OwnMovesAreToldApart) {
    Fixture fixture;
    REQUIRE(fixture.valid);
    World& world = *fixture.world;
    Moves moves(fixture);
    const ObjectHandle parent = fixture.Spawn();
    const ObjectHandle rider = fixture.Spawn(At(1.0, 0.0, 0.0));
    REQUIRE((!parent.IsNull() && !rider.IsNull()));
    CHECK(fixture.On(fixture.Root(rider), [&](SceneComponent& scene) noexcept {
        CHECK(scene.AttachTo(fixture.Root(parent)));
    }));
    REQUIRE(world.TrackActorTransform(rider, ActorTransformTracking::WithParent));
    (void)fixture.LocationOf(rider);
    double x = 0.0;
    const auto shove = [&](ObjectHandle actor, bool teleports) noexcept {
        x += 1.0;
        CHECK(world.With<Actor>(actor, [&](Actor& value) noexcept {
            const Vec3d place(x, 0.0, 0.0);
            CHECK((teleports ? static_cast<bool>(value.TeleportTo(place, Quatd::Identity()))
                             : fixture.On(fixture.Root(actor), [&](SceneComponent& scene) noexcept {
                                   CHECK(scene.SetRelativeLocation(place));
                               })));
        }));
    };
    const auto is = [&](bool teleported, bool ownMoved, bool ownTeleported) noexcept {
        return moves.Only(rider, teleported) && moves.list[0].ownMoved == ownMoved &&
               moves.list[0].ownTeleported == ownTeleported;
    };
    shove(parent, false);
    CHECK(is(false, false, false));
    shove(parent, true);
    CHECK(is(true, false, false));
    shove(rider, false);
    CHECK(is(false, true, false));
    shove(rider, true);
    CHECK(is(true, true, true));
    shove(parent, true);
    shove(rider, false);
    CHECK(is(true, true, false));

    // 한 프레임에 보통 이동과 순간이동이 이어진다. 그사이에 자리를 읽은 것이 없다.
    shove(parent, false);
    shove(parent, true);
    CHECK(is(true, false, false));
    shove(parent, true);
    shove(parent, false);
    CHECK(is(true, false, false));

    // 이동을 묶는 동안에는 통지도 미루므로 자손의 자리를 다시 셈하는 것이 없다.
    {
        const ScopedMovementUpdate scope(world, fixture.Root(parent));
        shove(parent, false);
        shove(parent, true);
    }

    CHECK(is(true, false, false));

    // 받은 자리로 옮기는 길은 자손의 자리를 읽지 않는다. 자손은 앞의 이동으로 이미 적혀 있다.
    {
        const ScopedMovementUpdate scope(world, fixture.Root(parent));
        shove(parent, false);
        x += 1.0;
        CHECK(fixture.On(fixture.Root(parent), [&](SceneComponent& scene) noexcept {
            CHECK(scene.ApplyReceivedPlacement({.transform = At(x, 0.0, 0.0), .teleport = true}));
        }));
    }

    CHECK(is(true, false, false));

    // 꺼낸 것을 되돌려 적으면 그사이의 것과 합쳐진다.
    shove(parent, true);
    REQUIRE(is(true, false, false));
    world.MarkActorMoved(moves.list[0]);
    CHECK(is(true, false, false));
    world.MarkActorMoved(moves.list[0]);
    shove(rider, false);
    CHECK(is(true, true, false));
    world.MarkActorMoved(rider);
    CHECK(is(false, true, false));
    world.MarkActorMoved(rider, true);
    CHECK(is(true, true, true));

    // 순간이동만 먼저 읽으면 이동은 남는다.
    shove(parent, true);
    MovedActor taken = world.TakeActorTeleport(rider);
    CHECK((taken.actor == rider && taken.teleported && !taken.ownTeleported));
    CHECK(is(false, false, false));
    shove(rider, true);
    taken = world.TakeActorTeleport(rider);
    CHECK((taken.teleported && taken.ownTeleported));
    taken = world.TakeActorTeleport(rider);
    CHECK((!taken.teleported && !taken.ownTeleported));
    CHECK(is(false, true, false));
    taken = world.TakeActorTeleport(ObjectHandle{});
    CHECK((!taken.teleported && !taken.ownTeleported));

    // 끄면 모두 지운다.
    shove(rider, true);
    REQUIRE(world.TrackActorTransform(rider, ActorTransformTracking::None));
    REQUIRE(world.TrackActorTransform(rider, ActorTransformTracking::WithParent));
    (void)fixture.LocationOf(rider);
    shove(parent, false);
    CHECK(is(false, false, false));
}

// 자리나 속도만 바뀐 것과, 붙은 곳에서 구한 것을 다시 구해야 하는 것을 가른다. 섞이면 뒤의 것이다.
TEST(WorldPlacement_RelinkedMovesAreToldApart) {
    Fixture fixture;
    REQUIRE(fixture.valid);
    World& world = *fixture.world;
    Moves moves(fixture);
    const ObjectHandle parent = fixture.Spawn();
    const ObjectHandle rider = fixture.Spawn();
    REQUIRE((!parent.IsNull() && !rider.IsNull()));
    REQUIRE(world.TrackActorTransform(rider, ActorTransformTracking::WithParent));
    (void)fixture.LocationOf(rider);
    double x = 0.0;
    const auto move = [&](ObjectHandle actor) noexcept {
        x += 1.0;
        CHECK(fixture.On(fixture.Root(actor), [&](SceneComponent& scene) noexcept {
            CHECK(scene.SetRelativeLocation(Vec3d(x, 0.0, 0.0)));
        }));
    };
    const auto accelerate = [&]() noexcept {
        x += 1.0;
        CHECK(fixture.On(fixture.Root(rider), [&](SceneComponent& scene) noexcept {
            scene.SetComponentVelocity(Vec3d(x, 0.0, 0.0));
        }));
    };
    const auto attach = [&]() noexcept {
        CHECK(fixture.On(fixture.Root(rider), [&](SceneComponent& scene) noexcept {
            CHECK(scene.AttachTo(fixture.Root(parent)));
        }));
    };
    const auto detach = [&]() noexcept {
        CHECK(fixture.On(fixture.Root(rider),
                         [](SceneComponent& scene) noexcept { CHECK(scene.Detach()); }));
    };
    const auto is = [&](bool relinked) noexcept {
        return moves.Only(rider) && moves.list[0].isRelinked == relinked;
    };
    move(rider);
    CHECK(is(false));
    accelerate();
    CHECK(is(false));
    move(rider);
    accelerate();
    move(rider);
    CHECK(is(false));

    // handle로 적은 것이 앞이든 뒤이든 섞이면 아니다. 다음 것은 다시 처음부터 본다.
    world.MarkActorMoved(rider);
    CHECK(is(true));
    move(rider);
    world.MarkActorMoved(rider);
    CHECK(is(true));
    world.MarkActorMoved(rider);
    move(rider);
    CHECK(is(true));
    move(rider);
    REQUIRE(is(false));

    // 꺼낸 것을 되돌려 적으면 그대로다.
    world.MarkActorMoved(moves.list[0]);
    CHECK(is(false));
    world.MarkActorMoved(moves.list[0]);
    accelerate();
    CHECK(is(false));

    move(rider);
    attach();
    CHECK(is(true));
    move(rider);
    CHECK(is(false));
    accelerate();
    CHECK(is(false));
    move(parent);
    CHECK((is(false) && !moves.list[0].ownMoved));

    // 같은 부모의 다른 socket으로 옮기고, 절대 플래그를 쓴다.
    CHECK(fixture.On(fixture.Root(rider), [&](SceneComponent& scene) noexcept {
        CHECK(
            scene.AttachTo(fixture.Root(parent), AttachmentRules::KeepRelativeTransform(), "Hand"));
    }));
    CHECK(is(true));
    CHECK(fixture.On(fixture.Root(rider), [&](SceneComponent& scene) noexcept {
        CHECK(scene.SetAbsolute(false, true, false));
    }));
    CHECK(is(true));
    move(parent);
    CHECK(is(false));

    // 부모 쪽의 절대 플래그도 붙은 것이 무엇을 따라가는지를 바꾼다.
    CHECK(fixture.On(fixture.Root(parent), [&](SceneComponent& scene) noexcept {
        CHECK(scene.SetAbsolute(true, false, false));
    }));
    CHECK(is(true));

    detach();
    CHECK(is(true));
    attach();
    CHECK(is(true));
    move(parent);
    detach();
    CHECK(is(true));

    // 붙였다 뗀 것이 한 번에 나와도 그렇다.
    attach();
    detach();
    CHECK(is(true));

    // 부모가 없어져 떨어진 것도 뗀 것이고, 루트를 바꾼 것도 그렇다.
    attach();
    CHECK(is(true));
    REQUIRE(world.DestroyActor(parent) && fixture.Frames(1));
    CHECK(fixture.ParentOf(fixture.Root(rider)).IsNull());
    CHECK(is(true));
    const ObjectHandle second = fixture.Add(rider, At(7.0, 0.0, 0.0));
    move(rider);
    REQUIRE(world.With<Actor>(
        rider, [&](Actor& value) noexcept { return value.SetRootComponent(second); }));
    CHECK(is(true));
    move(rider);
    CHECK(is(false));

    // 끄면 지운다.
    world.MarkActorMoved(rider);
    REQUIRE(world.TrackActorTransform(rider, ActorTransformTracking::None));
    REQUIRE(world.TrackActorTransform(rider, ActorTransformTracking::Own));
    move(rider);
    CHECK(is(false));
}

// 장부가 아니라 목록에 적는다. 껐다 켜거나, 다른 것이 앞에 있거나, 앞에 꺼낸 자리를 다른 것이
// 쓰고 있어도 저마다의 것이 섞이지 않는다. 적은 횟수와 파괴 요청은 센다.
TEST(WorldPlacement_EntriesBelongToTheirActor) {
    Fixture fixture;
    REQUIRE(fixture.valid);
    World& world = *fixture.world;
    Moves moves(fixture);
    ObjectHandle actors[3];
    for (ObjectHandle& actor : actors) {
        actor = fixture.Spawn();
        REQUIRE(!actor.IsNull());
        REQUIRE(world.TrackActorTransform(actor, ActorTransformTracking::Own));
    }

    const auto nudge = [&](ObjectHandle actor) noexcept {
        world.MarkActorMoved(MovedActor{.actor = actor, .ownMoved = true});
    };
    // 첫 꺼내기에서 [0]은 0번 자리였다. 다음에는 [1]이 그 자리에 있다.
    nudge(actors[0]);
    CHECK((moves.Take() == 1 && moves.list[0].actor == actors[0]));
    nudge(actors[1]);
    world.MarkActorMoved(actors[0], true);
    REQUIRE(moves.Take() == 2);
    CHECK((moves.list[0].actor == actors[1] && !moves.list[0].teleported));
    CHECK((moves.list[1].actor == actors[0] && moves.list[1].ownTeleported));

    // 끈 것은 나오지 않는다. 다시 켜고 적은 것은 앞의 것과 합치지 않는다.
    world.MarkActorMoved(actors[2], true);
    nudge(actors[1]);
    REQUIRE(world.TrackActorTransform(actors[2], ActorTransformTracking::None));
    REQUIRE(world.TrackActorTransform(actors[2], ActorTransformTracking::Own));
    CHECK(!world.TakeActorTeleport(actors[2]).teleported);
    nudge(actors[2]);
    REQUIRE(moves.Take() == 2);
    CHECK((moves.list[0].actor == actors[1] && moves.list[1].actor == actors[2]));
    CHECK((!moves.list[1].teleported && !moves.list[1].isRelinked));

    REQUIRE(moves.Take() == 0);
    const uint64 before = world.MoveMarks();
    nudge(actors[0]);
    nudge(actors[0]);
    CHECK(world.MoveMarks() == before + 2);
    world.MarkActorMoved(ObjectHandle{});
    CHECK(world.MoveMarks() == before + 2);
    REQUIRE(world.DestroyActor(actors[1]));
    CHECK(world.MoveMarks() > before + 2);
}

// 루트가 자기 Actor의 다른 component에 붙은 것도 그 component가 다시 붙으면 다시 정해야 한다.
TEST(WorldPlacement_RootsUnderTheirOwnComponentsAreRelinked) {
    Fixture fixture;
    REQUIRE(fixture.valid);
    World& world = *fixture.world;
    Moves moves(fixture);
    const ObjectHandle base = fixture.Spawn();
    const ObjectHandle actor = fixture.Spawn();
    REQUIRE((!base.IsNull() && !actor.IsNull()));
    const ObjectHandle mount = fixture.Add(actor, At(5.0, 0.0, 0.0));
    CHECK(fixture.On(mount, [](SceneComponent& scene) noexcept { CHECK(scene.Detach()); }));
    CHECK(fixture.On(fixture.Root(actor),
                     [&](SceneComponent& scene) noexcept { CHECK(scene.AttachTo(mount)); }));
    REQUIRE(world.TrackActorTransform(actor, ActorTransformTracking::Own));
    CHECK(moves.Take() == 0);
    CHECK(fixture.On(
        mount, [&](SceneComponent& scene) noexcept { CHECK(scene.AttachTo(fixture.Root(base))); }));
    CHECK((moves.Only(actor) && moves.list[0].isRelinked));
}

// 목록에 넣을 메모리가 없어도 순간이동까지 남는다. 꺼낼 메모리가 없으면 그대로 있다.
TEST(WorldPlacement_MarksSurviveMemoryFailure) {
    Fixture fixture;
    REQUIRE(fixture.valid);
    World& world = *fixture.world;
    constexpr uint32 Count = 40;
    ObjectHandle actors[Count];
    for (ObjectHandle& actor : actors) {
        actor = fixture.Spawn();
        REQUIRE(!actor.IsNull());
        REQUIRE(world.TrackActorTransform(actor, ActorTransformTracking::Own));
    }

    fixture.failing.FailFromAttempt(1);
    for (uint32 index = 0; index < Count; ++index) {
        world.MarkActorMoved(MovedActor{
            .actor = actors[index], .teleported = index % 2 == 1, .ownTeleported = index % 4 == 1});
        world.MarkActorMoved(MovedActor{.actor = actors[index], .ownMoved = index % 3 == 0});
    }

    Array<MovedActor> starved(fixture.failing);
    CHECK(world.TakeMovedActors(starved).Error() == ErrorCode::OutOfMemory);
    fixture.failing.DisableFailure();
    Array<MovedActor> moved(fixture.system);
    REQUIRE(world.TakeMovedActors(moved));
    REQUIRE(moved.Size() == Count);
    for (uint32 index = 0; index < Count; ++index) {
        uint32 found = 0;
        for (const MovedActor& entry : moved) {
            found += entry.actor == actors[index] && entry.teleported == (index % 2 == 1) &&
                             entry.ownTeleported == (index % 4 == 1) &&
                             entry.ownMoved == (index % 3 == 0)
                         ? 1
                         : 0;
        }

        CHECK(found == 1);
    }

    REQUIRE(world.TakeMovedActors(moved));
    CHECK(moved.IsEmpty());

    // 장부에 적힌 것도 끄면 지워진다. 뒤의 것일수록 목록에 자리가 없었다.
    fixture.failing.FailFromAttempt(1);
    for (const ObjectHandle actor : actors) {
        world.MarkActorMoved(actor, true);
    }

    CHECK(fixture.failing.Attempts() != 0);
    fixture.failing.DisableFailure();
    for (uint32 index = 1; index < Count; ++index) {
        REQUIRE(world.TrackActorTransform(actors[index], ActorTransformTracking::None));
        REQUIRE(world.TrackActorTransform(actors[index], ActorTransformTracking::Own));
        CHECK(!world.TakeActorTeleport(actors[index]).teleported);
    }

    REQUIRE(world.TakeMovedActors(moved));
    CHECK((moved.Size() == 1 && moved[0].actor == actors[0]));
}

// 처음 위치는 루트가 언제 생겨도 월드 값 그대로다.
TEST(WorldPlacement_SpawnTransformReachesEveryRoot) {
    for (const RootSource source : {RootSource::Before, RootSource::Registering,
                                    RootSource::Registered, RootSource::OnAwake}) {
        Fixture fixture;
        REQUIRE(fixture.valid);
        World& world = *fixture.world;
        g_spawn.source = source;
        const Transform place(Rotator<double>(0.0, 90.0, 0.0).ToQuaternion(),
                              Vec3d(10.0, 20.0, 30.0), Vec3d(2.0, 2.0, 2.0));
        auto actor = world.SpawnActorDeferred<LateRootActor>();
        REQUIRE(actor);
        if (source == RootSource::Before) {
            // 루트의 상대 값을 곱하지 않는다.
            const ObjectHandle root = fixture.Add(actor.Value(), At(500.0, 0.0, 0.0));
            REQUIRE(world.With<Actor>(actor.Value(), [&](Actor& value) noexcept {
                return value.SetRootComponent(root);
            }));
        } else if (source == RootSource::Registering) {
            REQUIRE(world.AddComponent<RootMaker>(actor.Value()));
        }

        Transform broken = place;
        broken.rotation = Quatd(0.0, 0.0, 0.0, 0.0);
        CHECK(world.SetSpawnTransform(actor.Value(), broken).Error() == ErrorCode::InvalidArgument);
        CHECK(world.SetSpawnTransform(ObjectHandle{}, place).Error() == ErrorCode::StaleHandle);
        REQUIRE(world.SetSpawnTransform(actor.Value(), place));
        REQUIRE(world.FinishSpawning(actor.Value()));
        CHECK(NearVector(fixture.LocationOf(actor.Value()), place.translation));
        CHECK(fixture.On(fixture.Root(actor.Value()), [&](SceneComponent& scene) noexcept {
            CHECK(NearVector(scene.WorldTransformOrComponents().scale, place.scale));
        }));
        if (source == RootSource::Before || source == RootSource::Registering) {
            CHECK(NearVector(g_spawn.atRegister, place.translation));
            CHECK(NearVector(g_spawn.atAwake, place.translation));
        }

        CHECK(world.SetSpawnTransform(actor.Value(), place).Error() == ErrorCode::InvalidArgument);
    }
}

// 받은 배치는 통지 한 번으로 쓰이고, 같은 것은 쓰지 않는다. Static도 옮긴다.
TEST(WorldPlacement_ReceivedPlacementIsOneWrite) {
    Fixture fixture;
    REQUIRE(fixture.valid);
    World& world = *fixture.world;
    const ObjectHandle actor = fixture.Spawn(At(1.0, 0.0, 0.0), true);
    const ObjectHandle parent = fixture.Spawn(At(100.0, 0.0, 0.0));
    REQUIRE(!actor.IsNull() && !parent.IsNull());
    const ObjectHandle root = fixture.Root(actor);
    const ObjectHandle parentRoot = fixture.Root(parent);
    const auto applied = [&](const ReceivedPlacement& placement) noexcept {
        CountingScene::updates = 0;
        CHECK(fixture.Apply(root, placement));
        return CountingScene::updates;
    };
    ReceivedPlacement placement;
    placement.parent = parentRoot;
    placement.socket = "hand";
    placement.transform = At(5.0, 0.0, 0.0);
    CHECK(applied(placement) == 1);
    CHECK(applied(placement) == 0);
    CHECK(fixture.ParentOf(root) == parentRoot);
    CHECK(fixture.On(root, [](SceneComponent& scene) noexcept {
        CHECK(scene.AttachSocketName() == StringView("hand"));
    }));
    CHECK(NearVector(fixture.LocationOf(actor), Vec3d(105.0, 0.0, 0.0)));
    placement.socket = {};
    CHECK(applied(placement) == 1);
    placement.absoluteLocation = true;
    CHECK(applied(placement) == 1);
    CHECK(NearVector(fixture.LocationOf(actor), Vec3d(5.0, 0.0, 0.0)));

    // 떼며 월드 값을 쓴다.
    CHECK(fixture.On(root, [](SceneComponent& scene) noexcept {
        scene.SetMobility(ComponentMobility::Static);
    }));
    ReceivedPlacement free;
    free.transform = At(-3.0, 0.0, 0.0);
    CHECK(applied(free) == 1);
    CHECK(fixture.ParentOf(root).IsNull());
    CHECK(NearVector(fixture.LocationOf(actor), Vec3d(-3.0, 0.0, 0.0)));

    // 실패하면 바뀌지 않는다.
    ReceivedPlacement bad = free;
    bad.transform.translation.x = 9.0;
    bad.parent = root;
    CHECK(fixture.Apply(root, bad).Error() == ErrorCode::InvalidArgument);
    CHECK(fixture.On(parentRoot,
                     [&](SceneComponent& scene) noexcept { CHECK(scene.AttachTo(root)); }));
    bad.parent = parentRoot;
    CHECK(fixture.Apply(root, bad).Error() == ErrorCode::InvalidArgument);
    bad.parent = ObjectHandle{0x7ffffffe, 5, 1};
    CHECK(!fixture.Apply(root, bad));
    bad.parent = {};
    bad.transform.rotation = Quatd(0.0, 0.0, 0.0, 0.0);
    CHECK(fixture.Apply(root, bad).Error() == ErrorCode::InvalidArgument);
    CHECK(fixture.ParentOf(root).IsNull());
    CHECK(NearVector(fixture.LocationOf(actor), Vec3d(-3.0, 0.0, 0.0)));

    // 제자리에서 떼기는 Static도 된다. 부모가 없으면 할 일이 없다.
    const Vec3d rider = fixture.LocationOf(parent);
    CHECK(fixture.On(parentRoot, [](SceneComponent& scene) noexcept {
        scene.SetMobility(ComponentMobility::Static);
        scene.DetachInPlace();
        scene.DetachInPlace();
    }));
    CHECK(fixture.ParentOf(parentRoot).IsNull());
    CHECK(NearVector(fixture.LocationOf(parent), rider));
    REQUIRE(world.Shutdown());
}

// 받은 절대 플래그가 바뀌면 자기와 아래에 붙은 것이 모두 다시 붙은 것이다. 자리만 바뀐 것은 아니다.
TEST(WorldPlacement_ReceivedFlagsRelinkWhatIsBelow) {
    Fixture fixture;
    REQUIRE(fixture.valid);
    World& world = *fixture.world;
    Moves moves(fixture);
    const ObjectHandle actor = fixture.Spawn(At(1.0, 0.0, 0.0), true);
    const ObjectHandle parent = fixture.Spawn(At(100.0, 0.0, 0.0));
    const ObjectHandle below = fixture.Spawn();
    REQUIRE((!actor.IsNull() && !parent.IsNull() && !below.IsNull()));
    const ObjectHandle root = fixture.Root(actor);
    ReceivedPlacement placement;
    placement.parent = fixture.Root(parent);
    placement.transform = At(5.0, 0.0, 0.0);
    CHECK(fixture.Apply(root, placement));
    CHECK(fixture.On(fixture.Root(below),
                     [&](SceneComponent& scene) noexcept { CHECK(scene.AttachTo(root)); }));
    for (const ObjectHandle tracked : {actor, below}) {
        REQUIRE(world.TrackActorTransform(tracked, ActorTransformTracking::Own));
    }

    (void)moves.Take();
    placement.transform = At(6.0, 0.0, 0.0);
    CHECK(fixture.Apply(root, placement));
    CHECK((moves.Only(actor) && !moves.list[0].isRelinked));
    placement.absoluteLocation = true;
    CHECK(fixture.Apply(root, placement));
    REQUIRE(moves.Take() == 2);
    CHECK((moves.list[0].isRelinked && moves.list[1].isRelinked));
    REQUIRE(world.Shutdown());
}

// 붙일 메모리가 없으면 앞의 배치 그대로다.
TEST(WorldPlacement_ReceivedPlacementFailsWhole) {
    uint64 attempts = 1;
    uint32 failures = 0;
    for (uint64 failed = 0; failed <= attempts; ++failed) {
        Fixture fixture;
        REQUIRE(fixture.valid);
        const ObjectHandle actor = fixture.Spawn(At(1.0, 0.0, 0.0), true);
        const ObjectHandle parent = fixture.Spawn(At(100.0, 0.0, 0.0));
        REQUIRE(!actor.IsNull() && !parent.IsNull());
        ReceivedPlacement placement;
        placement.parent = fixture.Root(parent);
        placement.socket = "a socket name that does not fit in the inline buffer of a string";
        placement.transform = At(5.0, 0.0, 0.0);
        // 0번은 실패 없이 돌며 할당 수를 센다.
        fixture.failing.FailOnAttempt(failed);
        const auto done = fixture.Apply(fixture.Root(actor), placement);
        if (failed == 0) {
            attempts = fixture.failing.Attempts();
        }

        fixture.failing.DisableFailure();
        failures += done ? 0 : 1;
        CHECK(done || done.Error() == ErrorCode::OutOfMemory);
        CHECK(fixture.ParentOf(fixture.Root(actor)) ==
              (done ? fixture.Root(parent) : ObjectHandle{}));
        CHECK(NearVector(fixture.LocationOf(actor), Vec3d(done ? 105.0 : 1.0, 0.0, 0.0)));
        // 다시 하면 된다.
        CHECK(fixture.Apply(fixture.Root(actor), placement));
        CHECK(NearVector(fixture.LocationOf(actor), Vec3d(105.0, 0.0, 0.0)));
    }

    CHECK(failures > 0);
}

// 서버가 옮기는 것은 받은 Actor뿐이고, 루트를 바꾸거나 놓으면 따라 바뀐다.
TEST(WorldPlacement_MovedByServerFollowsTheRoot) {
    Fixture fixture;
    REQUIRE(fixture.valid);
    World& world = *fixture.world;
    const ObjectHandle local = fixture.Spawn();
    const ObjectHandle actor = fixture.Spawn(At(1.0, 0.0, 0.0), true);
    REQUIRE(!local.IsNull() && !actor.IsNull());
    const auto held = [&](ObjectHandle scene) noexcept {
        bool moved = false;
        CHECK(fixture.On(scene,
                         [&](SceneComponent& value) noexcept { moved = value.IsMovedByServer(); }));
        return moved;
    };
    CHECK(world.SetActorMovedByServer(local, true).Error() == ErrorCode::InvalidArgument);
    CHECK(world.SetActorMovedByServer(ObjectHandle{}, true).Error() == ErrorCode::StaleHandle);
    const ObjectHandle root = fixture.Root(actor);
    CHECK(world.IsActorMovedByServer(actor) && held(root) && !held(fixture.Root(local)));

    Array<ObjectHandle> rerooted(fixture.system);
    REQUIRE(world.TakeRerootedActors(rerooted));
    const ObjectHandle second = fixture.Add(actor, At(7.0, 0.0, 0.0));
    const auto setRoot = [&](ObjectHandle owner, ObjectHandle next) noexcept {
        CHECK(world.With<Actor>(
            owner, [&](Actor& value) noexcept { return value.SetRootComponent(next); }));
    };
    setRoot(actor, second);
    CHECK(!held(root) && held(second));
    setRoot(actor, root);
    CHECK(held(root) && !held(second));
    // 루트가 바뀌면 옛 루트와 새 루트에 붙은 것도 다시 읽는다.
    const ObjectHandle rider = fixture.Spawn();
    const ObjectHandle other = fixture.Spawn();
    const ObjectHandle next = fixture.Add(local, At(1.0, 0.0, 0.0));
    REQUIRE(world.TrackActorTransform(rider, ActorTransformTracking::Own));
    REQUIRE(world.TrackActorTransform(other, ActorTransformTracking::Own));
    const auto attach = [&](ObjectHandle child, ObjectHandle parent) noexcept {
        CHECK(fixture.On(fixture.Root(child), [&](SceneComponent& scene) noexcept {
            CHECK(scene.AttachTo(parent, AttachmentRules::KeepRelativeTransform()));
        }));
    };
    attach(rider, fixture.Root(local));
    attach(other, next);
    Array<MovedActor> marked(fixture.system);
    REQUIRE(world.TakeMovedActors(marked));
    setRoot(local, next);
    REQUIRE(world.TakeMovedActors(marked));
    CHECK(marked.Size() == 2);
    REQUIRE(world.TakeRerootedActors(rerooted));
    CHECK(rerooted.Size() == 1 && rerooted[0] == actor);
    REQUIRE(world.TakeRerootedActors(rerooted));
    CHECK(rerooted.IsEmpty());
    // 목록에 넣지 못해도 꺼낸다.
    fixture.failing.FailFromAttempt(1);
    setRoot(actor, second);
    fixture.failing.DisableFailure();
    REQUIRE(world.TakeRerootedActors(rerooted));
    CHECK(rerooted.Size() == 1 && rerooted[0] == actor);

    REQUIRE(world.ReleaseReceivedActor(actor));
    CHECK(!world.IsActorMovedByServer(actor) && !held(second));
    CHECK(world.SetActorMovedByServer(actor, true).Error() == ErrorCode::InvalidArgument);
    CHECK(world.SetActorMovedByServer(actor, false));
}

// 받은 속도는 루트와 이동 component에 가고, 놓으면 그 속도로 이어 간다.
TEST(WorldPlacement_MovementWaitsForTheServer) {
    Fixture fixture;
    REQUIRE(fixture.valid);
    World& world = *fixture.world;
    const Vec3d start(1.0, 2.0, 3.0);
    ObjectHandle projectile;
    const ObjectHandle actor =
        fixture.Spawn(At(start.x, start.y, start.z), true, [&](ObjectHandle owner) noexcept {
            auto added = world.AddComponent<ProjectileMovementComponent>(owner);
            CHECK(added && world.With<ProjectileMovementComponent>(
                               added.Value(), [](ProjectileMovementComponent& movement) noexcept {
                                   movement.SetRotationFollowsVelocity(true);
                                   CHECK(movement.SetProjectileGravityScale(0.0));
                                   CHECK(movement.SetVelocity(Vec3d(0.0, 600.0, 0.0)));
                               }));
            projectile = added ? added.Value() : ObjectHandle{};
        });
    REQUIRE(!actor.IsNull() && !projectile.IsNull());
    const ObjectHandle root = fixture.Root(actor);
    REQUIRE(fixture.Frames(3));
    CHECK(NearVector(fixture.LocationOf(actor), start));
    CHECK(fixture.On(root, [](SceneComponent& scene) noexcept {
        CHECK(NearVector(scene.WorldQuaternion().RotateVector(Vec3d(1.0, 0.0, 0.0)),
                         Vec3d(1.0, 0.0, 0.0)));
    }));

    const Vec3d velocity(120.0, 0.0, 0.0);
    world.SetReceivedVelocity(actor, velocity);
    CHECK(world.With<ProjectileMovementComponent>(
        projectile, [&](ProjectileMovementComponent& movement) noexcept {
            CHECK(movement.IsUpdatedMovedByServer() && movement.ShouldSkipUpdate());
            CHECK(NearVector(movement.Velocity(), velocity));
            // 이동 함수는 옮기지 않고 막힘 없음을 돌려준다.
            HitResult hit;
            hit.blockingHit = true;
            auto moved = movement.MoveUpdatedComponent(Vec3d(50.0, 0.0, 0.0), Quatd::Identity(),
                                                       true, &hit, TeleportMode::None);
            CHECK(moved && !moved.Value() && !hit.blockingHit);
            CHECK(NearVector(hit.traceStart, start) && NearVector(hit.traceEnd, start));
            // 멈춰도 받은 속도를 덮지 않는다.
            movement.StopMovementImmediately();
            CHECK(movement.SetVelocity(velocity));
        }));
    CHECK(NearVector(fixture.LocationOf(actor), start));
    CHECK(fixture.On(root, [&](SceneComponent& scene) noexcept {
        CHECK(NearVector(scene.ComponentVelocity(), velocity));
    }));

    REQUIRE(world.ReleaseReceivedActor(actor));
    REQUIRE(fixture.Frames(6));
    CHECK(fixture.LocationOf(actor).x > start.x + 1.0);
}

// 시작할 때 옮기는 이동 component도 서버의 자리를 둔다.
TEST(WorldPlacement_StartingMovementKeepsTheServerPlace) {
    for (const bool received : {true, false}) {
        Fixture fixture;
        REQUIRE(fixture.valid);
        World& world = *fixture.world;
        const Vec3d start(10.0, 0.0, 300.0);
        // 꼭대기에 멈춘 승강기다. 경로의 처음은 바닥이다.
        const ObjectHandle lift = fixture.Spawn(
            At(start.x, start.y, start.z), received, [&](ObjectHandle owner) noexcept {
                auto path = world.AddComponent<PathMoverComponent>(owner);
                CHECK(path && world.With<PathMoverComponent>(
                                  path.Value(), [](PathMoverComponent& mover) noexcept {
                                      CHECK(mover.SetDuration(1.0f));
                                      CHECK(mover.AddControlPoint(Vec3d(0.0, 0.0, 0.0), false));
                                      CHECK(mover.AddControlPoint(Vec3d(0.0, 0.0, 300.0), false));
                                  }));
            });
        // 평면에 맞추는 이동 component다.
        const ObjectHandle snapped = fixture.Spawn(
            At(start.x, start.y, start.z), received, [&](ObjectHandle owner) noexcept {
                auto turning = world.AddComponent<RotatingMovementComponent>(owner);
                CHECK(turning &&
                      world.With<RotatingMovementComponent>(
                          turning.Value(), [](RotatingMovementComponent& movement) noexcept {
                              movement.SetConstrainToPlane(true);
                              CHECK(movement.SetPlaneConstraintAxisSetting(PlaneConstraintAxis::Z));
                              movement.SetSnapToPlaneAtStart(true);
                          }));
            });
        REQUIRE(!lift.IsNull() && !snapped.IsNull());
        REQUIRE(fixture.Frames(3));
        CHECK(NearVector(fixture.LocationOf(lift), start) == received);
        CHECK(NearVector(fixture.LocationOf(snapped), start) == received);
    }
}

// 서버가 옮기던 이동 component는 놓으면 있는 자리에서 잇는다. 시작한 자리로 튀지 않는다.
TEST(WorldPlacement_ReleasedMoversContinueFromTheirPlace) {
    constexpr double Height = 300.0;
    for (const bool relative : {true, false}) {
        for (const bool heldAtStart : {true, false}) {
            Fixture fixture;
            REQUIRE(fixture.valid);
            World& world = *fixture.world;
            const ObjectHandle lift =
                fixture.Spawn(Transform::Identity(), true, [&](ObjectHandle owner) noexcept {
                    auto path = world.AddComponent<PathMoverComponent>(owner);
                    CHECK(path &&
                          world.With<PathMoverComponent>(
                              path.Value(), [&](PathMoverComponent& mover) noexcept {
                                  CHECK(mover.SetDuration(1.0f));
                                  CHECK(mover.AddControlPoint(Vec3d(), relative));
                                  CHECK(mover.AddControlPoint(Vec3d(0.0, 0.0, Height), relative));
                              }));
                });
            REQUIRE(!lift.IsNull());
            if (!heldAtStart) {
                // 시작한 뒤에 서버가 옮기기 시작한다.
                REQUIRE(world.SetActorMovedByServer(lift, false));
                REQUIRE(fixture.Frames(3));
                REQUIRE(world.SetActorMovedByServer(lift, true));
            }

            REQUIRE(fixture.Frames(2));
            const Vec3d place(0.0, 0.0, 200.0);
            CHECK(fixture.Apply(fixture.Root(lift), {.transform = At(0.0, 0.0, place.z)}));
            REQUIRE(fixture.Frames(2));
            CHECK(NearVector(fixture.LocationOf(lift), place));
            REQUIRE(world.ReleaseReceivedActor(lift));
            REQUIRE(fixture.Frames(1));
            const Vec3d next = fixture.LocationOf(lift);
            CHECK(fabs(next.z - (place.z + Height * FrameSeconds)) < 0.1);
            // 절대 점은 경로의 끝에서, 상대 점은 놓인 자리부터 온 길이를 가서 멈춘다.
            REQUIRE(fixture.Frames(90));
            CHECK(fabs(fixture.LocationOf(lift).z - (relative ? place.z + Height : Height)) < 0.1);
        }
    }
}

// 놓기나 루트 바꾸기의 통지 안에서 루트를 또 바꿔도 마지막 루트만 서버가 옮긴다.
TEST(WorldPlacement_NestedRootChangesLeaveOneHeldRoot) {
    for (const bool back : {false, true}) {
        Fixture fixture;
        REQUIRE(fixture.valid);
        World& world = *fixture.world;
        const ObjectHandle parent = fixture.Spawn(At(100.0, 0.0, 0.0));
        ObjectHandle first;
        const ObjectHandle actor =
            fixture.Spawn(Transform::Identity(), true, [&](ObjectHandle owner) noexcept {
                auto box = world.AddComponent<BoxComponent>(owner);
                first = box ? box.Value() : ObjectHandle{};
                CHECK(world.With<BoxComponent>(
                    first, [](BoxComponent& value) noexcept { value.SetSimulatePhysics(true); }));
                CHECK(world.With<Actor>(
                    owner, [&](Actor& value) noexcept { return value.SetRootComponent(first); }));
            });
        REQUIRE(!parent.IsNull() && !actor.IsNull() && !first.IsNull());
        const ObjectHandle second = fixture.Add(actor, Transform::Identity());
        const ObjectHandle third = fixture.Add(actor, Transform::Identity());
        CHECK(fixture.Apply(first,
                            {.parent = fixture.Root(parent), .transform = Transform::Identity()}));
        const auto setRoot = [&](ObjectHandle next) noexcept {
            CHECK(world.With<Actor>(
                actor, [&](Actor& value) noexcept { return value.SetRootComponent(next); }));
        };
        // 시뮬레이션하는 앞 루트는 풀리며 부모에서 떼이고, 그 통지에서 루트를 또 바꾼다.
        uint32 nested = 0;
        const ObjectHandle wanted = back ? first : third;
        CHECK(fixture.On(first, [&](SceneComponent& value) noexcept {
            CHECK(value.transformUpdated.TryAddLambda([&](WeakObjectRef<SceneComponent>) noexcept {
                if (nested++ == 0) {
                    setRoot(wanted);
                }
            }));
        }));
        setRoot(second);
        CHECK(nested > 0 && fixture.Root(actor) == wanted);
        for (const ObjectHandle scene : {first, second, third}) {
            CHECK(fixture.On(scene, [&](SceneComponent& value) noexcept {
                CHECK(value.IsMovedByServer() == (scene == wanted));
            }));
        }

        CHECK(world.IsActorMovedByServer(actor));
    }
}

// 받은 배치를 쓰는 동안의 통지에서 자기나 부모를 없애거나, 다른 데 붙이거나, 놓아도 그 코드의
// 결과가 남는다.
TEST(WorldPlacement_ReceivedPlacementSurvivesItsNotices) {
    enum class Reaction : uint8 {
        DestroySelf,
        DestroyParent,
        AttachElsewhere,
        Release
    };
    for (const Reaction reaction : {Reaction::DestroySelf, Reaction::DestroyParent,
                                    Reaction::AttachElsewhere, Reaction::Release}) {
        Fixture fixture;
        REQUIRE(fixture.valid);
        World& world = *fixture.world;
        const ObjectHandle parent = fixture.Spawn(At(100.0, 0.0, 0.0));
        const ObjectHandle other = fixture.Spawn(At(-50.0, 0.0, 0.0));
        const ObjectHandle actor = fixture.Spawn(Transform::Identity(), true);
        REQUIRE(!parent.IsNull() && !other.IsNull() && !actor.IsNull());
        const ObjectHandle root = fixture.Root(actor);
        bool reacted = false;
        const auto react = [&]() noexcept {
            if (reacted) {
                return;
            }

            reacted = true;
            switch (reaction) {
            case Reaction::DestroySelf:
                CHECK(world.DestroyActor(actor));
                break;
            case Reaction::DestroyParent:
                CHECK(world.DestroyActor(parent));
                break;
            case Reaction::AttachElsewhere:
                CHECK(fixture.On(root, [&](SceneComponent& scene) noexcept {
                    CHECK(scene.AttachTo(fixture.Root(other)));
                }));
                break;
            case Reaction::Release:
                CHECK(world.ReleaseReceivedActor(actor));
                break;
            }
        };
        CHECK(fixture.On(root, [&](SceneComponent& value) noexcept {
            CHECK(value.transformUpdated.TryAddLambda(
                [&react](WeakObjectRef<SceneComponent>) noexcept { react(); }));
        }));
        CHECK(fixture.Apply(
            root,
            {.parent = fixture.Root(parent), .transform = At(5.0, 0.0, 0.0), .welded = true}));
        CHECK(reacted);
        REQUIRE(fixture.Frames(2));
        CHECK(world.HasActor(actor) == (reaction != Reaction::DestroySelf));
        if (reaction == Reaction::DestroySelf) {
            continue;
        }

        const ObjectHandle expected = reaction == Reaction::DestroyParent ? ObjectHandle{}
                                      : reaction == Reaction::AttachElsewhere
                                          ? fixture.Root(other)
                                          : fixture.Root(parent);
        CHECK(fixture.ParentOf(root) == expected);
        CHECK(world.IsActorMovedByServer(actor) == (reaction != Reaction::Release));
        CHECK(NearVector(fixture.LocationOf(actor),
                         Vec3d(reaction == Reaction::AttachElsewhere ? -45.0 : 105.0, 0.0, 0.0)));
    }
}

// 엔진이 다시 붙이거나, 부모가 없어져 떨어지는 것은 이쪽 코드가 옮긴 것이 아니다.
TEST(WorldPlacement_EngineRepairsAreNotLocalMoves) {
    WarningLog log;
    Fixture fixture;
    REQUIRE(fixture.valid);
    World& world = *fixture.world;
    const ObjectHandle parent = fixture.Spawn(At(100.0, 0.0, 0.0));
    const ObjectHandle other = fixture.Spawn(At(-50.0, 0.0, 0.0));
    const ObjectHandle actor = fixture.Spawn(Transform::Identity(), true);
    REQUIRE(!parent.IsNull() && !other.IsNull() && !actor.IsNull());
    const ObjectHandle root = fixture.Root(actor);
    CHECK(fixture.Apply(root, {.parent = fixture.Root(parent), .transform = At(5.0, 0.0, 0.0)}));
    Array<ObjectHandle> rerooted(fixture.system);
    REQUIRE(world.TakeRerootedActors(rerooted));
    const uint32 before = log.Count();
    for (const ObjectHandle target : {fixture.Root(other), ObjectHandle{}, fixture.Root(parent)}) {
        CHECK(fixture.On(root, [&](SceneComponent& scene) noexcept {
            CHECK(scene.RestoreAttachment(target, {}, At(1.0, 0.0, 0.0), 0));
        }));
        // 다시 붙은 것은 받은 배치를 다시 써야 한다.
        REQUIRE(world.TakeRerootedActors(rerooted));
        CHECK(rerooted.Size() == 1 && rerooted[0] == actor);
    }

    CHECK(world.DestroyActor(parent));
    REQUIRE(fixture.Frames(1));
    CHECK(fixture.ParentOf(root).IsNull());
    CHECK(NearVector(fixture.LocationOf(actor), Vec3d(101.0, 0.0, 0.0)));
    CHECK(log.Count() == before);
    // 붙은 곳이 없어져 떼인 것도 다시 써야 한다.
    REQUIRE(world.TakeRerootedActors(rerooted));
    CHECK(rerooted.Size() == 1 && rerooted[0] == actor);
    // 없어지는 Actor의 루트가 비는 것은 다시 놓을 일이 아니다.
    CHECK(world.DestroyActor(actor));
    REQUIRE(fixture.Frames(1));
    REQUIRE(world.TakeRerootedActors(rerooted));
    CHECK(rerooted.IsEmpty() && log.Count() == before);
}

// 이동 함수의 순간이동 방식이 적힌다.
TEST(WorldPlacement_TeleportsAreMarked) {
    Fixture fixture;
    REQUIRE(fixture.valid);
    World& world = *fixture.world;
    ObjectHandle box;
    const ObjectHandle actor =
        fixture.Spawn(Transform::Identity(), false, [&](ObjectHandle owner) noexcept {
            auto added = world.AddComponent<BoxComponent>(owner);
            box = added ? added.Value() : ObjectHandle{};
            CHECK(world.With<Actor>(
                owner, [&](Actor& value) noexcept { return value.SetRootComponent(box); }));
        });
    REQUIRE(!actor.IsNull() && !box.IsNull());
    REQUIRE(world.TrackActorTransform(actor, ActorTransformTracking::Own));
    Moves moves(fixture);
    (void)moves.Take();
    for (const TeleportMode mode :
         {TeleportMode::None, TeleportMode::TeleportPhysics, TeleportMode::ResetPhysics}) {
        CHECK(world.With<PrimitiveComponent>(box, [&](PrimitiveComponent& value) noexcept {
            MoveOptions options;
            options.teleport = mode;
            CHECK(value.MoveComponent(Vec3d(10.0, 0.0, 0.0), Quatd::Identity(), false, nullptr,
                                      options));
        }));
        CHECK(moves.Only(actor, mode != TeleportMode::None));
        CHECK(world.With<PrimitiveComponent>(box, [&](PrimitiveComponent& value) noexcept {
            Transform target = value.WorldTransformOrComponents();
            target.translation.x += 10.0;
            CHECK(value.SetWorldTransform(target, mode));
        }));
        CHECK(moves.Only(actor, mode != TeleportMode::None));
    }
}

// 서버가 옮기는 Actor를 이쪽 코드가 옮기면 타입마다 한 번 경고한다. 엔진이 쓴 것과 부모가 움직인
// 것은 세지 않는다.
TEST(WorldPlacement_LocalMovesAreReportedOnce) {
    WarningLog log;
    Fixture fixture;
    REQUIRE(fixture.valid);
    const ObjectHandle actor = fixture.Spawn(At(1.0, 0.0, 0.0), true);
    const ObjectHandle other = fixture.Spawn(At(1.0, 0.0, 0.0), true);
    const ObjectHandle parent = fixture.Spawn();
    REQUIRE(!actor.IsNull() && !other.IsNull() && !parent.IsNull());
    const uint32 before = log.Count();
    ReceivedPlacement placement;
    placement.parent = fixture.Root(parent);
    placement.transform = At(5.0, 0.0, 0.0);
    CHECK(fixture.Apply(fixture.Root(actor), placement));
    const auto shove = [&](ObjectHandle target, double x) noexcept {
        CHECK(fixture.On(fixture.Root(target), [&](SceneComponent& scene) noexcept {
            CHECK(scene.SetRelativeLocation(Vec3d(x, 0.0, 0.0)));
        }));
    };
    shove(parent, 3.0);
    CHECK(log.Count() == before);
    shove(actor, 8.0);
    shove(actor, 9.0);
    shove(other, 9.0);
#if ROCKS_BUILD_RELEASE
    CHECK(log.Count() == before);
#else
    CHECK(log.Count() == before + 1);
#endif
    // 막지는 않는다. 다음에 받을 때 맞춰진다.
    CHECK(NearVector(fixture.LocationOf(actor), Vec3d(12.0, 0.0, 0.0)));
    CHECK(fixture.Apply(fixture.Root(actor), placement));
    CHECK(NearVector(fixture.LocationOf(actor), Vec3d(8.0, 0.0, 0.0)));
}

} // namespace world_placement_tests_file
