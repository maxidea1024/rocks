#include "NetPlacementTestSupport.h"

#include <Base/InitializerList.h>
#include <NetGame/NetTransform.generated.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Movement/ProjectileMovementComponent.generated.h>
#include <World/Movement/ProjectileMovementComponent.h>
#include <World/SceneComponent.generated.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>

// 서버의 위치와 붙이기가 클라이언트에 그대로 보이는지의 시험이다(Docs/Design/GameNetworking
// 6.31–6.33·6.36절).
namespace rocks::net::test::net_transform_tests_file {

using world_fixture::LateRootActor;
using world_fixture::PlacedActor;
using world_fixture::PlacedMount;
using world_fixture::PlacedRoot;

namespace {

// 이쪽 World의 PlacedActor에만 hook을 건다. 범위를 벗어나면 푼다.
struct ClientHooks {
    using Function = Result<void> (*)(PlacedActor& actor, PlacedActor::Moment moment,
                                      ClientHooks& hooks) noexcept;

    ClientHooks(PlacementLink& link, Function function) noexcept : link(link), function_(function) {
        PlacedActor::SetHook(
            [](PlacedActor& actor, PlacedActor::Moment moment, void* user) noexcept {
                auto& hooks = *static_cast<ClientHooks*>(user);
                return &actor.GetWorld() == hooks.link.client.world.Get()
                           ? hooks.function_(actor, moment, hooks)
                           : Result<void>::Success();
            },
            this);
    }

    ~ClientHooks() {
        PlacedActor::SetHook(nullptr, nullptr);
    }

    ClientHooks(const ClientHooks&) = delete;
    ClientHooks& operator=(const ClientHooks&) = delete;

    PlacementLink& link;
    uint32 calls = 0;
    // 시험이 정하고 적는 것이다.
    ObjectHandle target{};
    Vec3d places[3]{};

private:
    Function function_;
};

Result<void> NotePlace(PlacedActor& actor, PlacedActor::Moment moment,
                       ClientHooks& hooks) noexcept {
    ++hooks.calls;
    hooks.places[static_cast<usize>(moment)] = actor.ActorLocation();
    // 시작하는 코드부터 서버가 옮기는 것으로 안다.
    CHECK(actor.GetWorld().IsActorMovedByServer(actor.Handle()));
    return Result<void>::Success();
}

void SetScore(World& world, ObjectHandle actor, int32 score) noexcept {
    REQUIRE(world.With<PlacedActor>(actor,
                                    [score](PlacedActor& value) noexcept { value.score = score; }));
    auto type = world.Objects().AcquireType(world.Access(), actor);
    REQUIRE(type);
    for (const FieldSchema& field : type.Value().Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == StringView("score")) {
            CHECK(world.Objects().MarkNetDirty(world.Access(), actor, field.id));
        }
    }
}

} // namespace

// 처음부터 받은 자리에 있다. 등록하고 깨우는 코드가 원점을 보지 않는다.
TEST(NetTransform_ActorsStartWhereTheServerHasThem) {
    PlacementLink link;
    ClientHooks hooks(link, &NotePlace);
    const ObjectHandle parent = link.Add();
    const ObjectHandle child = link.Add();
    MoveActor(link.Server(), parent, Vec3d(300.0, 20.0, 10.0));
    REQUIRE(link.Step());
    CHECK(hooks.calls == 4);
    MoveActor(link.Server(), child, Vec3d(1.0, 2.0, 3.0));
    AttachActor(link.Server(), child, ArmOf(link.Server(), parent), "Grip");
    REQUIRE(link.Step());
    CHECK((link.Matches(parent) && link.Matches(child)));

    // 붙은 채로 처음 온다.
    const ObjectHandle late = link.Add();
    MoveActor(link.Server(), late, Vec3d(-4.0, 5.0, 6.0));
    AttachActor(link.Server(), late, ArmOf(link.Server(), parent), "Grip");
    REQUIRE(link.Step());
    CHECK(link.Matches(late));
    const Vec3d expected = LocationOf(link.Server(), late);
    CHECK((IsNear(hooks.places[0], expected, WorldTolerance) &&
           IsNear(hooks.places[1], expected, WorldTolerance)));

    for (const bool atRegister : {true, false}) {
        LateRootActor::SetRootAtRegister(atRegister);
        const ObjectHandle rooted = link.Add(ObjectTypeIdOf<LateRootActor>());
        MoveActor(link.Server(), rooted, Vec3d(70.0, 80.0, 90.0));
        REQUIRE(link.Step());
        CHECK(link.Matches(rooted));
    }

    const ObjectHandle rootless = link.Add(ObjectTypeIdOf<Actor>());
    REQUIRE(link.Step());
    CHECK(link.Matches(rootless));
}

