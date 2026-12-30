#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Object/PropertyPath.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/ActorReplication.generated.h>
#include <World/Component.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/CheatFixture.generated.h>
#include <WorldTestFixtures/ReplicatedActorFixture.generated.h>
#include <WorldTestFixtures/RpcActorFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// Actor의 복제 설정, 끝내기, 함께 복제할 객체의 목록과 그 알림 시험이다(Docs/Design/GameNetworking
// 6.23절).
namespace rocks::test::world_actor_replication_tests_file {

using world_fixture::ReplicatedActor;
using world_fixture::ReplicatedComponent;
using world_fixture::ReplicatedItem;
using world_fixture::RpcItem;

namespace {

constexpr double ReplicationStep = 1.0 / 60.0;

// 복제와 관계있는 알림만 적는다.
struct ReplicationNotices {
    static constexpr usize Capacity = 32;

    static void Hear(void* context, World& world, const ActorNotice& notice) noexcept {
        auto& self = *static_cast<ReplicationNotices*>(context);
        if (notice.kind == ActorNoticeKind::Started ||
            notice.kind == ActorNoticeKind::ComponentAdded ||
            notice.kind == ActorNoticeKind::ComponentRemoving ||
            notice.kind == ActorNoticeKind::OwnerChanged) {
            return;
        }

        // 알림 안에서 새 상태를 읽는다.
        CHECK(self.count < Capacity);
        if (self.count < Capacity) {
            self.heard[self.count] = notice;
            self.wanted[self.count] = world.WantsActorReplication(notice.actor);
            self.listed[self.count] = world.ReplicatedSubobjects(notice.actor).Size();
            ++self.count;
        }
    }

    // 적은 알림의 종류가 차례대로 같은지다. 보고 나면 비운다.
    bool Are(std::initializer_list<ActorNoticeKind> kinds) noexcept {
        bool same = kinds.size() == count;
        usize index = 0;
        for (const ActorNoticeKind kind : kinds) {
            same = same && heard[index].kind == kind;
            ++index;
        }

        count = 0;
        return same;
    }

