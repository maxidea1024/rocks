#include "NetWorldReceiverTestSupport.h"

#include <Base/InitializerList.h>
#include <Object/NetApplyContext.h>
#include <Object/ObjectRegistry.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <WorldTestFixtures/ReplicatedActorFixture.generated.h>

// 받은 상태로 클라이언트 World를 만드는 규칙의 시험이다(Docs/Design/GameNetworking 6.24절).
namespace rocks::net::test::net_world_receiver_tests_file {

using world_fixture::ReplicatedActor;
using world_fixture::ReplicatedComponent;
using world_fixture::ReplicatedItem;
using world_fixture::ReplicatedPairActor;

namespace {

template <class T, class Function>
void Use(World& world, ObjectHandle object, Function&& function) noexcept {
    auto borrow = world.Objects().Resolve<T>(world.Access(), object);
    REQUIRE(borrow);
    auto value = borrow.Value().Get();
    REQUIRE(value);
    function(*value.Value());
}

} // namespace

// 서버의 Actor가 생기고 바뀌고 없어진다. 받은 Actor에는 권한이 없다.
TEST(NetWorldReceiver_FollowsTheServer) {
    WorldLink link;
    const ObjectHandle first = link.server.Spawn(ObjectTypeIdOf<ReplicatedActor>(), true);
    const ObjectHandle second = link.server.Spawn(ObjectTypeIdOf<ReplicatedActor>(), true, first);
    SetScore(*link.server.world, first, 41);
    REQUIRE(link.Step());
    const ObjectHandle mine = link.Remote(first);
    const ObjectHandle owned = link.Remote(second);
    REQUIRE((link.client.IsLive(mine) && link.client.IsLive(owned)));
    World& world = *link.client.world;
    CHECK(ScoreOf(world, mine) == 41);
    CHECK((!link.client.HasAuthority(mine) && world.IsActorReceived(mine)));
    CHECK(link.client.receiver->Find(mine) == link.server.Find(first));
    auto owner = world.With<Actor>(owned, [](Actor& value) noexcept { return value.Owner(); });
    CHECK((owner && owner.Value() == mine));

    // 다음 frame에 시작한다.
    REQUIRE(link.Step());
    CHECK(world.GetActorState(mine).Value() == ActorState::Playing);
    SetScore(*link.server.world, first, 42);
    REQUIRE(link.Step());
    CHECK(ScoreOf(world, mine) == 42);

    CHECK(link.server.world->DestroyActor(first));
    REQUIRE(link.Step());
    CHECK((!link.client.IsLive(mine) && link.client.IsLive(owned)));
    CHECK(link.client.receiver->Find(mine).IsNull());
    CHECK(link.error == ErrorCode::None);
}

// 서버가 BeginPlay를 알리기 전에 받은 것도 게임 중에 만든 Actor다. BeginPlay 뒤에 시작한다.
TEST(NetWorldReceiver_CreatesActorsBeforePlay) {
    WorldLink link(false);
    const ObjectHandle actor = link.server.Spawn(ObjectTypeIdOf<ReplicatedActor>(), true);
    REQUIRE(link.Step());
    World& world = *link.client.world;
    const ObjectHandle mine = link.Remote(actor);
    REQUIRE(link.client.IsLive(mine));
    CHECK(world.GetActorState(mine).Value() == ActorState::Initialized);
    CHECK(!world.IsActorFromLevel(mine));
    SetScore(*link.server.world, actor, 7);
    REQUIRE(link.Step());
    CHECK(ScoreOf(world, mine) == 7);
    REQUIRE(world.BeginPlay());
    REQUIRE(link.Step());
    CHECK(world.GetActorState(mine).Value() == ActorState::Playing);
}

// 클라이언트 World의 쓰레기를 모두 치운다. World가 나눠 하던 수집이 있으면 끝날 때까지 frame을
// 돌린다.
void CollectAll(WorldLink& link) noexcept {
    World& world = *link.client.world;
    for (uint32 frame = 0; frame < 300; ++frame) {
        auto collected = world.Objects().Collect(world.Access());
        if (collected) {
            return;
        }

        REQUIRE(collected.Error() == ErrorCode::Busy);
        link.client.Frame();
    }

    CHECK(false);
}

// 처음부터 가진 Component, 더한 Component, Component가 아닌 객체가 모두 제자리에 생기고 없어진다.
TEST(NetWorldReceiver_BuildsEveryPart) {
    GameLogCounter logs(NetAllocator());
    WorldLink link;
    ServerWorld& server = link.server;
    const ObjectHandle actor = server.Spawn(ObjectTypeIdOf<ReplicatedPairActor>(), true);
    REQUIRE(link.Step());
    REQUIRE(link.Step());
    const ObjectHandle mine = link.Remote(actor);
    const NetObjectId id = server.Find(actor);
    World& world = *link.client.world;
    ObjectHandle first;
    ObjectHandle second;
    Use<ReplicatedPairActor>(world, mine, [&](ReplicatedPairActor& value) noexcept {
        first = value.first.Handle();
        second = value.second.Handle();
    });
    CHECK((link.client.FindPart(id, 2) == first && link.client.FindPart(id, 3) == second));
    // 받은 component로 적는다. 엔진이 스스로 없애지 않는다.
    CHECK((world.IsComponentReceived(first) && world.IsComponentReceived(second)));

    auto added = server.world->AddComponent<ReplicatedComponent>(actor);
    REQUIRE(added);
    RootRef<Object> item = server.Item(actor);
    RootRef<Object> other = server.Item(actor);
    REQUIRE((server.AddItem(actor, item.Handle()) && server.AddItem(actor, other.Handle())));
    REQUIRE(link.Step());
    CHECK(link.client.receiver->Replication().PartCount(id) == 7);
    const ObjectHandle component = link.client.FindPart(id, 4);
    const ObjectHandle object = link.client.FindPart(id, 5);
    const ObjectHandle another = link.client.FindPart(id, 6);
    REQUIRE((!component.IsNull() && !object.IsNull() && !another.IsNull()));
    CHECK(world.GetOwningActor(component) == mine);
    CHECK(world.IsComponentReceived(component) && !world.IsComponentReceived(object));
    CHECK(world.GetComponentState(component).Value() != ComponentState::Constructed);

    // 가리키는 곳이 없어도 부분인 동안 살아 있다.
    CollectAll(link);
    CHECK(world.Objects().GetOuter(world.Access(), object).Value() == mine);

    CHECK(!world.HoldsNetObject(mine, component));
    CHECK((world.HoldsNetObject(mine, object) && !world.DropNetObject(mine, component)));
    CHECK(world.NewNetObject({}, ObjectTypeIdOf<ReplicatedItem>()).Error() ==
          ErrorCode::StaleHandle);

    // 하나씩 뺀다.
    REQUIRE(server.RemoveItem(actor, item.Handle()));
    REQUIRE(server.world->DestroyComponent(added.Value()));
    ObjectHandle plain;
    Use<ReplicatedPairActor>(*server.world, actor, [&](ReplicatedPairActor& value) noexcept {
        plain = value.first.Handle();
    });
    REQUIRE(server.world->DestroyComponent(plain));
    REQUIRE(link.Step());
    REQUIRE(link.Step());
    CollectAll(link);
    CHECK(!world.Objects().GetOuter(world.Access(), object));
    CHECK(world.Objects().GetOuter(world.Access(), another));
    CHECK((!world.GetComponentState(component) && !world.GetComponentState(first)));
    CHECK(world.GetComponentState(second));

    // Actor와 함께 놓는다.
    REQUIRE(server.world->DestroyActor(actor));
    REQUIRE(link.Step());
    REQUIRE(link.Step());
    CollectAll(link);
    CHECK(!world.Objects().GetOuter(world.Access(), another));
    // 모두 서버가 한 일이라 알릴 것이 없다.
    CHECK((logs.warnings == 0 && logs.errors == 0));
}

// 받은 Actor의 수명은 서버가 정한다. 서버가 놓으면 그때부터 이쪽에서 센다.
TEST(NetWorldReceiver_LifeSpanWaitsForTheServer) {
    GameLogCounter logs(NetAllocator());
    WorldLink link;
    const ObjectHandle kept = link.server.Spawn(ObjectTypeIdOf<ReplicatedActor>(), true);
    REQUIRE((link.Step() && link.Step()));
    const ObjectHandle mine = link.Remote(kept);
    World& world = *link.client.world;
    REQUIRE(world.With<Actor>(mine, [](Actor& value) noexcept { return value.SetLifeSpan(0.05); }));
    for (uint32 frame = 0; frame < 20; ++frame) {
        REQUIRE(link.Step());
    }

    CHECK(link.client.IsLive(mine));
    REQUIRE(link.server.Stop(kept, true));
    REQUIRE(link.Step());
    CHECK((link.client.IsLive(mine) && link.client.receiver->Find(mine).IsNull()));
    // 놓은 뒤에도 권한은 없다.
    CHECK((world.IsActorReceived(mine) && !link.client.HasAuthority(mine)));
    for (uint32 frame = 0; frame < 20; ++frame) {
        REQUIRE(link.Step());
    }

    CHECK((!world.HasActor(mine) && logs.warnings == 0));
}

// 이쪽 코드가 받은 것을 없애거나 복제 클래스를 만들면 타입마다 한 번 알린다.
TEST(NetWorldReceiver_WarnsAboutLocalChanges) {
    GameLogCounter logs(NetAllocator());
    WorldLink link;
    World& world = *link.client.world;
    ObjectHandle actors[3];
    for (ObjectHandle& actor : actors) {
        actor = link.server.Spawn(ObjectTypeIdOf<ReplicatedPairActor>(), true);
    }

    REQUIRE((link.Step() && link.Step()));
    // 평범한 로컬 Actor는 알리지 않는다.
    auto plain = world.SpawnActor<Actor>();
    REQUIRE((plain && link.Step()));
    CHECK((link.client.HasAuthority(plain.Value()) && logs.warnings == 0));

    // 받은 Actor에 더한 것과 로컬 Actor에 더한 것이 같은 타입이다.
    REQUIRE(world.AddComponent<ReplicatedComponent>(link.Remote(actors[0])));
    CHECK(logs.warnings == 1);
    REQUIRE(world.AddComponent<ReplicatedComponent>(plain.Value()));
    CHECK(logs.warnings == 1);
    REQUIRE((world.SpawnActor<ReplicatedActor>() && link.Step()));
    CHECK(logs.warnings == 2);

    // 부분 하나, 이어서 Actor 둘이다. 서버의 다음 값은 갈 곳이 없을 뿐이다.
    const NetObjectId id = link.server.Find(actors[0]);
    REQUIRE((world.DestroyComponent(link.client.FindPart(id, 2)) && link.Step()));
    CHECK(logs.warnings == 3);
    REQUIRE(world.DestroyActor(link.Remote(actors[1])));
    REQUIRE((world.DestroyActor(link.Remote(actors[2])) && link.Step() && link.Step()));
    CHECK(logs.warnings == 4);
    for (const ObjectHandle actor : actors) {
        REQUIRE(link.server.world->DestroyActor(actor));
    }

    REQUIRE((link.Step() && link.Step()));
    CHECK((logs.warnings == 4 && logs.errors == 0 && link.error == ErrorCode::None));
}

// 복제 필드가 없어도 처음부터 표지를 가진 component다.
class FlaggedComponent final : public Component {
    ROCKS_NATIVE_TYPE(FlaggedComponent, Component, 0x37d9a1c4508e4f6bull, 0x8b52e07fd6139ca4ull)

public:
    explicit FlaggedComponent(Allocator& allocator) noexcept : Component(allocator) {
        CHECK(SetReplicated(true));
    }
};

// 받은 Actor에 이쪽 코드가 더한, 표지를 가진 component도 서버에는 없다.
TEST(NetWorldReceiver_WarnsAboutFlaggedCopies) {
    GameLogCounter logs(NetAllocator());
    WorldLink link;
    link.client.typeSet.Hold(RegisterNativeClass<FlaggedComponent>(link.client.types));
    World& world = *link.client.world;
    const ObjectHandle actor = link.server.Spawn(ObjectTypeIdOf<ReplicatedActor>(), true);
    REQUIRE((link.Step() && link.Step()));
    const ObjectHandle mine = link.Remote(actor);
    REQUIRE((world.AddComponent<Component>(mine) && link.Step()));
    CHECK(logs.warnings == 0);
    REQUIRE((world.AddComponent<FlaggedComponent>(mine) && link.Step()));
    CHECK((logs.warnings == 1 && link.error == ErrorCode::None));
}

// 만들 수 없는 클래스를 부분으로 받으면 거절한다. 내용이 다르거나 망가진 서버가 보낼 수 있다.
TEST(NetWorldReceiver_RefusesWrongPartClasses) {
    WorldLink link;
    const ObjectHandle actor = link.server.Spawn(ObjectTypeIdOf<ReplicatedActor>(), true);
    REQUIRE((link.Step() && link.Step()));
    const ObjectHandle mine = link.Remote(actor);
    const NetObjectId id = link.server.Find(actor);
    // NetClientReplication이 부르는 그대로 부른다. 밖에는 감춘 상속이라 이렇게만 닿는다.
    auto& host = (NetObjectHost&)*link.client.receiver;
    const auto errorOf = [&](TypeId type) noexcept {
        return host.SpawnSubobject(id, mine, type).Error();
    };
    CHECK(errorOf(ObjectTypeIdOf<ReplicatedActor>()) == ErrorCode::InvalidArgument);
    CHECK(errorOf(ObjectTypeIdOf<Level>()) == ErrorCode::NotFound);
    CHECK(errorOf(TypeId{1, 2}) == ErrorCode::NotFound);
    auto count = link.client.world->GetComponents(mine, {});
    CHECK((count && count.Value() == 0));
}

// World가 끝나며 없앤 것은 알리지 않는다. 받는 쪽을 먼저 없애면 Actor는 남는다.
TEST(NetWorldReceiver_WorldOutlivesTheReceiver) {
    GameLogCounter logs(NetAllocator());
    for (const uint32 choice : {0u, 1u, 2u, 3u}) {
        const bool first = (choice & 1) != 0;
        // 시작하지 않은 Actor가 가진 객체도 World를 닫는 데 방해가 되지 않는다.
        WorldLink link((choice & 2) != 0);
        const ObjectHandle actor = link.server.Spawn(ObjectTypeIdOf<ReplicatedActor>(), true);
        const RootRef<Object> item = link.server.Item(actor);
        REQUIRE(link.server.AddItem(actor, item.Handle()));
        REQUIRE((link.Step() && link.Step()));
        const ObjectHandle mine = link.Remote(actor);
        REQUIRE(!link.client.FindPart(link.server.Find(actor), 2).IsNull());
        if (first) {
            link.client.receiver.Reset();
            link.client.Frame();
            CHECK(link.client.IsLive(mine));
        }

        CHECK(link.client.world->Shutdown());
    }

    CHECK(logs.warnings == 0);
}

// 어느 할당이 실패해도 다음에 모두 맞는다. 반만 만든 것이 남지 않는다.
TEST(NetWorldReceiver_RecoversFromEveryFailedAllocation) {
    for (const bool ofWorld : {false, true}) {
        uint32 failures = 0;
        bool failed = true;
        for (uint64 attempt = 1; failed; ++attempt) {
            REQUIRE(attempt < 5'000);
            WorldLink link;
            ServerWorld& server = link.server;
            const ObjectHandle actor = server.Spawn(ObjectTypeIdOf<ReplicatedPairActor>(), true);
            const ObjectHandle other = server.Spawn(ObjectTypeIdOf<ReplicatedActor>(), true, actor);
            RootRef<Object> item = server.Item(actor);
            REQUIRE(server.AddItem(actor, item.Handle()));
            REQUIRE(server.world->AddComponent<ReplicatedComponent>(actor));
            server.Frame();
            server.Send();
            rocks::test::NFailAllocator& failing = ofWorld ? link.client.objects : server.failing;
            failing.FailOnAttempt(attempt);
            (void)link.Exchange();
            failed = failing.Attempts() >= attempt;
            failures += failed ? 1 : 0;
            failing.DisableFailure();
            for (uint32 step = 0; step < 4; ++step) {
                REQUIRE(link.Step());
            }

            const NetObjectId id = server.Find(actor);
            const ObjectHandle mine = link.Remote(actor);
            REQUIRE((link.client.IsLive(mine) && link.client.IsLive(link.Remote(other))));
            CHECK(link.client.receiver->Replication().PartCount(id) == 6);
            for (uint32 part = 1; part < 6; ++part) {
                CHECK(!link.client.FindPart(id, part).IsNull());
            }

            uint32 count = 0;
            link.client.world->ForEachActor([&](ObjectHandle) noexcept { ++count; });
            uint32 expected = 0;
            server.world->ForEachActor([&](ObjectHandle) noexcept { ++expected; });
            CHECK((count == expected && link.error == ErrorCode::None));
        }

        // Actor 둘과 부분 일곱을 만드는 동안 여러 번 실패했다.
        CHECK(failures > 10);
    }
}

namespace {

// 이쪽 World가 받은 것에만 hook을 건다. 서버의 같은 타입은 그대로 둔다. 범위를 벗어나면 푼다.
struct AwakeHooks {
    using Component = Result<void> (*)(ReplicatedComponent& component, AwakeHooks& hooks) noexcept;
    using Actor = Result<void> (*)(ReplicatedActor& actor, AwakeHooks& hooks) noexcept;

    AwakeHooks(Component component, Actor actor) noexcept : onComponent(component), onActor(actor) {
        ReplicatedComponent::SetStartHook(
            [](ReplicatedComponent& value, bool awake, void* user) noexcept {
                auto& hooks = *static_cast<AwakeHooks*>(user);
                return hooks.onComponent != nullptr && awake == hooks.atAwake &&
                               !value.GetWorld().HasActorAuthority(value.GetOwner())
                           ? hooks.onComponent(value, hooks)
                           : Result<void>::Success();
            },
            this);
        ReplicatedActor::SetAwakeHook(
            [](ReplicatedActor& value, void* user) noexcept {
                auto& hooks = *static_cast<AwakeHooks*>(user);
                return hooks.onActor != nullptr &&
                               !value.GetWorld().HasActorAuthority(value.Handle())
                           ? hooks.onActor(value, hooks)
                           : Result<void>::Success();
            },
            this);
    }

    ~AwakeHooks() {
        ReplicatedComponent::SetStartHook(nullptr, nullptr);
        ReplicatedActor::SetAwakeHook(nullptr, nullptr);
    }

    AwakeHooks(const AwakeHooks&) = delete;
    AwakeHooks& operator=(const AwakeHooks&) = delete;

    Component onComponent;
    Actor onActor;
    // 거짓이면 OnRegister에서 부른다.
    bool atAwake = true;
    uint32 calls = 0;
};

Result<void> Refuse(ReplicatedComponent&, AwakeHooks& hooks) noexcept {
    ++hooks.calls;
    return Result<void>::Failure(ErrorCode::Unsupported);
}

template <ErrorCode Error>
Result<void> FailActorAs(ReplicatedActor&, AwakeHooks& hooks) noexcept {
    ++hooks.calls;
    return Result<void>::Failure(Error);
}

} // namespace

// 시작에 실패한 부분은 빠지고 나머지는 산다. 처음부터 가진 것, Actor와 함께 온 것, 나중에 온 것이
// 같다.
TEST(NetWorldReceiver_PartsThatFailToStartAreDropped) {
    WorldLink link;
    ServerWorld& server = link.server;
    AwakeHooks hooks(&Refuse, nullptr);
    const ObjectHandle pair = server.Spawn(ObjectTypeIdOf<ReplicatedPairActor>(), true);
    const ObjectHandle plain = server.Spawn(ObjectTypeIdOf<ReplicatedActor>(), true);
    REQUIRE(server.world->AddComponent<ReplicatedComponent>(plain));
    REQUIRE((link.Step() && link.Step()));
    CHECK(hooks.calls == 3);
    const NetObjectId pairId = server.Find(pair);
    const NetObjectId plainId = server.Find(plain);
    CHECK((link.client.IsLive(link.Remote(pair)) && link.client.IsLive(link.Remote(plain))));
    CHECK((link.client.FindPart(pairId, 2).IsNull() && link.client.FindPart(pairId, 3).IsNull()));
    CHECK(link.client.FindPart(plainId, 2).IsNull());

    REQUIRE(server.world->AddComponent<ReplicatedComponent>(plain));
    REQUIRE((link.Step() && link.Step()));
    CHECK((hooks.calls == 4 && link.client.FindPart(plainId, 3).IsNull()));
    // 다시 해도 같으므로 되풀이하지 않는다.
    REQUIRE((link.Step() && link.Step()));
    CHECK((hooks.calls == 4 && link.error == ErrorCode::None));

    // 뒤에 오는 값은 산 부분에만 간다.
    SetScore(*server.world, plain, 5);
    REQUIRE(link.Step());
    CHECK(ScoreOf(*link.client.world, link.Remote(plain)) == 5);
}

// 시작에 실패한 Actor는 오류 하나를 남기고 없어진다. 게임이 없앤 것으로 알리지 않는다. hook이
// Destroyed를 돌려줘도 실패다.
TEST(NetWorldReceiver_ActorsThatFailToStartAreDropped) {
    for (const bool destroyed : {false, true}) {
        GameLogCounter logs(NetAllocator());
        WorldLink link;
        AwakeHooks hooks(nullptr, destroyed ? &FailActorAs<ErrorCode::Destroyed>
                                            : &FailActorAs<ErrorCode::Unsupported>);
        const ObjectHandle actor = link.server.Spawn(ObjectTypeIdOf<ReplicatedActor>(), true);
        const ObjectHandle other = link.server.Spawn(ObjectTypeIdOf<ReplicatedPairActor>(), true);
        for (uint32 step = 0; step < 3; ++step) {
            REQUIRE(link.Step());
        }

        CHECK((hooks.calls == 1 && link.Remote(actor).IsNull()));
        CHECK(link.client.IsLive(link.Remote(other)));
        CHECK((logs.replicationErrors == 1 && logs.errors == 0));
        CHECK((logs.warnings == 0 && link.error == ErrorCode::None));
        // 뒤에 오는 값과 끝은 갈 곳이 없을 뿐이다.
        SetScore(*link.server.world, actor, 3);
        REQUIRE(link.Step());
        REQUIRE(link.server.world->DestroyActor(actor));
        REQUIRE((link.Step() && link.Step()));
        CHECK((logs.replicationErrors == 1 && logs.errors == 0));
        CHECK((logs.warnings == 0 && link.error == ErrorCode::None));
    }
}

// hook이 스스로 없앤 것은 실패가 아니다. 오류는 남지 않고 이쪽에서 없앴다는 경고만 하나 남는다.
TEST(NetWorldReceiver_HooksMayDestroyWhatTheyStart) {
    for (const bool atAwake : {true, false}) {
        GameLogCounter logs(NetAllocator());
        WorldLink link;
        AwakeHooks hooks(
            [](ReplicatedComponent& component, AwakeHooks& self) noexcept {
                ++self.calls;
                CHECK(component.GetWorld().DestroyActor(component.GetOwner()));
                return Result<void>::Success();
            },
            nullptr);
        hooks.atAwake = atAwake;
        // World가 스스로 가진 Actor다.
        uint32 own = 0;
        link.client.world->ForEachActor([&](ObjectHandle) noexcept { ++own; });
        const ObjectHandle actor = link.server.Spawn(ObjectTypeIdOf<ReplicatedPairActor>(), true);
        REQUIRE(link.Step());
        for (uint32 step = 0; step < 4; ++step) {
            REQUIRE(link.Step());
        }

        // 다시 만들지 않는다.
        CHECK((hooks.calls >= 1 && hooks.calls <= 2));
        uint32 count = 0;
        link.client.world->ForEachActor([&](ObjectHandle) noexcept { ++count; });
        CHECK(count == own);
        CHECK((logs.warnings == 1 && link.error == ErrorCode::None));
        CHECK((logs.errors == 0 && logs.replicationErrors == 0));

        // 서버가 없애면 자리가 정리된다.
        REQUIRE(link.server.world->DestroyActor(actor));
        REQUIRE((link.Step() && link.Step()));
        CHECK((logs.warnings == 1 && link.error == ErrorCode::None));
        CHECK((logs.errors == 0 && logs.replicationErrors == 0));
    }
}

// 먼저 끝낸 Actor의 hook이 같은 묶음의 다른 받은 Actor를 끝내거나 없앨 수 있다.
TEST(NetWorldReceiver_HooksMayFinishOrDestroyOtherActors) {
    for (const bool destroys : {false, true}) {
        GameLogCounter logs(NetAllocator());
        WorldLink link;
        struct Hooks : AwakeHooks {
            using AwakeHooks::AwakeHooks;
            bool destroys = false;
        } hooks(nullptr, [](ReplicatedActor& actor, AwakeHooks& self) noexcept {
            if (self.calls++ > 0) {
                return Result<void>::Success();
            }

            World& world = actor.GetWorld();
            ObjectHandle other;
            world.ForEachActor([&](ObjectHandle handle) noexcept {
                other = world.GetActorState(handle).Value() == ActorState::Constructed &&
                                handle != actor.Handle()
                            ? handle
                            : other;
            });
            if (other.IsNull()) {
                CHECK(false);
            } else if (static_cast<Hooks&>(self).destroys) {
                CHECK(world.DestroyActor(other));
            } else {
                CHECK(world.FinishSpawning(other));
            }

            return Result<void>::Success();
        });
        hooks.destroys = destroys;
        const ObjectHandle first = link.server.Spawn(ObjectTypeIdOf<ReplicatedActor>(), true);
        const ObjectHandle second = link.server.Spawn(ObjectTypeIdOf<ReplicatedActor>(), true);
        REQUIRE((link.Step() && link.Step()));
        const uint32 live = (link.client.IsLive(link.Remote(first)) ? 1 : 0) +
                            (link.client.IsLive(link.Remote(second)) ? 1 : 0);
        CHECK(live == (destroys ? 1u : 2u));
        CHECK((logs.errors == 0 && logs.replicationErrors == 0));
        CHECK(link.error == ErrorCode::None);
        CHECK(logs.warnings == (destroys ? 1u : 0u));
    }
}

// 먼저 끝낸 component의 hook이 함께 받은 다른 component를 끝내도 둘 다 산다.
TEST(NetWorldReceiver_HooksMayFinishOtherParts) {
    GameLogCounter logs(NetAllocator());
    WorldLink link;
    ServerWorld& server = link.server;
    const ObjectHandle actor = server.Spawn(ObjectTypeIdOf<ReplicatedActor>(), true);
    REQUIRE((link.Step() && link.Step()));
    REQUIRE((server.world->AddComponent<ReplicatedComponent>(actor) &&
             server.world->AddComponent<ReplicatedComponent>(actor)));
    AwakeHooks hooks(
        [](ReplicatedComponent& component, AwakeHooks& self) noexcept {
            World& world = component.GetWorld();
            if (self.calls++ > 0) {
                return Result<void>::Success();
            }

            uint32 finished = 0;
            ObjectHandle all[4];
            auto count = world.GetComponents(component.GetOwner(), all);
            CHECK(count && count.Value() == 2);
            for (const ObjectHandle other : all) {
                auto state = world.GetComponentState(other);
                if (other != component.Handle() && state &&
                    state.Value() == ComponentState::Constructed) {
                    CHECK(world.FinishAddingComponent(other));
                    ++finished;
                }
            }

            CHECK(finished == 1);
            return Result<void>::Success();
        },
        nullptr);
    REQUIRE((link.Step() && link.Step()));
    CHECK(hooks.calls == 2);
    const NetObjectId id = server.Find(actor);
    for (const uint32 part : {2u, 3u}) {
        const ObjectHandle component = link.client.FindPart(id, part);
        auto state = link.client.world->GetComponentState(component);
        CHECK((state && state.Value() == ComponentState::Playing));
    }

    CHECK((logs.warnings == 0 && logs.errors == 0 && logs.replicationErrors == 0));
    CHECK(link.error == ErrorCode::None);
}

// 켜짐과 숨김의 효과는 받은 단계 안에서 난다. 다음 Tick을 기다리지 않는다(6.22절).
TEST(NetWorldReceiver_EffectsShowInTheSameStep) {
    WorldLink link;
    const ObjectHandle actor = link.server.Spawn(ObjectTypeIdOf<ReplicatedActor>(), true);
    REQUIRE((link.Step() && link.Step()));
    const ObjectHandle mine = link.Remote(actor);
    CHECK(!link.client.world->IsActorHiddenInGame(mine));
    REQUIRE(link.server.world->With<Actor>(
        actor, [](Actor& value) noexcept { return value.SetActorHiddenInGame(true); }));
    link.server.Frame();
    REQUIRE(link.Exchange());
    CHECK(link.client.world->IsActorHiddenInGame(mine));
}

// 놓은 Actor는 이쪽 것이다. 놓을 메모리가 없었으면 다시 놓는다. 그때까지 받은 것으로 친다.
TEST(NetWorldReceiver_ReleasingIsRetried) {
    uint32 retried = 0;
    bool failed = true;
    for (uint64 attempt = 1; failed; ++attempt) {
        REQUIRE(attempt < 1'000);
        GameLogCounter logs(NetAllocator());
        WorldLink link;
        const ObjectHandle actor = link.server.Spawn(ObjectTypeIdOf<ReplicatedActor>(), true);
        const RootRef<Object> item = link.server.Item(actor);
        REQUIRE(link.server.AddItem(actor, item.Handle()));
        REQUIRE((link.Step() && link.Step()));
        const ObjectHandle mine = link.Remote(actor);
        const ObjectHandle object = link.client.FindPart(link.server.Find(actor), 2);
        World& world = *link.client.world;
        REQUIRE((!object.IsNull() && world.HoldsNetObject(mine, object)));
        REQUIRE(
            world.With<Actor>(mine, [](Actor& value) noexcept { return value.SetLifeSpan(0.05); }));
        REQUIRE(link.server.Stop(actor, true));
        link.server.Frame();
        link.client.Frame();
        // 메모리가 없는 동안에는 몇 번이고 놓지 못한다.
        link.client.objects.FailFromAttempt(attempt);
        (void)link.Exchange();
        failed = link.client.objects.Attempts() >= attempt;
        link.client.objects.DisableFailure();
        // 서버가 놓은 것은 메모리와 상관없다.
        CHECK(link.client.receiver->Find(mine).IsNull());
        CHECK((link.client.IsLive(mine) && !world.HoldsNetObject(mine, object)));
        retried += failed ? 1 : 0;
        for (uint32 step = 0; step < 20; ++step) {
            REQUIRE(link.Step());
        }

        CHECK((!world.HasActor(mine) && logs.warnings == 0 && logs.errors == 0));
        CHECK(link.error == ErrorCode::None);
    }

    CHECK(retried > 0);
}

namespace {

// 받은 값의 알림을 센다. 0은 Actor, 1은 Component, 2는 그 밖의 객체다.
struct HeardChanges {
    HeardChanges() noexcept {
        world_fixture::SetReplicatedHook(
            [](Object& object, TypeId type, void* user) noexcept {
                auto& self = *static_cast<HeardChanges*>(user);
                const uint32 kind = type == ObjectTypeIdOf<ReplicatedActor>()       ? 0
                                    : type == ObjectTypeIdOf<ReplicatedComponent>() ? 1
                                                                                    : 2;
                const NetApplyContext& context = NetApplyContext::Current();
                CHECK(context.object == object.Handle());
                ++(context.beforeBeginPlay ? self.early : self.playing)[kind];
            },
            this);
    }

    ~HeardChanges() {
        world_fixture::SetReplicatedHook(nullptr, nullptr);
    }

    HeardChanges(const HeardChanges&) = delete;
    HeardChanges& operator=(const HeardChanges&) = delete;

    bool Is(const uint32 (&heard)[3], uint32 each) const noexcept {
        return heard[0] == each && heard[1] == each && heard[2] == each;
    }

    uint32 early[3] = {};
    uint32 playing[3] = {};
};

// object의 int32 복제 필드 name에 value를 쓰고 바뀐 것으로 표시한다.
template <class T>
void Write(World& world, ObjectHandle object, int32 T::* member, StringView name,
           int32 value) noexcept {
    Use<T>(world, object, [&](T& target) noexcept { target.*member = value; });
    auto type = world.Objects().AcquireType(world.Access(), object);
    REQUIRE(type);
    for (const FieldSchema& field : type.Value().Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            CHECK(world.Objects().MarkNetDirty(world.Access(), object, field.id));
        }
    }
}

} // namespace

// 바뀐 값의 알림은 Actor, Component, 그 밖의 객체에 모두 오고, 시작하기 전인지도 맞게 안다.
TEST(NetWorldReceiver_EveryKindOfPartHearsChanges) {
    HeardChanges heard;
    WorldLink link(false);
    ServerWorld& server = link.server;
    const ObjectHandle actor = server.Spawn(ObjectTypeIdOf<ReplicatedActor>(), true);
    auto component = server.world->AddComponent<ReplicatedComponent>(actor);
    REQUIRE(component);
    const RootRef<Object> item = server.Item(actor);
    REQUIRE(server.AddItem(actor, item.Handle()));
    REQUIRE((link.Step() && link.Step()));
    const auto change = [&](int32 value) noexcept {
        World& world = *server.world;
        Write(world, actor, &ReplicatedActor::score, "score", value);
        Write(world, component.Value(), &ReplicatedComponent::charge, "charge", value);
        Write(world, item.Handle(), &ReplicatedItem::count, "count", value);
        REQUIRE(link.Step());
    };
    // 처음 값이 기본값과 같으면 알리지 않는다.
    CHECK((heard.Is(heard.early, 0) && heard.Is(heard.playing, 0)));
    change(4);
    CHECK((heard.Is(heard.early, 1) && heard.Is(heard.playing, 0)));
    REQUIRE((link.client.world->BeginPlay() && link.Step()));
    change(5);
    CHECK((heard.Is(heard.early, 1) && heard.Is(heard.playing, 1)));

    // 이쪽에서 없앤 Actor에는 알리지 않는다.
    REQUIRE(link.client.world->DestroyActor(link.Remote(actor)));
    change(6);
    CHECK((heard.Is(heard.early, 1) && heard.Is(heard.playing, 1)));
}

// 기본 부분의 수가 서버와 다르면 만들지 않는다. 콘텐츠가 다른 것이라 다시 해도 같다.
TEST(NetWorldReceiver_DifferentPartCountsAreRefused) {
    GameLogCounter logs(NetAllocator());
    WorldLink link;
    uint32 own = 0;
    link.client.world->ForEachActor([&](ObjectHandle) noexcept { ++own; });
    // World가 모르는 등록이다. 기본 부분 둘을 빼고 알린다.
    const ObjectHandle actor = link.server.Spawn(ObjectTypeIdOf<ReplicatedPairActor>(), false);
    REQUIRE(link.Step()); // 복제하지 않는 새 Actor를 본 뒤다. 그때 등록한 것이 있으면 뺀다
    REQUIRE(link.server.Server().Register({.root = actor}, {}));
    REQUIRE((link.Step() && link.Step()));
    CHECK(link.client.receiver->Replication().HasTypeMismatch());
    uint32 count = 0;
    link.client.world->ForEachActor([&](ObjectHandle) noexcept { ++count; });
    CHECK((count == own && logs.errors > 0));
}

// 놓거나 뺀 객체를 아무도 가리키지 않으면 World가 스스로 치운다.
TEST(NetWorldReceiver_DroppedObjectsAreCollected) {
    for (const bool releases : {false, true}) {
        WorldLink link;
        const ObjectHandle actor = link.server.Spawn(ObjectTypeIdOf<ReplicatedActor>(), true);
        const RootRef<Object> item = link.server.Item(actor);
        REQUIRE(link.server.AddItem(actor, item.Handle()));
        REQUIRE((link.Step() && link.Step()));
        World& world = *link.client.world;
        const ObjectHandle mine = link.Remote(actor);
        const ObjectHandle object = link.client.FindPart(link.server.Find(actor), 2);
        REQUIRE(world.HoldsNetObject(mine, object));
        // 받은 동안에는 아무도 가리키지 않아도 산다.
        CollectAll(link);
        CHECK(world.Objects().GetOuter(world.Access(), object));
        REQUIRE((releases ? link.server.Stop(actor, true)
                          : link.server.RemoveItem(actor, item.Handle())));
        REQUIRE(link.Step());
        CHECK((!world.HoldsNetObject(mine, object) && link.client.IsLive(mine)));
        bool gone = false;
        for (uint32 frame = 0; frame < 2'000 && !gone; ++frame) {
            link.client.Frame();
            gone = !world.Objects().GetOuter(world.Access(), object);
        }

        CHECK((gone && link.client.IsLive(mine)));
    }
}

// 서버가 처음부터 뺀 기본 부분은 이쪽이 만든 것이 아니다.
TEST(NetWorldReceiver_MissingBasePartsAreNotLocal) {
    GameLogCounter logs(NetAllocator());
    WorldLink link;
    World& world = *link.server.world;
    const ObjectHandle actor = link.server.Spawn(ObjectTypeIdOf<ReplicatedPairActor>(), true);
    ObjectHandle second;
    Use<ReplicatedPairActor>(
        world, actor, [&](ReplicatedPairActor& value) noexcept { second = value.second.Handle(); });
    REQUIRE(world.DestroyComponent(second));
    REQUIRE((link.Step() && link.Step() && link.Step()));
    const NetObjectId id = link.server.Find(actor);
    CHECK(link.client.IsLive(link.Remote(actor)));
    CHECK((!link.client.FindPart(id, 2).IsNull() && link.client.FindPart(id, 3).IsNull()));
    CHECK((logs.warnings == 0 && logs.errors == 0 && link.error == ErrorCode::None));
}

// 놓은 뒤에 시작하는 Actor와 그 부분은 알리지 않는다. 이쪽이 하는 일이 틀리지 않는다.
TEST(NetWorldReceiver_ReleasedActorsAreLocal) {
    GameLogCounter logs(NetAllocator());
    WorldLink link(false);
    const ObjectHandle actor = link.server.Spawn(ObjectTypeIdOf<ReplicatedPairActor>(), true);
    REQUIRE((link.Step() && link.Step()));
    const ObjectHandle mine = link.Remote(actor);
    REQUIRE(link.server.Stop(actor, true));
    REQUIRE((link.Step() && link.client.receiver->Find(mine).IsNull()));
    World& world = *link.client.world;
    REQUIRE((world.BeginPlay() && link.Step()));
    CHECK(world.GetActorState(mine).Value() == ActorState::Playing);
    REQUIRE(world.AddComponent<ReplicatedComponent>(mine));
    REQUIRE((world.DestroyActor(mine) && link.Step()));
    CHECK((!link.client.IsLive(mine) && logs.warnings == 0 && logs.errors == 0));
}

// 받은 것은 언제 받아도 실행 중에 생긴 객체다. World가 시작하기 전이어도 저장에 들지 않는다.
TEST(NetWorldReceiver_ReceivedObjectsAreRuntimeObjects) {
    for (const bool playing : {false, true}) {
        WorldLink link(playing);
        const ObjectHandle actor = link.server.Spawn(ObjectTypeIdOf<ReplicatedActor>(), true);
        const RootRef<Object> item = link.server.Item(actor);
        auto borrow = link.server.world->Objects().Resolve<ReplicatedItem>(
            link.server.world->Access(), item.Handle());
        REQUIRE(borrow);
        borrow.Value().Get().Value()->count = 9;
        borrow.Value().Reset();
        REQUIRE(link.server.AddItem(actor, item.Handle()));
        REQUIRE((link.Step() && link.Step()));
        World& world = *link.client.world;
        const ObjectHandle mine = link.Remote(actor);
        const ObjectHandle object = link.client.FindPart(link.server.Find(actor), 2);
        CHECK(world.Objects().GetOrigin(world.Access(), mine).Value() == ObjectOrigin::Runtime);
        CHECK(world.Objects().GetOrigin(world.Access(), object).Value() == ObjectOrigin::Runtime);
        // 객체의 값도 온다.
        Use<ReplicatedItem>(world, object,
                            [](ReplicatedItem& value) noexcept { CHECK(value.count == 9); });
    }
}

} // namespace rocks::net::test::net_world_receiver_tests_file