// OnAwake가 옮기거나 루트를 바꿔도 끝낸 뒤에는 받은 자리다.
TEST(NetTransform_AwakeCodeDoesNotWin) {
    for (const bool swapsRoot : {false, true}) {
        PlacementLink link;
        ClientHooks hooks(link, swapsRoot
                                    ? +[](PlacedActor& actor, PlacedActor::Moment moment,
                                          ClientHooks&) noexcept {
                                          return moment == PlacedActor::Moment::Awake
                                                     ? actor.SetRootComponent(actor.arm.Handle())
                                                     : Result<void>::Success();
                                      }
                                    : +[](PlacedActor& actor, PlacedActor::Moment moment,
                                          ClientHooks&) noexcept {
                                          if (moment == PlacedActor::Moment::Awake) {
                                              MoveActor(actor.GetWorld(), actor.Handle(),
                                                        Vec3d(-999.0, 0.0, 0.0));
                                          }

                                          return Result<void>::Success();
                                      });
        const ObjectHandle actor = link.Add();
        MoveActor(link.Server(), actor, Vec3d(300.0, 20.0, 10.0));
        link.Settle(2);
        CHECK(link.Matches(actor));
    }
}

// 이동, 속도, 멈춤이 모두 온다.
TEST(NetTransform_MovesAndStopsArrive) {
    PlacementLink link;
    const ObjectHandle actor = link.Add();
    link.Settle();
    const auto setVelocity = [&](const Vec3d& velocity) noexcept {
        REQUIRE(link.Server().With<SceneComponent>(
            RootOf(link.Server(), actor),
            [&](SceneComponent& scene) noexcept { scene.SetComponentVelocity(velocity); }));
    };
    setVelocity(Vec3d(600.0, 0.0, 0.0));
    for (uint32 step = 1; step <= 5; ++step) {
        MoveActor(link.Server(), actor, Vec3d(10.0 * step, 0.0, 0.0));
        REQUIRE(link.Step());
        CHECK(link.Matches(actor));
        CHECK(VelocityOf(link.Client(), link.Remote(actor)) == Vec3d(600.0, 0.0, 0.0));
    }

    setVelocity(Vec3d());
    REQUIRE(link.Step());
    CHECK((link.Matches(actor) && VelocityOf(link.Client(), link.Remote(actor)) == Vec3d()));

    // 크기와 회전도 간다.
    REQUIRE(link.Server().With<SceneComponent>(
        RootOf(link.Server(), actor), [](SceneComponent& scene) noexcept {
            return scene.SetRelativeScale(Vec3d(2.0, 3.0, 4.0)) &&
                   scene.SetRelativeRotation(world_fixture::PlacedArm::Grip().rotation);
        }));
    REQUIRE(link.Step());
    const Transform found = RelativeOf(link.Client(), RootOf(link.Client(), link.Remote(actor)));
    CHECK((found.scale == Vec3d(2.0, 3.0, 4.0) &&
           AngularDistance(found.rotation, world_fixture::PlacedArm::Grip().rotation) < 0.01));
}