    ActorNotice heard[Capacity];
    bool wanted[Capacity] = {};
    usize listed[Capacity] = {};
    usize count = 0;
};

struct ReplicationWorld {
    explicit ReplicationWorld(bool authority = true) noexcept
        : types(allocator), modules(types, allocator) {
        registered = names.Initialize().IsOk() && RegisterWorldTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        WorldDesc desc;
        desc.name = "ActorReplication";
        desc.context = {0x4143545245504c00ull, 1};
        desc.timeStep = {ReplicationStep, 0.25, 8};
        desc.hasAuthority = authority;
        desc.objects.names = &names;
        auto created = UniquePtr<World>::TryMake(allocator, failing, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~ReplicationWorld() {
        failing.DisableFailure();
        if (world) {
            CHECK(world->Shutdown().IsOk());
        }

        world.Reset();
        CHECK(names.Shutdown().IsOk());
        CHECK(modules.Unregister().IsOk());
    }

    bool Ready() noexcept {
        return registered && world && world->Initialize().IsOk() && world->BeginPlay().IsOk() &&
               world->AddActorObserver(&ReplicationNotices::Hear, &notices).IsOk();
    }

    // 시작까지 끝난 Actor다. 알림은 비운다.
    ObjectHandle Start(bool replicated) noexcept {
        auto actor = world->SpawnActor<Actor>();
        CHECK(actor);
        if (!actor) {
            return {};
        }

        if (replicated) {
            CHECK(Set(actor.Value(), true));
        }

        CHECK(world->Tick(ReplicationStep));
        CHECK(world->IsActorStartAnnounced(actor.Value()));
        notices.count = 0;
        return actor.Value();
    }

    Result<void> Set(ObjectHandle actor, bool replicated) noexcept {
        return world->With<Actor>(
            actor, [replicated](Actor& value) noexcept { return value.SetReplicated(replicated); });
    }

    Result<void> Stop(ObjectHandle actor, bool keepOnClients) noexcept {
        return world->With<Actor>(actor, [keepOnClients](Actor& value) noexcept {
            return value.StopReplication(keepOnClients);
        });
    }

    Result<void> Add(ObjectHandle actor, ObjectHandle object) noexcept {
        return world->With<Actor>(actor, [object](Actor& value) noexcept {
            return value.AddReplicatedSubobject(object);
        });
    }

    Result<void> Remove(ObjectHandle actor, ObjectHandle object) noexcept {
        return world->With<Actor>(actor, [object](Actor& value) noexcept {
            return value.RemoveReplicatedSubobject(object);
        });
    }

    RootRef<Object> Item(ObjectHandle outer, StringView name) noexcept {
        auto made = world->Objects().NewObject<Object>(
            world->Access(), ObjectTypeIdOf<ReplicatedItem>(), outer, name);
        CHECK(made);
        return made ? Move(made.Value()) : RootRef<Object>();
    }

    Name Named(StringView text) noexcept {
        auto name = names.TryIntern(text);
        CHECK(name);
        return name ? name.Value() : Name{};
    }

    Result<void> SetFilter(ObjectHandle actor, NetFilterKind filter, Name name = {}) noexcept {
        return world->With<Actor>(actor, [filter, name](Actor& value) noexcept {
            return value.SetReplicationFilter(filter, name);
        });
    }

    Result<void> SetFilterData(ObjectHandle actor, uint32 data) noexcept {
        return world->With<Actor>(
            actor, [data](Actor& value) noexcept { return value.SetReplicationFilterData(data); });
    }

    ActorReplication Settings(ObjectHandle actor) noexcept {
        auto settings =
            world->With<Actor>(actor, [](Actor& value) noexcept { return value.Replication(); });
        CHECK(settings);
        return settings ? settings.Value() : ActorReplication{};
    }

    bool Enabled(ObjectHandle actor) noexcept {
        auto enabled = world->With<Actor>(
            actor, [](Actor& value) noexcept { return value.Replication().enabled; });
        return enabled && enabled.Value();
    }

    SystemAllocator allocator;
    NFailAllocator failing{allocator};
    NamePool names{allocator};
    TypeRegistry types;
    ModuleRegistration modules;
    bool registered = false;
    ReplicationNotices notices;
    UniquePtr<World> world;
};

} // namespace

TEST(WorldActorReplication_IsOffUntilTurnedOn) {
    ReplicationWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    const ObjectHandle actor = fixture.Start(false);
    auto defaults =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.Replication(); });
    REQUIRE(defaults);
    CHECK(!defaults.Value().enabled && defaults.Value().filter == NetFilterKind::Spatial);
    CHECK(defaults.Value().cullDistance == 15000.0f && defaults.Value().priority == 1.0f);
    CHECK(defaults.Value().minInterval == 1 && defaults.Value().replicateTransform);
    CHECK(!defaults.Value().keepWhenOutOfScope);
    CHECK(!world.WantsActorReplication(actor));

