#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <TestSupport/NFailAllocator.h>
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
        auto made = UniquePtr<World>::TryMake(allocator, failing, types, desc);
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
    // World가 쓴다. 시험이 정하지 않으면 실패하지 않는다.
    test::NFailAllocator failing{allocator};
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
    ObjectHandle first;
    for (uint32 round = 0; round < 2; ++round) {
        auto gun = world.SpawnReceivedChildActor(scene.Mount(tank.Value()),
                                                 ObjectTypeIdOf<WorldSaveGun>(), SpawnParams{});
        REQUIRE(gun && gun.Value() != last && world.MarkActorReceived(gun.Value()));
        REQUIRE(world.FinishSpawning(gun.Value()));
        // 받은 자식이 이쪽에서 만든 자식도 같은 ID를 받는다.
        REQUIRE(scene.SetChild<WorldSaveSight>(gun.Value()));
        CHECK(world.FindActorByEntityId(server) == gun.Value());
        CHECK(world.FindActorByEntityId(serverSight) == scene.Child(gun.Value()));
        first = round == 0 ? gun.Value() : first;
        last = gun.Value();
    }

    // 대신한 옛 자식과 그 자식은 새 ID로 찾는다. 그 뒤에 만든 자식도 새 자식의 것과 겹치지 않는다.
    for (uint32 round = 0; round < 2; ++round) {
        const ObjectHandle sight = scene.Child(first);
        for (const ObjectHandle old : {first, sight}) {
            const Guid entity = world.GetEntityId(old);
            CHECK(entity != server && entity != serverSight && entity != Guid{});
            CHECK(world.FindActorByEntityId(entity) == old);
        }

        REQUIRE(world.With<ChildActorComponent>(
            scene.Mount(first),
            [](ChildActorComponent& value) noexcept { return value.CreateChildActor(); }));
        CHECK(scene.Child(first) != sight);
    }

    CHECK(world.FindActorByEntityId(server) == last);
    CHECK(world.FindActorByEntityId(serverSight) == scene.Child(last));
    (void)logs.Pump();
    CHECK(counter.count == 0);
}

// 부모를 재생성해도 받은 자식과 그 ID는 새 부모로 이어진다. 자식도 함께 재생성하면 새 자식이
// 이어지고, 새 부모를 만들지 못하면 새 ID를 가진 보통의 Actor로 남는다.
TEST(WorldChildActor_RegeneratingTheParentKeepsItsReceivedChild) {
    enum class Way : uint8 {
        Parent,
        Both,
        Lost
    };
    for (const Way way : {Way::Parent, Way::Both, Way::Lost}) {
        Scene scene(7);
        REQUIRE(scene.ready);
        World& world = *scene.world;
        world.SetHasAuthority(false);
        SpawnParams named;
        named.entityGuid = TankId;
        auto tank = world.SpawnActor<WorldSaveTank>(named);
        REQUIRE(tank);
        auto gun = world.SpawnReceivedChildActor(scene.Mount(tank.Value()),
                                                 ObjectTypeIdOf<WorldSaveGun>(), SpawnParams{});
        REQUIRE(gun && world.MarkActorReceived(gun.Value()));
        REQUIRE(world.FinishSpawning(gun.Value()));
        REQUIRE(world.Tick(1.0 / 60.0));
        const Guid entity = world.GetEntityId(gun.Value());
        ActorRegenerationRecord tankRecord(scene.allocator);
        ActorRegenerationRecord gunRecord(scene.allocator);
        REQUIRE(world.CaptureActorRegeneration(tank.Value(), tankRecord));
        CHECK(tankRecord.receivedChildren.Size() == 1);
        REQUIRE(way != Way::Both || world.CaptureActorRegeneration(gun.Value(), gunRecord));
        struct Moves {
            ObjectHandle old[3];
            ObjectHandle fresh[3];
        };

        Moves moves{{tank.Value(), scene.Mount(tank.Value()), gun.Value()},
                    {tank.Value(), scene.Mount(tank.Value()), gun.Value()}};
        const ActorRegenerationRemap remap = [](void* user, ObjectHandle old) noexcept {
            const Moves& all = *static_cast<const Moves*>(user);
            for (uint32 index = 0; index < 3; ++index) {
                if (all.old[index] == old) {
                    return all.fresh[index];
                }
            }

            return old;
        };
        const ObjectHandle ended[] = {tank.Value(), gun.Value()};
        REQUIRE(world.EndActorsForRegeneration(
            Span<const ObjectHandle>(ended, way == Way::Both ? 2 : 1)));
        CHECK(world.HasActor(gun.Value()) == (way != Way::Both));
        if (way == Way::Lost) {
            world.ReleaseRegenerationSlot(tank.Value());
            REQUIRE(world.RemapRegeneratedHandles(remap, &moves));
            REQUIRE(world.Tick(1.0 / 60.0));
            CHECK(world.HasActor(gun.Value()) && !world.IsReceivedChildActor(gun.Value()));
            CHECK(world.GetEntityId(gun.Value()) != entity);
            CHECK(world.FindActorByEntityId(world.GetEntityId(gun.Value())) == gun.Value());
            CHECK(world.FindActorByEntityId(entity).IsNull());
            continue;
        }

        auto freshTank = world.SpawnActorForRegeneration(tankRecord.type, tankRecord);
        REQUIRE(freshTank);
        moves.fresh[0] = freshTank.Value();
        moves.fresh[1] = scene.Mount(freshTank.Value());
        if (way == Way::Both) {
            auto freshGun = world.SpawnActorForRegeneration(gunRecord.type, gunRecord);
            REQUIRE(freshGun);
            moves.fresh[2] = freshGun.Value();
        }

        const ObjectHandle child = moves.fresh[2];
        REQUIRE(world.RestoreActorRegeneration(freshTank.Value(), tankRecord, remap, &moves));
        REQUIRE(way != Way::Both ||
                world.RestoreActorRegeneration(child, gunRecord, remap, &moves));
        CHECK(scene.Child(freshTank.Value()) == child);
        REQUIRE(world.RemapRegeneratedHandles(remap, &moves));
        REQUIRE(world.FinishSpawning(freshTank.Value()));
        REQUIRE(way != Way::Both || world.FinishSpawning(child));
        world.ReleaseRegenerationSlot(tank.Value());
        world.ReleaseRegenerationSlot(gun.Value());
        REQUIRE(world.Tick(1.0 / 60.0));
        CHECK(scene.Child(freshTank.Value()) == child && world.IsReceivedChildActor(child));
        CHECK(world.GetEntityId(child) == entity && world.FindActorByEntityId(entity) == child);

        // 그 뒤에 부모를 없애도 자식은 남는다.
        REQUIRE(world.DestroyActor(freshTank.Value()));
        REQUIRE(world.Tick(1.0 / 60.0));
        CHECK(world.HasActor(child) && world.GetEntityId(child) != entity);
    }
}