// 어디에 붙어도 같은 component에 붙는다. 떼도 제자리다.
TEST(NetTransform_AttachmentsFollowTheServer) {
    GameLogCounter logs(NetAllocator());
    PlacementLink link;
    World& server = link.Server();
    const ObjectHandle first = link.Add();
    const ObjectHandle second = link.Add();
    const ObjectHandle child = link.Add();
    MoveActor(server, first, Vec3d(200.0, 0.0, 0.0));
    MoveActor(server, second, Vec3d(0.0, 200.0, 0.0));
    MoveActor(server, child, Vec3d(3.0, 4.0, 5.0));
    // 부모의 크기는 자식의 상대 크기에 섞이지 않는다.
    REQUIRE(server.With<SceneComponent>(RootOf(server, second), [](SceneComponent& scene) noexcept {
        return scene.SetRelativeScale(Vec3d(2.0, 2.0, 2.0));
    }));
    auto added = server.AddComponent<PlacedMount>(second);
    REQUIRE(added);
    link.Settle();
    const ObjectHandle targets[] = {RootOf(server, first), ArmOf(server, second),
                                    MountOf(server, second), added.Value(), RootOf(server, second)};
    for (const ObjectHandle target : targets) {
        for (const StringView socket : {StringView("Grip"), StringView()}) {
            AttachActor(server, child, target, socket);
            REQUIRE(link.Step());
            CHECK(link.Matches(child));
            MoveActor(server, second, LocationOf(server, second) + Vec3d(0.0, 0.0, 10.0));
            REQUIRE(link.Step());
            CHECK((link.Matches(child) && link.Matches(second)));
        }
    }

    // 없는 socket이면 그 component의 원점이다. 위의 Grip 하나와 여기의 둘을 한 번 알린다.
    AttachActor(server, child, RootOf(server, first), "Missing");
    REQUIRE(link.Step());
    CHECK((link.Matches(child) && logs.warnings == 1));
    DetachActor(server, child);
    REQUIRE(link.Step());
    CHECK((link.Matches(child) &&
           ParentOf(link.Client(), RootOf(link.Client(), link.Remote(child))).IsNull()));
    CHECK((logs.errors == 0 && link.error == ErrorCode::None));
}

// 성분마다 부모를 따르지 않을 수 있다. 처음 만들 때도, 나중에 바꿔도 같다.
TEST(NetTransform_AbsolutePartsAreKept) {
    PlacementLink link;
    World& server = link.Server();
    const ObjectHandle parent = link.Add();
    MoveActor(server, parent, Vec3d(500.0, 0.0, 0.0));
    for (uint32 flags = 0; flags < 8; ++flags) {
        const ObjectHandle child = link.Add();
        MoveActor(server, child, Vec3d(10.0, 0.0, 0.0));
        AttachActor(server, child, ArmOf(server, parent), "Grip");
        const auto set = [&](uint32 value) noexcept {
            REQUIRE(server.With<SceneComponent>(
                RootOf(server, child), [value](SceneComponent& scene) noexcept {
                    return scene.SetAbsolute((value & 1) != 0, (value & 2) != 0, (value & 4) != 0);
                }));
        };
        set(flags);
        REQUIRE(link.Step());
        CHECK(link.Matches(child));
        set(7 - flags);
        REQUIRE(link.Step());
        CHECK(link.Matches(child));
    }
}

// 부모의 생성을 잃으면 자식은 나타나지 않고 기다린다. 원점에 보이지 않는다.
TEST(NetTransform_ChildrenWaitForLostParents) {
    PlacementLink link;
    ClientHooks hooks(link, &NotePlace);
    const ObjectHandle parent = link.Add();
    MoveActor(link.Server(), parent, Vec3d(300.0, 0.0, 0.0));
    link.server.Frame();
    HeldPacket lost;
    link.Hold(lost);
    const ObjectHandle child = link.Add();
    const ObjectHandle grandchild = link.Add();
    AttachActor(link.Server(), child, MountOf(link.Server(), parent));
    AttachActor(link.Server(), grandchild, ArmOf(link.Server(), child), "Grip");
    REQUIRE((link.Step() && link.Step()));
    CHECK(hooks.calls == 0);
    CHECK((link.Remote(parent).IsNull() && !link.Remote(child).IsNull()));
    CHECK(link.Resolve(lost, false) == false);
    REQUIRE(link.Exchange());
    CHECK(hooks.calls == 6);
    CHECK((link.Matches(parent) && link.Matches(child) && link.Matches(grandchild)));
    // 마지막에 시작한 것은 맨 아래의 것이고 이미 제자리를 보았다.
    CHECK(IsNear(hooks.places[1], LocationOf(link.Server(), grandchild), WorldTolerance));
}

