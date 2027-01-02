#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/ChildActorComponent.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/WorldSaveChildFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 자식 Actor의 Entity ID와 난수 씨앗이다(Docs/Design/EngineRuntime 47.14절).
using namespace rocks;
using world_fixture::WorldSaveGun;
using world_fixture::WorldSaveMounted;
using world_fixture::WorldSaveSight;
using world_fixture::WorldSaveTank;
namespace world_child_actor_identity_tests_file {
namespace {

constexpr Guid TankId{0x43484944ull, 1};
constexpr Guid OtherTankId{0x43484944ull, 2};

struct Scene {
    explicit Scene(uint64 context) noexcept : types(allocator), modules(types, allocator) {
        WorldDesc desc;
        desc.name = "ChildIdentity";
        desc.context = {0x43484944ull, context};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.seed = 7;
        ready = RegisterWorldTypes(modules).IsOk() &&
                generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (made) {
            world = Move(made.Value());
            ready = ready && world->Initialize().IsOk() && world->BeginPlay().IsOk();
        }
    }

    ~Scene() {
        if (world) {
            CHECK(world->Shutdown());
        }

        world.Reset();
        CHECK(modules.Unregister());
    }

    // 총을 자식으로 둔 탱크다.
    ObjectHandle Spawn(const Guid& entity) noexcept {
        SpawnParams params;
        params.entityGuid = entity;
        auto tank = world->SpawnActor<WorldSaveTank>(params);
        return tank && SetChild<WorldSaveGun>(tank.Value()) ? tank.Value() : ObjectHandle{};
    }

    ObjectHandle Mount(ObjectHandle actor) noexcept {
        auto mount = world->With<WorldSaveMounted>(
            actor, [](WorldSaveMounted& value) noexcept { return value.Mount(); });
        return mount ? mount.Value() : ObjectHandle{};
    }

    ObjectHandle Child(ObjectHandle actor) noexcept {
        return world->ChildActorOf(Mount(actor));
    }

    template <class T>
    bool SetChild(ObjectHandle actor) noexcept {
        return world
            ->With<ChildActorComponent>(Mount(actor),
                                        [](ChildActorComponent& value) noexcept {
                                            return value.SetChildActorClass(
                                                ClassRef<Actor>(ObjectTypeIdOf<T>()));
                                        })
            .IsOk();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    UniquePtr<World> world;
    bool ready = false;
};

class WarningCounter final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        count += event.message.Contains(StringView("already uses its entity ID")) ? 1 : 0;
        return Result<void>::Success();
    }

    uint32 count = 0;
};

} // namespace

// ID와 씨앗은 부모의 ID와 만든 차례에서 나온다. 다시 만들면 ID는 같고 씨앗은 다르다.
TEST(WorldChildActor_IdentityComesFromTheParent) {
    Scene first(1);
    Scene second(2);
    REQUIRE(first.ready && second.ready);
    Guid ids[2];
    Guid sights[2];
    uint64 seeds[2] = {};
    uint64 remade[2] = {};
    Scene* const scenes[] = {&first, &second};
    for (uint32 index = 0; index < 2; ++index) {
        Scene& scene = *scenes[index];
        World& world = *scene.world;
        const ObjectHandle tank = scene.Spawn(TankId);
        const ObjectHandle other = scene.Spawn(OtherTankId);
        const ObjectHandle gun = scene.Child(tank);
        REQUIRE(!gun.IsNull() && scene.SetChild<WorldSaveSight>(gun));
        ids[index] = world.GetEntityId(gun);
        sights[index] = world.GetEntityId(scene.Child(gun));
        seeds[index] = world.RandomSeedOf(gun);
        CHECK(world.FindActorByEntityId(ids[index]) == gun);
        CHECK(world.GetEntityId(scene.Child(other)) != ids[index]);
        CHECK(sights[index] != ids[index] && ids[index] != TankId);
        CHECK(seeds[index] != world.RandomSeedOf(scene.Mount(tank)));
        CHECK(seeds[index] != world.RandomSeedOf(scene.Child(other)));
        CHECK(seeds[index] == world.RandomSeedOf(gun));

        REQUIRE(world.With<ChildActorComponent>(
            scene.Mount(tank),
            [](ChildActorComponent& value) noexcept { return value.CreateChildActor(); }));
        const ObjectHandle again = scene.Child(tank);
        CHECK(again != gun && world.GetEntityId(again) == ids[index]);
        CHECK(world.FindActorByEntityId(ids[index]) == again);
        remade[index] = world.RandomSeedOf(again);
        CHECK(remade[index] != seeds[index]);
    }

    CHECK(ids[0] == ids[1] && sights[0] == sights[1]);
    CHECK(seeds[0] == seeds[1] && remade[0] == remade[1]);
}