// 다시 만들기가 어디에서 실패해도 이어진 자식은 제 ID로 찾는다. 파괴를 걸지 못했으면 그것은 옛
// 자식이다.
TEST(WorldChildActor_FailedRemakeKeepsTheIdentity) {
    for (const bool script : {true, false}) {
        bool finished = false;
        bool refused = false;
        for (uint64 attempt = 1; !finished && attempt < 4000; ++attempt) {
            Scene scene(9);
            REQUIRE(scene.ready);
            World& world = *scene.world;
            const ObjectHandle tank = scene.Spawn(TankId);
            const ObjectHandle gun = scene.Child(tank);
            REQUIRE(!gun.IsNull() && world.Tick(1.0 / 60.0));
            const Guid entity = world.GetEntityId(gun);
            if (script) {
                world.BeginScriptEntry();
            }

            scene.failing.FailOnAttempt(attempt);
            auto made = world.With<ChildActorComponent>(
                scene.Mount(tank),
                [](ChildActorComponent& value) noexcept { return value.CreateChildActor(); });
            finished = scene.failing.Attempts() < attempt;
            scene.failing.DisableFailure();
            const ObjectHandle child = scene.Child(tank);
            const bool found =
                child.IsNull() || world.FindActorByEntityId(world.GetEntityId(child)) == child;
            refused = refused || child == gun;
            if (script) {
                world.EndScriptEntry();
            }

            CHECK(found);
            CHECK(!made || (child != gun && world.GetEntityId(child) == entity));
            CHECK(!finished || made);
            REQUIRE(world.Tick(1.0 / 60.0));
            CHECK(child.IsNull() || (world.HasActor(child) && scene.Child(tank) == child));
        }

        CHECK(finished && refused);
    }
}

// 자식만 재생성해도 받은 자식이다. 부모를 없애도 남는다.
TEST(WorldChildActor_RegeneratedReceivedChildOutlivesItsParent) {
    Scene scene(8);
    REQUIRE(scene.ready);
    World& world = *scene.world;
    world.SetHasAuthority(false);
    auto tank = world.SpawnActor<WorldSaveTank>();
    REQUIRE(tank);
    auto gun = world.SpawnReceivedChildActor(scene.Mount(tank.Value()),
                                             ObjectTypeIdOf<WorldSaveGun>(), SpawnParams{});
    REQUIRE(gun && world.MarkActorReceived(gun.Value()) && world.FinishSpawning(gun.Value()));
    REQUIRE(world.Tick(1.0 / 60.0));
    ActorRegenerationRecord record(scene.allocator);
    REQUIRE(world.CaptureActorRegeneration(gun.Value(), record));
    const ObjectHandle old = gun.Value();
    REQUIRE(world.EndActorsForRegeneration(Span<const ObjectHandle>(&old, 1)));
    auto fresh = world.SpawnActorForRegeneration(record.type, record);
    REQUIRE(fresh && world.FinishSpawning(fresh.Value()));
    world.ReleaseRegenerationSlot(old);
    CHECK(scene.Child(tank.Value()) == fresh.Value() && world.IsReceivedChildActor(fresh.Value()));
    REQUIRE(world.DestroyActor(tank.Value()));
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(world.HasActor(fresh.Value()) && !world.IsPendingDestroy(fresh.Value()));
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