// 붙이거나 떼는 레코드를 잃고 다음 이동만 와도 상대 값을 월드 값으로 읽지 않는다.
TEST(NetTransform_LostAttachmentsNeverMixValues) {
    for (const bool detaches : {false, true}) {
        PlacementLink link;
        World& server = link.Server();
        const ObjectHandle parent = link.Add();
        const ObjectHandle child = link.Add();
        MoveActor(server, parent, Vec3d(5'000.0, 0.0, 0.0));
        REQUIRE(
            server.With<SceneComponent>(RootOf(server, parent), [](SceneComponent& scene) noexcept {
                return scene.SetRelativeScale(Vec3d(3.0, 3.0, 3.0));
            }));
        MoveActor(server, child, Vec3d(10.0, 0.0, 0.0));
        if (detaches) {
            AttachActor(server, child, RootOf(server, parent));
        }

        link.Settle();
        REQUIRE(link.Matches(child));
        const Vec3d before = LocationOf(link.Client(), link.Remote(child));
        if (detaches) {
            DetachActor(server, child);
        } else {
            AttachActor(server, child, RootOf(server, parent));
        }

        HeldPacket lost;
        link.Hold(lost);
        CHECK(LocationOf(link.Client(), link.Remote(child)) == before);
        MoveActor(server, child,
                  RelativeOf(server, RootOf(server, child)).translation + Vec3d(0.0, 1.0, 0.0));
        REQUIRE(link.Step());
        CHECK(link.Matches(child));
        (void)link.Resolve(lost, false);
        REQUIRE(link.Step());
        CHECK(link.Matches(child));
    }
}

// 있던 자식이 아직 오지 않은 새 부모로 가면 제자리에 서서 기다린다. 옛 부모를 따라가지 않는다.
TEST(NetTransform_ChildrenStandStillUntilTheNewParentArrives) {
    PlacementLink link;
    World& server = link.Server();
    const ObjectHandle old = link.Add();
    const ObjectHandle child = link.Add();
    AttachActor(server, child, RootOf(server, old));
    link.Settle();
    const ObjectHandle next = link.Add();
    MoveActor(server, next, Vec3d(700.0, 0.0, 0.0));
    link.server.Frame();
    HeldPacket lost;
    link.Hold(lost);
    const Vec3d before = LocationOf(link.Client(), link.Remote(child));
    AttachActor(server, child, RootOf(server, next));
    REQUIRE(link.Step());
    MoveActor(server, old, Vec3d(0.0, 400.0, 0.0));
    link.Settle();
    CHECK((link.Matches(old) && link.Remote(next).IsNull()));
    CHECK(LocationOf(link.Client(), link.Remote(child)) == before);
    (void)link.Resolve(lost, false);
    link.Settle();
    CHECK((link.Matches(next) && link.Matches(child)));
}

// 서로의 위아래가 바뀌어도 풀린다. 어느 쪽의 레코드를 잃어도 같다.
TEST(NetTransform_SwappedParentsSettle) {
    for (const uint32 lostFirst : {0u, 1u, 2u}) {
        PlacementLink link;
        World& server = link.Server();
        const ObjectHandle upper = link.Add();
        const ObjectHandle lower = link.Add();
        MoveActor(server, upper, Vec3d(100.0, 0.0, 0.0));
        MoveActor(server, lower, Vec3d(10.0, 0.0, 0.0));
        AttachActor(server, lower, RootOf(server, upper));
        link.Settle();
        DetachActor(server, lower);
        HeldPacket held;
        if (lostFirst == 1) {
            link.Hold(held);
        }

        AttachActor(server, upper, RootOf(server, lower));
        if (lostFirst == 2) {
            link.Hold(held);
            MoveActor(server, upper, Vec3d(20.0, 0.0, 0.0));
        }

        REQUIRE(link.Step());
        if (lostFirst != 0) {
            (void)link.Resolve(held, false);
        }

        if (lostFirst == 1) {
            // 위의 것이 아래로 가라는 값만 왔다. 이쪽에서는 아직 고리라 서서 기다린다.
            CHECK(ParentOf(link.Client(), RootOf(link.Client(), link.Remote(upper))).IsNull());
        }

        link.Settle();
        CHECK((link.Matches(upper) && link.Matches(lower)));
    }
}

// 이쪽 게임 코드가 만든 고리는 이쪽에서 떼어 푼다. 서버의 배치가 이긴다.
TEST(NetTransform_LocalAttachmentsYield) {
    for (const uint32 kind : {0u, 1u, 2u}) {
        PlacementLink link;
        World& server = link.Server();
        World& client = link.Client();
        const ObjectHandle parent = link.Add();
        const ObjectHandle child = link.Add();
        MoveActor(server, parent, Vec3d(100.0, 0.0, 0.0));
        if (kind == 2) {
            REQUIRE(link.SetFollows(parent, false));
        }

        link.Settle();
        const ObjectHandle mine = link.Remote(child);
        ObjectHandle between = link.Remote(parent);
        if (kind == 1) {
            // 받지 않은 Actor가 사이에 있다.
            auto local = client.SpawnActor<PlacedActor>();
            REQUIRE(local);
            AttachActor(client, link.Remote(parent), RootOf(client, local.Value()));
            between = local.Value();
        }

        AttachActor(client, between, RootOf(client, mine));
        AttachActor(server, child, RootOf(server, parent));
        link.Settle();
        CHECK(ParentOf(client, RootOf(client, mine)) == RootOf(client, link.Remote(parent)));
        CHECK((kind == 2 || link.Matches(child)));
        // 떼인 것은 그 자리에 남는다.
        CHECK(ParentOf(client, RootOf(client, between)).IsNull());
    }
}

// 이쪽 게임 코드가 서버의 부모에서 떼어 온 component나, 서버에서 루트가 없는 Actor의 루트가 고리를
// 만들어도 그것을 뗀다. 서버가 그 배치를 다시 보내지 않으므로 기다리면 풀리지 않는다.
TEST(NetTransform_LocalPartsYield) {
    for (const bool rootless : {false, true}) {
        PlacementLink link;
        World& server = link.Server();
        World& client = link.Client();
        const ObjectHandle parent = link.Add();
        const ObjectHandle child = link.Add();
        MoveActor(server, parent, Vec3d(100.0, 0.0, 0.0));
        if (rootless) {
            link.Settle();
            REQUIRE(server.With<Actor>(
                parent, [](Actor& value) noexcept { return value.SetRootComponent({}); }));
        }

        link.Settle();
        const ObjectHandle mine = link.Remote(child);
        const ObjectHandle arm = ArmOf(client, link.Remote(parent));
        const ObjectHandle taken = rootless ? BaseOf(client, link.Remote(parent)) : arm;
        const ObjectHandle root = RootOf(client, mine);
        REQUIRE(client.With<SceneComponent>(taken, [root](SceneComponent& scene) noexcept {
            return scene.AttachTo(root, AttachmentRules::KeepRelativeTransform());
        }));
        AttachActor(server, child, ArmOf(server, parent));
        link.Settle();
        CHECK((ParentOf(client, root) == arm && ParentOf(client, taken).IsNull()));
        CHECK((!rootless || link.Matches(child)));
    }
}

// 이쪽 게임이 부모를 계층의 한도까지 깊이 붙여 두면 자식을 붙일 수 없다. 붙었을 자리에 두고 한 번
// 알린다.
TEST(NetTransform_TooDeepParentsLeaveTheChildInPlace) {
    PlacementLink link;
    World& server = link.Server();
    World& client = link.Client();
    const ObjectHandle parent = link.Add();
    const ObjectHandle child = link.Add();
    MoveActor(server, parent, Vec3d(100.0, 0.0, 0.0));
    MoveActor(server, child, Vec3d(10.0, 0.0, 0.0));
    link.Settle();
    auto local = client.SpawnActor<PlacedActor>();
    REQUIRE(local);
    // 아래로 이어 붙인다. 위에 끼우면 붙일 때마다 모두가 움직인다.
    Array<ObjectHandle> chain(link.client.allocator);
    REQUIRE(chain.TryPushBack(RootOf(client, local.Value())));
    while (chain.Size() < SceneComponent::MaxHierarchyDepth) {
        auto next = client.AddComponent<SceneComponent>(local.Value());
        REQUIRE(next);
        const ObjectHandle above = chain[chain.Size() - 1];
        REQUIRE(client.With<SceneComponent>(next.Value(), [above](SceneComponent& scene) noexcept {
            return scene.AttachTo(above, AttachmentRules::KeepRelativeTransform());
        }));
        REQUIRE(chain.TryPushBack(next.Value()));
    }

    const ObjectHandle remoteParent = link.Remote(parent);
    AttachActor(client, remoteParent, chain[chain.Size() - 1]);
    REQUIRE(!ParentOf(client, RootOf(client, remoteParent)).IsNull());
    GameLogCounter logs(link.client.allocator);
    AttachActor(server, child, RootOf(server, parent));
    link.Settle();
    const ObjectHandle mine = link.Remote(child);
    CHECK((logs.errors == 1 && ParentOf(client, RootOf(client, mine)).IsNull()));
    CHECK(IsNear(LocationOf(client, mine), Vec3d(110.0, 0.0, 0.0), LocalTolerance));
    // 부모가 돌아온 뒤 다시 받으면 붙는다.
    MoveActor(server, parent, Vec3d(200.0, 0.0, 0.0));
    link.Settle();
    MoveActor(server, child, Vec3d(20.0, 0.0, 0.0));
    link.Settle();
    CHECK((link.Matches(parent) && link.Matches(child) && logs.errors == 1));
    // 아래부터 없앤다. 위부터 없애면 남은 것이 모두 움직인다.
    while (chain.Size() > 1) {
        CHECK(client.DestroyComponent(chain[chain.Size() - 1]));
        REQUIRE(chain.TryRemoveAt(chain.Size() - 1));
    }
}

// 부모가 끝나거나 없어져도 자식은 튀지 않는다.
TEST(NetTransform_ChildrenOutliveTheirParent) {
    for (const uint32 kind : {0u, 1u, 2u}) {
        PlacementLink link;
        World& server = link.Server();
        const ObjectHandle parent = link.Add();
        const ObjectHandle child = link.Add();
        MoveActor(server, parent, Vec3d(1'000.0, 0.0, 0.0));
        MoveActor(server, child, Vec3d(10.0, 0.0, 0.0));
        AttachActor(server, child, ArmOf(server, parent));
        link.Settle();
        const Vec3d expected = LocationOf(link.Client(), link.Remote(child));
        if (kind == 0) {
            REQUIRE(server.DestroyActor(parent));
        } else {
            REQUIRE(link.server.Stop(parent, kind == 1));
        }

        for (uint32 step = 0; step < 4; ++step) {
            REQUIRE(link.Step());
            CHECK(IsNear(LocationOf(link.Client(), link.Remote(child)), expected, WorldTolerance));
        }

        CHECK(link.Matches(child));
    }
}

// 이쪽에 없는 component에 붙으면 부모의 루트를 따라간다. 나머지는 그대로다.
TEST(NetTransform_LostTargetsFallBackToTheRoot) {
    for (const bool declared : {true, false}) {
        GameLogCounter logs(NetAllocator());
        PlacementLink link;
        World& server = link.Server();
        World& client = link.Client();
        const ObjectHandle parent = link.Add();
        const ObjectHandle child = link.Add();
        const ObjectHandle other = link.Add();
        MoveActor(server, parent, Vec3d(100.0, 0.0, 0.0));
        link.Settle();
        const ObjectHandle mine = link.Remote(parent);
        REQUIRE(client.DestroyComponent(declared ? ArmOf(client, mine) : MountOf(client, mine)));
        link.client.Frame();
        for (const ObjectHandle actor : {child, other}) {
            AttachActor(server, actor, declared ? ArmOf(server, parent) : MountOf(server, parent),
                        "Grip");
        }

        link.Settle();
        for (const ObjectHandle actor : {child, other}) {
            CHECK(ParentOf(client, RootOf(client, link.Remote(actor))) == RootOf(client, mine));
        }

        CHECK(logs.errors == 1);
        MoveActor(server, parent, Vec3d(300.0, 0.0, 0.0));
        link.Settle();
        CHECK(
            IsNear(LocationOf(client, link.Remote(child)), Vec3d(300.0, 0.0, 0.0), WorldTolerance));
    }
}

// 부모에 루트도 없으면 지금 자리에 붙지 않은 채 있다. 끝없이 기다리지 않는다.
TEST(NetTransform_LostTargetsWithoutARootStayInPlace) {
    GameLogCounter logs(NetAllocator());
    PlacementLink link;
    World& server = link.Server();
    World& client = link.Client();
    const ObjectHandle parent = link.Add(ObjectTypeIdOf<Actor>());
    auto mount = server.AddComponent<PlacedMount>(parent);
    REQUIRE(mount);
    const ObjectHandle child = link.Add();
    MoveActor(server, child, Vec3d(30.0, 0.0, 0.0));
    link.Settle();
    const ObjectHandle mine = link.Remote(child);
    const ObjectHandle part = link.RemoteOf(mount.Value());
    REQUIRE(!part.IsNull());
    REQUIRE(client.DestroyComponent(part));
    link.client.Frame();
    AttachActor(server, child, mount.Value());
    link.Settle();
    CHECK(ParentOf(client, RootOf(client, mine)).IsNull());
    CHECK((IsNear(LocationOf(client, mine), Vec3d(30.0, 0.0, 0.0), LocalTolerance) &&
           logs.errors == 1));
    DetachActor(server, child);
    link.Settle();
    CHECK(link.Matches(child));
}

// 시작하지 못한 부분에 붙은 자식도 나타난다. 실행 중에 더한 부분도 같다.
TEST(NetTransform_PartsThatFailToStartAreReplacedByTheRoot) {
    for (const bool added : {false, true}) {
        GameLogCounter logs(NetAllocator());
        PlacementLink link;
        World& server = link.Server();
        World& client = link.Client();
        PlacedMount::SetAwakeHook(
            [](PlacedMount& mount, void* user) noexcept {
                return &mount.GetWorld() == user ? Result<void>::Failure(ErrorCode::Unsupported)
                                                 : Result<void>::Success();
            },
            &client);
        const ObjectHandle parent = link.Add();
        const ObjectHandle child = link.Add();
        ObjectHandle target = MountOf(server, parent);
        if (added) {
            auto mount = server.AddComponent<PlacedMount>(parent);
            REQUIRE(mount);
            target = mount.Value();
        }

        AttachActor(server, child, target);
        link.Settle();
        PlacedMount::SetAwakeHook(nullptr, nullptr);
        REQUIRE(
            (link.client.IsLive(link.Remote(parent)) && link.client.IsLive(link.Remote(child))));
        CHECK(ParentOf(client, RootOf(client, link.Remote(child))) ==
              RootOf(client, link.Remote(parent)));
        CHECK(logs.errors == 1);
    }
}

// 같은 묶음의 통지는 모두 새 자리를 본다.
TEST(NetTransform_NoticesSeeTheNewPlaces) {
    PlacementLink link;
    World& server = link.Server();
    const ObjectHandle first = link.Add();
    const ObjectHandle second = link.Add();
    link.Settle();
    ClientHooks hooks(
        link, [](PlacedActor& actor, PlacedActor::Moment moment, ClientHooks& self) noexcept {
            if (moment == PlacedActor::Moment::Score) {
                self.places[self.calls++] = LocationOf(actor.GetWorld(), self.target);
            }

            return Result<void>::Success();
        });
    // 먼저 읽는 것도 나중 것의 새 자리를 본다.
    for (const bool firstLooks : {true, false}) {
        hooks.target = link.Remote(firstLooks ? second : first);
        hooks.calls = 0;
        SetScore(server, firstLooks ? first : second, firstLooks ? 1 : 2);
        const Vec3d place(firstLooks ? 50.0 : 90.0, 0.0, 0.0);
        MoveActor(server, firstLooks ? second : first, place);
        REQUIRE(link.Step());
        CHECK((hooks.calls == 1 && IsNear(hooks.places[0], place, LocalTolerance)));
    }
}

// 옮기는 동안 도는 게임 코드가 자기·부모·자식을 없애거나 옮기거나 루트를 바꿔도 어긋나지 않는다.
TEST(NetTransform_MoveNoticesMayChangeAnything) {
    enum class Deed : uint8 {
        DestroySelf,
        DestroyParent,
        DestroyChild,
        MoveSelf,
        AttachParentHere,
        ChangeRoot,
        Count,
    };
    for (uint32 deed = 0; deed < static_cast<uint32>(Deed::Count); ++deed) {
        PlacementLink link;
        World& server = link.Server();
        const ObjectHandle parent = link.Add();
        const ObjectHandle self = link.Add();
        const ObjectHandle child = link.Add();
        MoveActor(server, parent, Vec3d(100.0, 0.0, 0.0));
        AttachActor(server, child, RootOf(server, self));
        link.Settle();
        struct Act {
            Deed deed;
            ObjectHandle parent;
            ObjectHandle self;
            ObjectHandle child;
            uint32 calls = 0;
        } act{static_cast<Deed>(deed), link.Remote(parent), link.Remote(self), link.Remote(child)};
        PlacedRoot::SetMovedHook(
            [](PlacedRoot& root, void* user) noexcept {
                auto& act = *static_cast<Act*>(user);
                World& world = root.GetWorld();
                if (root.GetOwner() != act.self || act.calls++ != 0) {
                    return;
                }

                switch (act.deed) {
                case Deed::DestroySelf:
                    CHECK(world.DestroyActor(act.self));
                    break;
                case Deed::DestroyParent:
                    CHECK(world.DestroyActor(act.parent));
                    break;
                case Deed::DestroyChild:
                    CHECK(world.DestroyActor(act.child));
                    break;
                case Deed::MoveSelf:
                    MoveActor(world, act.self, Vec3d(-77.0, 0.0, 0.0));
                    break;
                case Deed::AttachParentHere:
                    DetachActor(world, act.self);
                    AttachActor(world, act.parent, root.Handle());
                    break;
                case Deed::ChangeRoot:
                    CHECK(world.With<Actor>(act.self, [&](Actor& actor) noexcept {
                        return actor.SetRootComponent(ArmOf(world, act.self));
                    }));
                    break;
                case Deed::Count:
                    break;
                }
            },
            &act);
        AttachActor(server, self, RootOf(server, parent));
        REQUIRE(link.Step());
        PlacedRoot::SetMovedHook(nullptr, nullptr);
        CHECK(act.calls > 0);
        // 서버가 다시 보내면 남은 것은 모두 맞는다.
        for (const ObjectHandle actor : {parent, self, child}) {
            MoveActor(server, actor,
                      RelativeOf(server, RootOf(server, actor)).translation + Vec3d(0.0, 2.0, 0.0));
        }

        link.Settle();
        CHECK(link.error == ErrorCode::None);
        const Deed done = act.deed;
        CHECK((done == Deed::DestroyParent || link.Matches(parent)));
        CHECK((done == Deed::DestroySelf || done == Deed::DestroyParent || link.Matches(self)));
        CHECK((done == Deed::DestroyChild || done == Deed::DestroySelf ||
               done == Deed::DestroyParent || done == Deed::ChangeRoot || link.Matches(child)));
        // 이쪽만 루트를 바꾸면 거기 붙어 있던 것은 가리킨 component에 남는다.
        CHECK((done != Deed::ChangeRoot ||
               ParentOf(link.Client(), RootOf(link.Client(), link.Remote(child))) ==
                   BaseOf(link.Client(), link.Remote(self))));
        CHECK(link.client.IsLive(link.Remote(self)) == (done != Deed::DestroySelf));
    }
}

// 이쪽 코드가 받은 Actor의 루트를 바꾸거나 옮기면 다시 맞춘다.
TEST(NetTransform_LocalChangesAreCorrected) {
    PlacementLink link;
    World& client = link.Client();
    const ObjectHandle actor = link.Add();
    MoveActor(link.Server(), actor, Vec3d(100.0, 0.0, 0.0));
    link.Settle();
    const ObjectHandle mine = link.Remote(actor);
    REQUIRE(client.With<Actor>(
        mine, [&](Actor& value) noexcept { return value.SetRootComponent(ArmOf(client, mine)); }));
    link.Settle(1);
    CHECK((RootOf(client, mine) == ArmOf(client, mine) && link.Matches(actor)));
    MoveActor(client, mine, Vec3d(-5.0, 0.0, 0.0));
    link.Settle(1);
    CHECK(!link.Matches(actor)); // 받은 것이 없으면 그대로다
    MoveActor(link.Server(), actor, Vec3d(101.0, 0.0, 0.0));
    link.Settle(1);
    CHECK(link.Matches(actor));
}

} // namespace rocks::net::test::net_transform_tests_file