// 받은 자식은 서버의 자식과 같은 ID를 받는다. 새 자식이 먼저 와도 그 ID는 새것이 받는다.
TEST(WorldChildActor_ReceivedChildSharesTheServerIdentity) {
    Guid server;
    Guid serverSight;
    {
        Scene scene(5);
        REQUIRE(scene.ready);
        const ObjectHandle gun = scene.Child(scene.Spawn(TankId));
        REQUIRE(!gun.IsNull() && scene.SetChild<WorldSaveSight>(gun));
        server = scene.world->GetEntityId(gun);
        serverSight = scene.world->GetEntityId(scene.Child(gun));
    }

    Scene scene(6);
    REQUIRE(scene.ready);
    World& world = *scene.world;
    world.SetHasAuthority(false);
    SpawnParams named;
    named.entityGuid = TankId;
    auto tank = world.SpawnActor<WorldSaveTank>(named);
    REQUIRE(tank);
    WarningCounter counter;
    LogSystemConfig config;
    config.mode = LogMode::Manual;
    config.globalMinimum = LogLevel::Debug;
    LogSystem logs(scene.allocator, config);
    const LogInstallScope installed(logs);
    REQUIRE(logs.Start() && logs.AddSink(counter));
    ObjectHandle last;
    for (uint32 round = 0; round < 2; ++round) {
        auto gun = world.SpawnReceivedChildActor(scene.Mount(tank.Value()),
                                                 ObjectTypeIdOf<WorldSaveGun>(), SpawnParams{});
        REQUIRE(gun && gun.Value() != last && world.MarkActorReceived(gun.Value()));
        REQUIRE(world.FinishSpawning(gun.Value()));
        // 받은 자식이 이쪽에서 만든 자식도 같은 ID를 받는다.
        REQUIRE(scene.SetChild<WorldSaveSight>(gun.Value()));
        CHECK(world.FindActorByEntityId(server) == gun.Value());
        CHECK(world.FindActorByEntityId(serverSight) == scene.Child(gun.Value()));
        last = gun.Value();
    }

    (void)logs.Pump();
    CHECK(counter.count == 0);
}

// 자리의 ID를 다른 Actor가 쓰고 있으면 알리고 새 ID를 준다.
TEST(WorldChildActor_TakenIdentityWarns) {
    Guid taken;
    {
        Scene scene(3);
        REQUIRE(scene.ready);
        taken = scene.world->GetEntityId(scene.Child(scene.Spawn(TankId)));
    }

    Scene scene(4);
    REQUIRE(scene.ready && taken != Guid{});
    SpawnParams params;
    params.entityGuid = taken;
    auto owner = scene.world->SpawnActor<WorldSaveSight>(params);
    REQUIRE(owner);
    WarningCounter counter;
    LogSystemConfig config;
    config.mode = LogMode::Manual;
    config.globalMinimum = LogLevel::Debug;
    LogSystem logs(scene.allocator, config);
    const LogInstallScope installed(logs);
    REQUIRE(logs.Start() && logs.AddSink(counter));
    const ObjectHandle gun = scene.Child(scene.Spawn(TankId));
    (void)logs.Pump();
    REQUIRE(!gun.IsNull());
    CHECK(counter.count == 1);
    CHECK(scene.world->GetEntityId(gun) != taken);
    CHECK(scene.world->FindActorByEntityId(taken) == owner.Value());
}

} // namespace world_child_actor_identity_tests_file