    REQUIRE(fixture.Set(actor, true));
    CHECK(fixture.notices.wanted[0] && fixture.notices.heard[0].actor == actor);
    CHECK(fixture.notices.Are({ActorNoticeKind::ReplicationChanged}));
    CHECK(world.WantsActorReplication(actor));
    // 같은 값은 알리지 않는다.
    REQUIRE(fixture.Set(actor, true));
    CHECK(fixture.notices.Are({}));
    REQUIRE(fixture.Set(actor, false));
    CHECK(!fixture.notices.wanted[0]);
    CHECK(fixture.notices.Are({ActorNoticeKind::ReplicationChanged}));
    CHECK(!world.WantsActorReplication(actor));
    CHECK(!world.WantsActorReplication(ObjectHandle{}));
}

// 시작 전에 바꾼 것은 따로 알리지 않는다. Starting에서 값으로 읽는다.
TEST(WorldActorReplication_ChangesBeforeTheStartAreReadAtTheStart) {
    ReplicationWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto on = world.SpawnActor<Actor>();
    auto stopped = world.SpawnActor<Actor>();
    REQUIRE(on && stopped);
    RootRef<Object> item = fixture.Item(on.Value(), "Item");
    REQUIRE(fixture.Set(on.Value(), true));
    REQUIRE(fixture.Add(on.Value(), item.Handle()));
    REQUIRE(fixture.Set(stopped.Value(), true));
    REQUIRE(fixture.Stop(stopped.Value(), true));
    CHECK(fixture.notices.Are({}));

    REQUIRE(world.Tick(ReplicationStep));
    CHECK(fixture.notices.heard[0].actor == on.Value());
    CHECK(fixture.notices.wanted[0] && fixture.notices.listed[0] == 1);
    CHECK(fixture.notices.heard[1].actor == stopped.Value() && !fixture.notices.wanted[1]);
    CHECK(fixture.notices.Are({ActorNoticeKind::Starting, ActorNoticeKind::Starting}));
}

TEST(WorldActorReplication_StoppingEndsItUntilTurnedOnAgain) {
    ReplicationWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    const ObjectHandle actor = fixture.Start(true);
    REQUIRE(fixture.Stop(actor, true));
    CHECK(fixture.notices.heard[0].keepOnClients && !fixture.notices.wanted[0]);
    CHECK(fixture.notices.Are({ActorNoticeKind::ReplicationStopped}));
    // 설정은 그대로다. 두 번 끝내도 한 번이다.
    CHECK(fixture.Enabled(actor) && !world.WantsActorReplication(actor));
    REQUIRE(fixture.Stop(actor, false));
    CHECK(fixture.notices.Are({}));

    REQUIRE(fixture.Set(actor, true));
    CHECK(fixture.notices.wanted[0]);
    CHECK(fixture.notices.Are({ActorNoticeKind::ReplicationChanged}));
    REQUIRE(fixture.Stop(actor, false));
    CHECK(!fixture.notices.heard[0].keepOnClients);
    CHECK(fixture.notices.Are({ActorNoticeKind::ReplicationStopped}));

    // 끝낸 뒤 껐다 켜도 알림은 바뀔 때마다 한 번이다.
    REQUIRE(fixture.Set(actor, false));
    REQUIRE(fixture.Set(actor, true));
    CHECK(!fixture.notices.wanted[0] && fixture.notices.wanted[1]);
    CHECK(fixture.notices.Are(
        {ActorNoticeKind::ReplicationChanged, ActorNoticeKind::ReplicationChanged}));

    // 복제하지 않는 Actor는 끝낼 것이 없다. 뒤에 켜면 복제한다.
    const ObjectHandle local = fixture.Start(false);
    REQUIRE(fixture.Stop(local, true));
    CHECK(fixture.notices.Are({}));
    REQUIRE(fixture.Set(local, true));
    CHECK(world.WantsActorReplication(local));
}

// 켜는 도중 듣는 쪽이 다시 끄면 꺼진 것으로 끝난다. 앞서 끝냈던 표시가 되살아나지 않는다.
TEST(WorldActorReplication_TurningOffWhileTurningOnIsNotAFailure) {
    ReplicationWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    const ObjectHandle actor = fixture.Start(true);
    REQUIRE(fixture.Stop(actor, false));
    REQUIRE(fixture.Set(actor, false));
    const ActorObserver turnOff = [](void*, World& heard, const ActorNotice& notice) noexcept {
        if (notice.kind == ActorNoticeKind::ReplicationChanged) {
            CHECK(heard.With<Actor>(
                notice.actor, [](Actor& value) noexcept { return value.SetReplicated(false); }));
        }
    };
    REQUIRE(world.AddActorObserver(turnOff, nullptr));
    REQUIRE(fixture.Set(actor, true));
    REQUIRE(world.RemoveActorObserver(turnOff, nullptr));
    CHECK(!fixture.Enabled(actor));

    // 편집하듯 설정만 켠다. 끝냈다는 표시가 남아 있으면 켜도 복제하지 않는다.
    auto type = world.Objects().AcquireType(world.Access(), actor);
    REQUIRE(type);
    PropertyPathBuffer path;
    REQUIRE(ParsePropertyPath(type.Value(), StringView("replication.enabled"), path));
    FieldValue on(fixture.allocator);
    on.kind = ValueKind::Bool;
    on.boolean = true;
    REQUIRE(PathWrite(world.Objects(), world.Access(), actor, path.View(), on));
    CHECK(world.WantsActorReplication(actor));
}

TEST(WorldActorReplication_RefusalLastsUntilTurnedOnAgain) {
    ReplicationWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    const ObjectHandle actor = fixture.Start(true);
    REQUIRE(world.MarkActorReplicationRefused(actor));
    CHECK(fixture.notices.Are({}));
    CHECK(!world.WantsActorReplication(actor) && fixture.Enabled(actor));
    REQUIRE(fixture.Set(actor, true));
    CHECK(fixture.notices.Are({ActorNoticeKind::ReplicationChanged}));
    CHECK(world.WantsActorReplication(actor));
    CHECK(world.MarkActorReplicationRefused(ObjectHandle{}).Error() == ErrorCode::StaleHandle);
}

// 편집 화면처럼 필드 경로로 바꿔도 알린다.
TEST(WorldActorReplication_FieldEditsAreAnnounced) {
    ReplicationWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    const ObjectHandle actor = fixture.Start(false);
    auto type = fixture.types.Acquire(ObjectTypeIdOf<Actor>());
    REQUIRE(type);
    PropertyPathBuffer path;
    REQUIRE(ParsePropertyPath(type.Value(), StringView("replication.enabled"), path));
    FieldValue on(fixture.allocator);
    on.kind = ValueKind::Bool;
    on.boolean = true;
    REQUIRE(PathWrite(world.Objects(), world.Access(), actor, path.View(), on));
    CHECK(fixture.notices.wanted[0]);
    CHECK(fixture.notices.Are({ActorNoticeKind::ReplicationChanged}));
}

TEST(WorldActorReplication_SubobjectsAreListedAndAnnounced) {
    ReplicationWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    const ObjectHandle actor = fixture.Start(true);
    CHECK(world.ReplicatedSubobjects(actor).IsEmpty());
    RootRef<Object> first = fixture.Item(actor, "First");
    RootRef<Object> second = fixture.Item(actor, "Second");
    // 더한 객체 아래의 객체도 이 Actor의 것이다.
    RootRef<Object> nested = fixture.Item(first.Handle(), "Nested");
    REQUIRE(fixture.Add(actor, first.Handle()));
    CHECK(fixture.notices.heard[0].object == first.Handle() && fixture.notices.listed[0] == 1);
    CHECK(fixture.notices.Are({ActorNoticeKind::SubobjectAdded}));
    REQUIRE(fixture.Add(actor, second.Handle()));
    REQUIRE(fixture.Add(actor, nested.Handle()));
    CHECK(fixture.Add(actor, second.Handle()).Error() == ErrorCode::AlreadyExists);
    CHECK(fixture.notices.Are({ActorNoticeKind::SubobjectAdded, ActorNoticeKind::SubobjectAdded}));

    REQUIRE(fixture.Remove(actor, second.Handle()));
    CHECK(fixture.notices.heard[0].object == second.Handle() && fixture.notices.listed[0] == 2);
    CHECK(fixture.notices.Are({ActorNoticeKind::SubobjectRemoved}));
    CHECK(fixture.Remove(actor, second.Handle()).Error() == ErrorCode::NotFound);
    const Span<const ObjectHandle> listed = world.ReplicatedSubobjects(actor);
    REQUIRE(listed.Size() == 2);
    CHECK(listed[0] == first.Handle() && listed[1] == nested.Handle());

    // Ending에서도 목록을 읽을 수 있고 정리가 끝나면 없다.
    REQUIRE(world.DestroyActor(actor));
    CHECK(fixture.Set(actor, false).Error() == ErrorCode::Destroyed);
    CHECK(fixture.Stop(actor, false).Error() == ErrorCode::Destroyed);
    CHECK(fixture.Remove(actor, first.Handle()).Error() == ErrorCode::Destroyed);
    REQUIRE(world.Tick(ReplicationStep));
    CHECK(fixture.notices.listed[0] == 2);
    CHECK(fixture.notices.Are({ActorNoticeKind::Ending, ActorNoticeKind::Ended}));
    CHECK(world.ReplicatedSubobjects(actor).IsEmpty());
}

TEST(WorldActorReplication_OnlyOwnedReplicatedObjectsCanBeAdded) {
    ReplicationWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    const ObjectHandle actor = fixture.Start(true);
    auto other = world.SpawnActor<ReplicatedActor>();
    auto part = world.AddComponent<ReplicatedComponent>(actor);
    REQUIRE(other && part);
    const auto refused = [&](ObjectHandle object) noexcept {
        auto added = fixture.Add(actor, object);
        return added ? ErrorCode::None : added.Error();
    };
    CHECK(refused(ObjectHandle{}) == ErrorCode::InvalidArgument);
    // Component는 저절로 복제한다.
    CHECK(refused(part.Value()) == ErrorCode::InvalidArgument);
    CHECK(refused(actor) == ErrorCode::InvalidArgument);
    CHECK(refused(other.Value()) == ErrorCode::InvalidArgument);
    // 다른 Actor의 객체와 아무의 것도 아닌 객체다.
    RootRef<Object> foreign = fixture.Item(other.Value(), "Foreign");
    CHECK(refused(foreign.Handle()) == ErrorCode::InvalidArgument);
    RootRef<Object> loose = fixture.Item(ObjectHandle{}, "Loose");
    CHECK(refused(loose.Handle()) == ErrorCode::InvalidArgument);
    // 복제 필드도 RPC도 없는 객체다.
    auto plain = world.Objects().NewObject<Object>(
        world.Access(), ObjectTypeIdOf<world_fixture::ConsoleProbe>(), actor, "Plain");
    REQUIRE(plain);
    CHECK(refused(plain.Value().Handle()) == ErrorCode::InvalidArgument);
    // 이미 끝난 객체다.
    RootRef<Object> gone = fixture.Item(actor, "Gone");
    const ObjectHandle goneHandle = gone.Handle();
    gone.Reset();
    REQUIRE(world.Objects().RequestDestroy(world.Access(), goneHandle));
    CHECK(refused(goneHandle) != ErrorCode::None);
    CHECK(world.ReplicatedSubobjects(actor).IsEmpty());
    CHECK(fixture.notices.Are({}));
}

// RPC는 두 쪽이 함께 가진 객체라야 닿으므로, 복제 필드가 없어도 함께 복제할 수 있다.
TEST(WorldActorReplication_ObjectsWithOnlyRpcsCanBeAdded) {
    ReplicationWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    const ObjectHandle actor = fixture.Start(true);
    auto callable = world.Objects().NewObject<Object>(world.Access(), ObjectTypeIdOf<RpcItem>(),
                                                      actor, "Callable");
    REQUIRE(callable);
    CHECK(fixture.Add(actor, callable.Value().Handle()));
    CHECK(world.ReplicatedSubobjects(actor).Size() == 1);
}

// 게임이 빼지 않고 버린 객체는 다음에 더할 때 목록에서 없어진다.
TEST(WorldActorReplication_AbandonedSubobjectsDoNotPileUp) {
    ReplicationWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    const ObjectHandle actor = fixture.Start(true);
    ObjectHandle abandoned;
    {
        RootRef<Object> item = fixture.Item(actor, "Abandoned");
        abandoned = item.Handle();
        REQUIRE(fixture.Add(actor, abandoned));
    }

    REQUIRE(world.Objects().Collect(world.Access()));
    CHECK(!world.Objects().GetOuter(world.Access(), abandoned));
    CHECK(world.ReplicatedSubobjects(actor).Size() == 1);
    fixture.notices.count = 0;
    RootRef<Object> kept = fixture.Item(actor, "Kept");
    REQUIRE(fixture.Add(actor, kept.Handle()));
    // 빠진 것도 알린다.
    CHECK((fixture.notices.heard[0].object == abandoned && fixture.notices.listed[0] == 0));
    CHECK(fixture.notices.heard[1].object == kept.Handle());
    CHECK(
        fixture.notices.Are({ActorNoticeKind::SubobjectRemoved, ActorNoticeKind::SubobjectAdded}));
    REQUIRE(world.ReplicatedSubobjects(actor).Size() == 1);
    CHECK(world.ReplicatedSubobjects(actor)[0] == kept.Handle());
}

// 필터를 바꾸면 한 번 알린다. 값은 필터를 바꿔도 남고, 같은 값을 다시 정하면 다시 물으라고 알린다.
TEST(WorldActorReplication_FiltersAreAnnounced) {
    ReplicationWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    const ObjectHandle actor = fixture.Start(true);
    const Name team = fixture.Named("Team");
    const Name stealth = fixture.Named("Stealth");
    const auto is = [&](NetFilterKind filter, Name name, uint32 data) noexcept {
        const ActorReplication settings = fixture.Settings(actor);
        return settings.enabled && settings.filter == filter && settings.filterName == name &&
               settings.filterData == data;
    };
    CHECK(is(NetFilterKind::Spatial, {}, 0));

    REQUIRE(fixture.SetFilterData(actor, 2));
    CHECK(is(NetFilterKind::Spatial, {}, 2));
    CHECK(fixture.notices.Are({ActorNoticeKind::ReplicationChanged}));
    REQUIRE(fixture.SetFilter(actor, NetFilterKind::Custom, team));
    CHECK(is(NetFilterKind::Custom, team, 2));
    CHECK(fixture.notices.Are({ActorNoticeKind::ReplicationChanged}));
    REQUIRE(fixture.SetFilter(actor, NetFilterKind::Custom, team));
    CHECK(fixture.notices.Are({}));
    REQUIRE(fixture.SetFilter(actor, NetFilterKind::Custom, stealth));
    CHECK(is(NetFilterKind::Custom, stealth, 2));
    CHECK(fixture.notices.Are({ActorNoticeKind::ReplicationChanged}));
    for (const uint32 data : {2u, 2u}) {
        REQUIRE(fixture.SetFilterData(actor, data));
        CHECK(fixture.notices.heard[0].actor == actor);
        CHECK(fixture.notices.Are({ActorNoticeKind::ReplicationFilterRepeated}));
    }

    REQUIRE(fixture.SetFilterData(actor, 0));
    CHECK(fixture.notices.Are({ActorNoticeKind::ReplicationChanged}));
    REQUIRE(fixture.SetFilterData(actor, 0));
    CHECK(fixture.notices.Are({ActorNoticeKind::ReplicationFilterRepeated}));
    // 이름을 주지 않으면 비운다.
    REQUIRE(fixture.SetFilter(actor, NetFilterKind::Always));
    CHECK(is(NetFilterKind::Always, {}, 0));
    CHECK(fixture.notices.Are({ActorNoticeKind::ReplicationChanged}));

    REQUIRE(world.DestroyActor(actor));
    CHECK(fixture.SetFilter(actor, NetFilterKind::OwnerOnly).Error() == ErrorCode::Destroyed);
    CHECK(fixture.SetFilterData(actor, 0).Error() == ErrorCode::Destroyed);
    CHECK(fixture.SetFilterData(actor, 7).Error() == ErrorCode::Destroyed);
}

// 시작하기 전에 정한 것은 알리지 않는다. 시작을 알릴 때 이미 그 값이다.
TEST(WorldActorReplication_FiltersOfUnstartedActorsAreQuiet) {
    ReplicationWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto actor = world.SpawnActorDeferred<Actor>();
    REQUIRE(actor);
    REQUIRE(fixture.Set(actor.Value(), true));
    REQUIRE(fixture.SetFilter(actor.Value(), NetFilterKind::Custom, fixture.Named("Team")));
    REQUIRE(fixture.SetFilterData(actor.Value(), 3));
    REQUIRE(fixture.SetFilterData(actor.Value(), 3));
    CHECK(fixture.notices.Are({}));
    REQUIRE(world.FinishSpawning(actor.Value()));
    REQUIRE(world.Tick(ReplicationStep));
    CHECK(fixture.notices.Are({ActorNoticeKind::Starting}));
    CHECK(fixture.Settings(actor.Value()).filterData == 3);
}

// 서버에서 받은 Actor의 복제는 클라이언트가 바꾸지 못한다.
TEST(WorldActorReplication_ReceivedActorsCannotBeChanged) {
    ReplicationWorld fixture(false);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto received = world.SpawnActorDeferred<Actor>();
    REQUIRE(received);
    REQUIRE(world.MarkActorReceived(received.Value()));
    REQUIRE(world.FinishSpawning(received.Value()));
    REQUIRE(world.Tick(ReplicationStep));
    fixture.notices.count = 0;
    RootRef<Object> item = fixture.Item(received.Value(), "Item");
    CHECK(fixture.Set(received.Value(), true).Error() == ErrorCode::InvalidArgument);
    CHECK(fixture.Stop(received.Value(), true).Error() == ErrorCode::InvalidArgument);
    CHECK(fixture.Add(received.Value(), item.Handle()).Error() == ErrorCode::InvalidArgument);
    CHECK(fixture.Remove(received.Value(), item.Handle()).Error() == ErrorCode::InvalidArgument);
    CHECK(fixture.SetFilter(received.Value(), NetFilterKind::Always).Error() ==
          ErrorCode::InvalidArgument);
    for (const uint32 data : {0u, 5u}) {
        CHECK(fixture.SetFilterData(received.Value(), data).Error() == ErrorCode::InvalidArgument);
    }

    CHECK(fixture.Settings(received.Value()) == ActorReplication{});
    CHECK(!fixture.Enabled(received.Value()));
    CHECK(world.ReplicatedSubobjects(received.Value()).IsEmpty());
    CHECK(fixture.notices.Are({}));
}

// 메모리가 없으면 목록도 알림도 바뀌지 않고, 뒤에 다시 하면 된다.
TEST(WorldActorReplication_FailedAddsLeaveNothingBehind) {
    ReplicationWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    const ObjectHandle actor = fixture.Start(true);
    RootRef<Object> item = fixture.Item(actor, "Item");
    bool added = false;
    uint32 failures = 0;
    for (uint64 attempt = 1; attempt < 16 && !added; ++attempt) {
        fixture.failing.FailOnAttempt(attempt);
        auto result = fixture.Add(actor, item.Handle());
        fixture.failing.DisableFailure();
        added = result.IsOk();
        if (!added) {
            ++failures;
            CHECK(result.Error() == ErrorCode::OutOfMemory);
            CHECK(world.ReplicatedSubobjects(actor).IsEmpty());
            CHECK(fixture.notices.Are({}));
        }
    }

    // 목록을 만드는 할당과 원소를 넣는 할당이다.
    CHECK(added && failures == 2);
    CHECK(fixture.notices.Are({ActorNoticeKind::SubobjectAdded}));
}

// World 밖(생성자 — 클래스 기본값)에서는 설정만 바꿀 수 있다.
TEST(WorldActorReplication_OutsideAWorldOnlyTheSettingChanges) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterWorldTypes(modules));
    {
        ObjectRegistry objects(allocator, types, ContextId{0x4f55545349444500ull, 1});
        auto made = objects.NewObject<Actor>(objects.OwnerAccess(), ObjectTypeIdOf<Actor>());
        REQUIRE(made);
        auto borrow = objects.Resolve<Actor>(objects.OwnerAccess(), made.Value().Handle());
        REQUIRE(borrow);
        auto value = borrow.Value().Get();
        REQUIRE(value);
        Actor& actor = *value.Value();
        REQUIRE(actor.SetReplicated(true));
        REQUIRE(actor.SetReplicationFilter(NetFilterKind::OwnerOnly));
        REQUIRE(actor.SetReplicationFilterData(4));
        REQUIRE(actor.SetReplicationFilterData(4));
        CHECK(actor.Replication().enabled);
        CHECK(actor.Replication().filter == NetFilterKind::OwnerOnly);
        CHECK(actor.Replication().filterData == 4);
        CHECK(actor.StopReplication(true).Error() == ErrorCode::InvalidArgument);
        CHECK(actor.AddReplicatedSubobject(ObjectHandle{}).Error() == ErrorCode::InvalidArgument);
        CHECK(actor.RemoveReplicatedSubobject(ObjectHandle{}).Error() ==
              ErrorCode::InvalidArgument);
    }

    CHECK(modules.Unregister().IsOk());
}

} // namespace rocks::test::world_actor_replication_tests_file
