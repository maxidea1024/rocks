#include "NetPlacementTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Memory/BinnedAllocator.h>
#include <NetBase/NetMemory.h>
#include <Platform/PlatformMath.h>
#include <NetGame/NetTransform.generated.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>
#include <WorldTestFixtures/ReplicatedActorFixture.generated.h>

// 서버가 Actor의 배치를 정하고 쓰는 규칙의 시험이다(Docs/Design/GameNetworking 6.28–6.30절).
namespace rocks::net::test::net_placement_writer_tests_file {

using world_fixture::PlacedActor;
using world_fixture::PlacedMount;

namespace {

ObjectHandle SpawnPlaced(ServerWorld& server, bool replicated = true) noexcept {
    return server.Spawn(ObjectTypeIdOf<PlacedActor>(), replicated);
}

// 등록한 Actor의 배치가 이 모드이고, 붙었으면 이 Actor에 이 종류로 붙었는지다. PlacedActor의
// 루트는 선언 subobject다.
bool Is(ServerWorld& server, ObjectHandle actor, NetPlacementMode mode, ObjectHandle parent = {},
        NetPlacementTarget target = NetPlacementTarget::Declared) noexcept {
    const NetPlacement placement = PlacementOf(server, actor);
    return placement.mode == mode && placement.parent.Handle() == parent &&
           placement.target == (parent.IsNull() ? NetPlacementTarget::Root : target);
}

Result<void> SetFollows(ServerWorld& server, ObjectHandle actor, bool follows) noexcept {
    return server.world->With<Actor>(
        actor, [follows](Actor& value) noexcept { return value.SetReplicateTransform(follows); });
}

} // namespace

// 붙은 곳마다 가리키는 방법이 다르다. 가리킬 수 없으면 월드 값으로 보내고 한 번 알린다.
TEST(NetPlacementWriter_EveryTargetIsNamed) {
    ServerWorld server;
    GameLogCounter logs(server.allocator);
    World& world = *server.world;
    const ObjectHandle parent = SpawnPlaced(server);
    const ObjectHandle child = SpawnPlaced(server);
    const ObjectHandle rootless = server.Spawn(ObjectTypeIdOf<Actor>(), true);
    MoveActor(world, parent, Vec3d(1000.0, 0.0, 0.0));
    MoveActor(world, child, Vec3d(5.0, 6.0, 7.0));
    server.Frame();
    server.Send();
    CHECK((Is(server, child, NetPlacementMode::World) && PlacementOf(server, child).Follows()));
    CHECK(PlacementOf(server, child).location == Vec3d(5.0, 6.0, 7.0));
    CHECK(Is(server, rootless, NetPlacementMode::None));

    AttachActor(world, child, RootOf(world, parent));
    server.Send();
    CHECK(Is(server, child, NetPlacementMode::Attached, parent));
    CHECK(PlacementOf(server, child).location == Vec3d(5.0, 6.0, 7.0));

    AttachActor(world, child, MountOf(world, parent), "Grip");
    server.Send();
    CHECK(Is(server, child, NetPlacementMode::Attached, parent, NetPlacementTarget::Part));
    CHECK(PlacementOf(server, child).part.Handle() == MountOf(world, parent));
    auto grip = server.names.TryIntern(StringView("Grip"));
    CHECK((grip && PlacementOf(server, child).socket == grip.Value()));

    AttachActor(world, child, ArmOf(world, parent));
    server.Send();
    CHECK(Is(server, child, NetPlacementMode::Attached, parent, NetPlacementTarget::Declared));
    CHECK(
        (PlacementOf(server, child).declared == 2 && PlacementOf(server, child).socket == Name{}));

    // 실행 중에 만든, 복제하지 않는 component다.
    auto plain = world.AddComponent<SceneComponent>(parent);
    REQUIRE(plain);
    AttachActor(world, child, plain.Value());
    server.Send();
    CHECK((Is(server, child, NetPlacementMode::World) && logs.warnings == 1));
    AttachActor(world, child, RootOf(world, parent));
    AttachActor(world, child, plain.Value());
    server.Send();
    CHECK((logs.warnings == 1 && logs.errors == 0));

    // 자기 Actor의 다른 component에 붙은 루트다.
    auto stand = world.AddComponent<SceneComponent>(child);
    REQUIRE(stand);
    AttachActor(world, child, stand.Value());
    server.Send();
    CHECK((Is(server, child, NetPlacementMode::World) && logs.warnings == 1));
}

// 부모의 루트가 바뀌어도 붙은 component를 그대로 가리킨다. 루트로만 가리킬 수 있던 것은 다시
// 정한다.
TEST(NetPlacementWriter_ParentsMayChangeTheirRoot) {
    ServerWorld server;
    World& world = *server.world;
    const auto setRoot = [&](ObjectHandle actor, ObjectHandle component) noexcept {
        CHECK(world.With<Actor>(actor, [component](Actor& value) noexcept {
            return value.SetRootComponent(component);
        }));
    };
    const ObjectHandle parent = SpawnPlaced(server);
    const ObjectHandle child = SpawnPlaced(server);
    const ObjectHandle base = RootOf(world, parent);
    AttachActor(world, child, base);
    server.Frame();
    server.Send();
    CHECK((Is(server, child, NetPlacementMode::Attached, parent) &&
           PlacementOf(server, child).declared == 1));
    setRoot(parent, ArmOf(world, parent));
    server.Send();
    CHECK((Is(server, child, NetPlacementMode::Attached, parent) &&
           PlacementOf(server, child).declared == 1));

    // 실행 중에 만든, 복제하지 않는 루트다.
    const ObjectHandle late = server.Spawn(ObjectTypeIdOf<Actor>(), true);
    server.Frame();
    auto first = world.AddComponent<SceneComponent>(late);
    auto second = world.AddComponent<SceneComponent>(late);
    REQUIRE((first && second));
    setRoot(late, first.Value());
    AttachActor(world, child, first.Value());
    server.Send();
    CHECK(Is(server, child, NetPlacementMode::Attached, late, NetPlacementTarget::Root));
    setRoot(late, second.Value());
    server.Send();
    CHECK(Is(server, child, NetPlacementMode::World));
    setRoot(late, first.Value());
    server.Send();
    CHECK(Is(server, child, NetPlacementMode::Attached, late, NetPlacementTarget::Root));
}

// 서로의 다른 component에 붙으면 하나는 월드 값으로 간다. 둘 다 기다리면 나타나지 않는다. 한쪽이
// 떨어지면 다른 쪽은 건드리지 않아도 붙은 값으로 돌아간다.
TEST(NetPlacementWriter_ActorsNeverWaitForEachOther) {
    for (const uint32 count : {2u, 3u}) {
        ServerWorld server;
        World& world = *server.world;
        ObjectHandle actors[3];
        ObjectHandle stands[3];
        for (uint32 index = 0; index < count; ++index) {
            actors[index] = SpawnPlaced(server);
            auto stand = world.AddComponent<PlacedMount>(actors[index]);
            REQUIRE(stand);
            stands[index] = stand.Value();
        }

        for (uint32 index = 0; index < count; ++index) {
            AttachActor(world, actors[index], stands[(index + 1) % count]);
        }

        server.Frame();
        for (uint32 pass = 0; pass < 3; ++pass) {
            server.Send();
            uint32 attached = 0;
            for (uint32 index = 0; index < count; ++index) {
                attached += Is(server, actors[index], NetPlacementMode::Attached,
                               actors[(index + 1) % count], NetPlacementTarget::Part);
            }

            CHECK(attached == count - 1);
        }

        DetachActor(world, actors[0]);
        server.Send();
        server.Send();
        CHECK(Is(server, actors[0], NetPlacementMode::World));
        for (uint32 index = 1; index < count; ++index) {
            CHECK(Is(server, actors[index], NetPlacementMode::Attached, actors[(index + 1) % count],
                     NetPlacementTarget::Part));
        }
    }
}

// 보낼 수 없는 socket 이름이 배치 전체를 막지 않는다.
TEST(NetPlacementWriter_UnsendableSocketsUseTheWorld) {
    ServerWorld server;
    GameLogCounter logs(server.allocator);
    World& world = *server.world;
    const ObjectHandle parent = SpawnPlaced(server);
    const ObjectHandle child = SpawnPlaced(server);
    // 합치지 않은 글자(NFC가 아님)다.
    AttachActor(world, child, ArmOf(world, parent), "e\xCC\x81");
    MoveActor(world, child, Vec3d(5.0, 0.0, 0.0));
    server.Frame();
    server.Send();
    CHECK((Is(server, child, NetPlacementMode::World) && logs.errors == 1));
    MoveActor(world, parent, Vec3d(10.0, 0.0, 0.0));
    server.Send();
    CHECK(PlacementOf(server, child).location == LocationOf(world, child));
    CHECK(logs.errors == 1);
    AttachActor(world, child, ArmOf(world, parent), "Grip");
    server.Send();
    CHECK(Is(server, child, NetPlacementMode::Attached, parent));
}

// 부모가 복제되기 시작하거나 끝나면, 자식을 건드리지 않아도 자식의 배치가 바뀐다.
TEST(NetPlacementWriter_ParentsMayComeAndGo) {
    ServerWorld server;
    World& world = *server.world;
    const ObjectHandle parent = SpawnPlaced(server, false);
    const ObjectHandle child = SpawnPlaced(server);
    MoveActor(world, parent, Vec3d(100.0, 0.0, 0.0));
    MoveActor(world, child, Vec3d(1.0, 2.0, 3.0));
    AttachActor(world, child, RootOf(world, parent));
    server.Frame();
    server.Send();
    CHECK((Is(server, child, NetPlacementMode::World) &&
           PlacementOf(server, child).location == Vec3d(101.0, 2.0, 3.0)));
    // 월드 값으로 보내는 동안에는 부모가 움직일 때마다 다시 정한다.
    for (const double x : {200.0, 300.0, 400.0}) {
        MoveActor(world, parent, Vec3d(x, 0.0, 0.0));
        server.Send();
        CHECK(PlacementOf(server, child).location == Vec3d(x + 1.0, 2.0, 3.0));
    }

    REQUIRE(server.SetReplicated(parent, true));
    server.Send();
    CHECK((Is(server, child, NetPlacementMode::Attached, parent) &&
           PlacementOf(server, child).location == Vec3d(1.0, 2.0, 3.0)));
    REQUIRE(server.SetReplicated(parent, false));
    server.Send();
    CHECK(Is(server, child, NetPlacementMode::World));
    REQUIRE(server.SetReplicated(parent, true));
    server.Send();
    CHECK(Is(server, child, NetPlacementMode::Attached, parent));
    // 끝낸 부모는 복제 중이 아니다.
    REQUIRE(server.Stop(parent, true));
    server.Send();
    CHECK((Is(server, child, NetPlacementMode::World) &&
           PlacementOf(server, child).location == Vec3d(401.0, 2.0, 3.0)));
}

// 부분으로 더하고 빼는 것도 가리킬 수 있는지를 바꾼다.
TEST(NetPlacementWriter_PartsMayComeAndGo) {
    ServerWorld server;
    World& world = *server.world;
    const ObjectHandle parent = SpawnPlaced(server);
    const ObjectHandle child = SpawnPlaced(server);
    server.Frame();
    auto added = world.AddComponentDeferred<PlacedMount>(parent);
    REQUIRE(added);
    REQUIRE(world.With<SceneComponent>(added.Value(), [&](SceneComponent& scene) noexcept {
        return scene.AttachTo(RootOf(world, parent), AttachmentRules::KeepRelativeTransform());
    }));
    AttachActor(world, child, added.Value());
    server.Send();
    CHECK(Is(server, child, NetPlacementMode::World));
    REQUIRE(world.FinishAddingComponent(added.Value()));
    server.Send();
    CHECK(Is(server, child, NetPlacementMode::Attached, parent, NetPlacementTarget::Part));
    // 없어지는 component의 자식은 그 부모로 옮겨진다.
    REQUIRE(world.DestroyComponent(added.Value()));
    server.Frame();
    server.Frame();
    server.Send();
    CHECK(Is(server, child, NetPlacementMode::Attached, parent));
    CHECK(PlacementOf(server, child).declared == 1);
}

// 자식을 받는 연결이 모두 부모도 받을 때만 붙은 채로 보낸다.
TEST(NetPlacementWriter_ReceiversMustSeeTheParent) {
    ServerWorld server;
    World& world = *server.world;
    const uint32 one = server.Connect();
    const uint32 two = server.Connect();
    const ObjectHandle first = server.Spawn(ObjectTypeIdOf<Actor>(), false);
    const ObjectHandle second = server.Spawn(ObjectTypeIdOf<Actor>(), false);
    const ObjectHandle parent = SpawnPlaced(server);
    const ObjectHandle child = SpawnPlaced(server);
    REQUIRE((server.SetOwner(parent, first) && server.SetOwner(child, first)));
    AttachActor(world, child, RootOf(world, parent));
    server.Frame();
    const auto send = [&]() noexcept {
        server.replication->SyncPlayer(one, first, {});
        server.replication->SyncPlayer(two, second, {});
        server.Send();
    };
    send();
    CHECK(Is(server, child, NetPlacementMode::Attached, parent));
    REQUIRE(server.Configure(parent, NetFilterKind::OwnerOnly, false));
    send();
    CHECK(Is(server, child, NetPlacementMode::World));
    REQUIRE(server.Configure(child, NetFilterKind::OwnerOnly, false));
    send();
    CHECK(Is(server, child, NetPlacementMode::Attached, parent));
    // 소유 연결만 바뀌어도 다시 정한다. 한 패스에 서로 엇갈려도 같다.
    REQUIRE(server.SetOwner(parent, second));
    send();
    CHECK(Is(server, child, NetPlacementMode::World));
    REQUIRE((server.SetOwner(parent, first) && server.SetOwner(child, second)));
    send();
    CHECK(Is(server, child, NetPlacementMode::World));
    REQUIRE(server.SetOwner(child, first));
    send();
    CHECK(Is(server, child, NetPlacementMode::Attached, parent));
    // 범위를 나간 뒤에도 남는 자식은 부모가 그렇지 않으면 혼자 남는다.
    REQUIRE(server.Configure(child, NetFilterKind::OwnerOnly, true));
    send();
    CHECK(Is(server, child, NetPlacementMode::World));

    REQUIRE((server.Configure(child, NetFilterKind::Always, false) &&
             server.Configure(parent, NetFilterKind::Always, false)));
    send();
    CHECK(Is(server, child, NetPlacementMode::Attached, parent));
    auto group = server.Server().AddGroup("Team");
    REQUIRE(group);
    REQUIRE(server.replication->SetActorGroup(parent, group.Value()));
    send();
    CHECK(Is(server, child, NetPlacementMode::World));
    REQUIRE(server.replication->SetActorGroup(child, group.Value()));
    send();
    CHECK(Is(server, child, NetPlacementMode::Attached, parent));
    CHECK(server.replication->SetActorGroup({}, group.Value()).Error() == ErrorCode::NotFound);
}

// 켜고 끌 때마다 횟수가 오르고, 꺼진 동안에는 언제나 월드 값이다. 순간이동은 따로 센다.
TEST(NetPlacementWriter_CountersTellWhatChanged) {
    ServerWorld server;
    World& world = *server.world;
    const ObjectHandle parent = SpawnPlaced(server);
    const ObjectHandle child = SpawnPlaced(server);
    MoveActor(world, parent, Vec3d(50.0, 0.0, 0.0));
    AttachActor(world, child, RootOf(world, parent));
    server.Frame();
    server.Send();
    uint8 follows = PlacementOf(server, child).follows;
    CHECK(PlacementOf(server, child).Follows());
    for (uint32 round = 0; round < NetPlacement::CounterCount + 2; ++round) {
        const bool on = round % 2 == 1;
        REQUIRE(SetFollows(server, child, on));
        server.Send();
        follows = NetPlacement::NextCount(follows);
        CHECK((PlacementOf(server, child).follows == follows &&
               PlacementOf(server, child).Follows() == on));
        CHECK(on ? Is(server, child, NetPlacementMode::Attached, parent)
                 : Is(server, child, NetPlacementMode::World));
    }

    // 한 패스 안에서 되돌리면 바뀐 것이 없다.
    REQUIRE((SetFollows(server, child, true) && SetFollows(server, child, false)));
    REQUIRE(SetFollows(server, child, PlacementOf(server, child).Follows()));
    server.Send();
    CHECK(PlacementOf(server, child).follows == follows);

    const uint8 teleports = PlacementOf(server, parent).teleports;
    MoveActor(world, parent, Vec3d(60.0, 0.0, 0.0));
    server.Send();
    CHECK(PlacementOf(server, parent).teleports == teleports);
    for (uint32 move = 0; move < 3; ++move) {
        world.MarkActorMoved(parent, true); // 한 패스에 여러 번이어도 한 번이다
    }

    server.Send();
    CHECK(PlacementOf(server, parent).teleports == NetPlacement::NextCount(teleports));
}

// 유한하지 않은 자리는 앞의 값을 지키고 한 번 알린다. 모드는 바뀐다.
TEST(NetPlacementWriter_InvalidPlacesKeepTheLastOne) {
    ServerWorld server;
    GameLogCounter logs(server.allocator);
    World& world = *server.world;
    const ObjectHandle parent = SpawnPlaced(server);
    const ObjectHandle actor = SpawnPlaced(server);
    MoveActor(world, actor, Vec3d(10.0, 20.0, 30.0));
    server.Frame();
    server.Send();
    const double infinity = platform::PlatformMath::Infinity<double>();
    // setter는 이런 값을 거절한다. 속도만 그대로 받는다.
    REQUIRE(world.With<SceneComponent>(RootOf(world, actor), [&](SceneComponent& scene) noexcept {
        scene.SetComponentVelocity(Vec3d(infinity, 0.0, 0.0));
    }));
    server.Send();
    server.Send();
    CHECK((logs.errors == 1 && PlacementOf(server, actor).location == Vec3d(10.0, 20.0, 30.0)));
    AttachActor(world, actor, RootOf(world, parent));
    server.Send();
    CHECK((Is(server, actor, NetPlacementMode::Attached, parent) && logs.errors == 1));

    // 상대 값은 유한해도 곱하면 넘친다. 자리만 앞의 것이고 모드는 새것이다.
    const ObjectHandle hidden = SpawnPlaced(server, false);
    MoveActor(world, actor, Vec3d(1.0e200, 0.0, 0.0));
    AttachActor(world, actor, RootOf(world, hidden));
    server.Send();
    CHECK((Is(server, actor, NetPlacementMode::World) &&
           PlacementOf(server, actor).location == Vec3d(1.0e200, 0.0, 0.0)));
    REQUIRE(world.With<SceneComponent>(RootOf(world, hidden), [](SceneComponent& scene) noexcept {
        return scene.SetRelativeScale(Vec3d(1.0e200, 1.0, 1.0));
    }));
    server.Send();
    CHECK((Is(server, actor, NetPlacementMode::World) &&
           PlacementOf(server, actor).location == Vec3d(1.0e200, 0.0, 0.0)));
}

// 등록하는 자리에서 이미 지금 자리를 안다. 다음 Update가 실패해도 원점이 나가지 않는다.
TEST(NetPlacementWriter_RegisteredActorsKnowTheirPlace) {
    ServerWorld server;
    World& world = *server.world;
    const ObjectHandle actor = SpawnPlaced(server, false);
    MoveActor(world, actor, Vec3d(10.0, 20.0, 30.0));
    server.Frame();
    REQUIRE(server.SetReplicated(actor, true));
    CHECK((Is(server, actor, NetPlacementMode::World) && PlacementOf(server, actor).Follows()));
    CHECK(PlacementOf(server, actor).location == Vec3d(10.0, 20.0, 30.0));
}

// 배치를 쓰다 어느 할당이 실패해도 다음 송신에 맞는다.
TEST(NetPlacementWriter_FailedAllocationsAreRetried) {
    uint32 failures = 0;
    uint32 returns = 0;
    bool reached = true;
    for (uint64 attempt = 1; reached; ++attempt) {
        REQUIRE(attempt < 2'000);
        ServerWorld server;
        World& world = *server.world;
        (void)server.Connect();
        const ObjectHandle parent = SpawnPlaced(server);
        const ObjectHandle child = SpawnPlaced(server);
        server.Send();
        server.failing.FailOnAttempt(attempt);
        server.Frame();
        server.Send();
        AttachActor(world, child, ArmOf(world, parent), "Grip");
        REQUIRE(SetFollows(server, parent, false));
        world.MarkActorMoved(parent, true);
        server.Send();
        reached = server.failing.Attempts() >= attempt;
        failures += reached ? 1 : 0;
        server.failing.DisableFailure();
        // 쓰지 못한 것은 다시 붙은 것이라는 것까지 되돌려 적는다.
        Array<MovedActor> returned(server.allocator);
        REQUIRE(world.TakeMovedActors(returned));
        for (const MovedActor& moved : returned) {
            CHECK(moved.isRelinked);
            world.MarkActorMoved(moved);
        }

        returns += returned.IsEmpty() ? 0 : 1;
        server.Send();
        server.Send();
        CHECK(Is(server, child, NetPlacementMode::Attached, parent, NetPlacementTarget::Declared));
        CHECK((!PlacementOf(server, parent).Follows() && PlacementOf(server, child).Follows()));
        CHECK(world.WantsActorReplication(parent));
    }

    CHECK((failures > 5 && returns != 0));
}

// 한 패스에 두 번째로 꺼내다 어디서 메모리가 모자라도, 적힌 것은 모두 적힌 그대로 World에 남는다.
TEST(NetPlacementWriter_FailedTakesGiveEverythingBack) {
    constexpr uint32 Count = 40;
    uint32 failures = 0;
    uint32 unnoted = 0;
    // 목록 둘을 패스마다 바꿔 쓴다. 큰 것이 어느 쪽에 있어도 같다.
    for (const uint32 passes : {1u, 2u}) {
        bool reached = true;
        for (uint64 attempt = 1; reached; ++attempt) {
            ServerWorld server;
            World& world = *server.world;
            NetPlacementWriter& placements = server.replication->Placements();
            ObjectHandle actors[Count];
            for (ObjectHandle& actor : actors) {
                actor = SpawnPlaced(server);
            }

            server.Frame();
            for (uint32 pass = 0; pass < passes; ++pass) {
                server.Send();
            }

            MoveActor(world, actors[0], Vec3d(1.0, 0.0, 0.0));
            auto first = placements.Take();
            REQUIRE((first && first.Value().Size() == 1));
            for (uint32 index = 0; index < Count; ++index) {
                world.MarkActorMoved(MovedActor{.actor = actors[index],
                                                .teleported = index % 5 == 0,
                                                .ownMoved = index % 2 == 0,
                                                .isRelinked = index % 3 == 0});
            }

            server.failing.FailOnAttempt(attempt);
            const bool taken = placements.Take().IsOk();
            reached = server.failing.Attempts() >= attempt;
            server.failing.DisableFailure();
            // 두 번 꺼냈을 수 있는 것을 적을 자리가 없으면 꺼낸 채로 둔다. 그 패스는 한 단계씩
            // 쓴다.
            CHECK((taken || reached));
            unnoted += taken && reached ? 1 : 0;
            Array<MovedActor> left(server.allocator);
            REQUIRE(world.TakeMovedActors(left));
            REQUIRE(left.Size() == (taken ? 0 : Count));
            for (uint32 index = 0; index < left.Size(); ++index) {
                CHECK((left[index].actor == actors[index] &&
                       left[index].teleported == (index % 5 == 0) &&
                       left[index].ownMoved == (index % 2 == 0) &&
                       left[index].isRelinked == (index % 3 == 0)));
                world.MarkActorMoved(left[index]);
            }

            failures += reached ? 1 : 0;
            server.Send();
        }
    }

    // 꺼낼 자리를 잡다가, 앞의 것에 이을 자리를 잡다가 모자랐다.
    CHECK((failures >= 4 && unnoted == 2));
}

// 많은 Actor를 한 번에 등록한 뒤에 그 목록들을 끝까지 쥐지 않는다. PlacedActor에는 따로 보내는
// component가 하나 있다.
TEST(NetPlacementWriter_ABurstIsGivenBack) {
    constexpr usize Count = NetListTrim::LeastItems + 100;
    for (const TypeId type : {ObjectTypeIdOf<Actor>(), ObjectTypeIdOf<PlacedActor>()}) {
        ServerWorld server({}, false);
        BinnedAllocator heap(server.allocator);
        ScopedNetAllocatorOverride scope(heap);
        REQUIRE(server.Open());
        for (usize index = 0; index < Count; ++index) {
            REQUIRE(!server.Spawn(type, true).IsNull());
        }

        const ObjectHandle placed = SpawnPlaced(server);
        const ObjectHandle one = server.Spawn(type, true);
        server.Frame();
        server.Send();
        const uint64 burst = heap.Stats().liveBytes;
        for (uint32 pass = 0; pass < NetListTrim::Window * 2; ++pass) {
            server.Send();
        }

        // 바뀐 상태의 목록도 함께 줄어든다. 움직인 Actor의 큰 목록은 처음부터 하나다.
        const usize states =
            Count * server.Server().Parts(server.Find(one)).Size() * sizeof(NetStateRef);
        const usize components =
            type == ObjectTypeIdOf<PlacedActor>() ? Count * sizeof(MovedComponent) : 0;
        const uint64 given = burst - heap.Stats().liveBytes;
        CHECK(given >= states + components + Count * sizeof(MovedActor));
        CHECK(given < states + components + Count * sizeof(MovedActor) * 2);
        MoveActor(*server.world, placed, Vec3d(5.0, 0.0, 0.0));
        server.Send();
        CHECK(PlacementOf(server, placed).location == Vec3d(5.0, 0.0, 0.0));
        server.replication.Reset();
    }
}

// 복제를 풀거나 닫으면 World에 남기는 것이 없다. 다시 열면 처음부터다.
TEST(NetPlacementWriter_NothingIsLeftBehind) {
    ServerWorld server;
    World& world = *server.world;
    const ObjectHandle actor = SpawnPlaced(server);
    server.Frame();
    server.Send();
    const auto transform = [&]() noexcept {
        return server.Server().Parts(server.Find(actor))[1].object;
    };
    const ObjectHandle first = transform();
    REQUIRE(world.HoldsNetObject(actor, first));
    REQUIRE(server.SetReplicated(actor, false));
    CHECK(!world.HoldsNetObject(actor, first));
    REQUIRE(server.SetReplicated(actor, true));
    const ObjectHandle second = transform();
    CHECK((second != first && world.HoldsNetObject(actor, second)));
    server.replication.Reset();
    CHECK(!world.HoldsNetObject(actor, second));
    // 추적하지 않으므로 적히지 않는다.
    MoveActor(world, actor, Vec3d(1.0, 0.0, 0.0));
    Array<MovedActor> moved(server.allocator);
    REQUIRE(world.TakeMovedActors(moved));
    CHECK(moved.IsEmpty());
    REQUIRE(server.Open());
    server.Send();
    CHECK(PlacementOf(server, actor).location == Vec3d(1.0, 0.0, 0.0));
}

} // namespace rocks::net::test::net_placement_writer_tests_file
