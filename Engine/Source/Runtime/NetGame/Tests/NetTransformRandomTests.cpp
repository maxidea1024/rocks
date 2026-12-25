#include "NetPlacementTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <NetGame/NetTransform.generated.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldTestFixtures/PlacementFixture.generated.h>
#include <stdio.h>

// 아무렇게나 옮기고 붙이고 떼고 없애며 패킷을 늦추거나 잃는다. 도중에도 이쪽의 배치는 서버가 한
// 순번에 가졌던 묶음이고, 멈추면 서버와 같아야 한다(Docs/Design/GameNetworking 6.36절).
namespace rocks::net::test::net_transform_random_tests_file {

namespace {

constexpr usize MaxInFlight = 3;
constexpr usize MaxActors = 7;

// 서버가 한 순번에 가졌던 배치다. 섞이면 안 되는 것만 담는다.
struct Shape {
    NetPlacementMode mode = NetPlacementMode::None;
    NetObjectId parent;
    // 서버에서 붙은 component다.
    ObjectHandle component;
    bool grips = false;
    Vec3d location;
    Quatd rotation = Quatd::Identity();
    double scale = 1.0;
};

bool SocketIsGrip(World& world, ObjectHandle component) noexcept {
    auto grips = world.With<SceneComponent>(component, [](SceneComponent& scene) noexcept {
        return scene.AttachSocketName() == StringView("Grip");
    });
    return grips && grips.Value();
}

struct Model {
    ObjectHandle actor;
    Array<Shape> shapes;

    explicit Model(Allocator& allocator) noexcept : shapes(allocator) {
    }
};

struct RandomScene {
    explicit RandomScene(uint32 seed) noexcept
        : random(seed), models(link.server.allocator), kept(link.server.allocator) {
        player = link.server.Spawn(ObjectTypeIdOf<Actor>(), false);
        other = link.server.Spawn(ObjectTypeIdOf<Actor>(), false);
        link.server.Frame();
        link.server.replication->SyncPlayer(link.connection, player, {});
    }

    uint32 Pick(usize count) noexcept {
        return random.NextUInt32Below(static_cast<uint32>(count));
    }

    Vec3d Place() noexcept {
        return Vec3d(Pick(4'000), Pick(4'000), Pick(4'000));
    }

    void Change() noexcept;
    void Attach(ObjectHandle actor) noexcept;
    // 지금 배치를 적는다. 보낸 뒤에 부른다.
    void Note() noexcept;
    // 패킷 하나를 보내고, 앞서 보낸 것 가운데 몇을 도착시키거나 잃는다.
    void Transfer(uint32 lossPercent) noexcept;
    void ResolveFirst(bool arrives) noexcept;
    // 이쪽의 배치마다 서버의 묶음 하나와 맞는지다.
    bool IsConsistent() noexcept;
    bool IsConsistent(const Model& model) noexcept;

    PlacementLink link;
    RandomStream random;
    Array<Model> models;
    // 이쪽에 남기고 끝낸 것이다. 이쪽의 handle이다.
    Array<ObjectHandle> kept;
    UniquePtr<HeldPacket> flying[MaxInFlight];
    usize flyingCount = 0;
    ObjectHandle player;
    ObjectHandle other;
};

void RandomScene::Attach(ObjectHandle actor) noexcept {
    World& world = link.Server();
    const ObjectHandle to = models[Pick(models.Size())].actor;
    const ObjectHandle targets[] = {RootOf(world, to), ArmOf(world, to), MountOf(world, to)};
    const ObjectHandle target = targets[Pick(3)];
    const StringView socket = Pick(2) == 0 ? StringView("Grip") : StringView();
    // 자기 아래에 붙이는 것은 거절된다.
    (void)world.With<SceneComponent>(RootOf(world, actor), [&](SceneComponent& scene) noexcept {
        return scene.AttachTo(target,
                              Pick(2) == 0 ? AttachmentRules::KeepRelativeTransform()
                                           : AttachmentRules::KeepWorldTransform(),
                              socket);
    });
}

void RandomScene::Change() noexcept {
    World& world = link.Server();
    if (models.Size() < 2 || (models.Size() < MaxActors && Pick(8) == 0)) {
        Model model(link.server.allocator);
        model.actor = link.Add();
        MoveActor(world, model.actor, Place());
        REQUIRE(models.TryPushBack(Move(model)));
        if (Pick(2) == 0) {
            Attach(models[models.Size() - 1].actor);
        }

        return;
    }

    const usize index = Pick(models.Size());
    const ObjectHandle actor = models[index].actor;
    const uint32 kind = Pick(20);
    if (kind < 6) {
        MoveActor(world, actor, Place());
    } else if (kind < 11) {
        Attach(actor);
    } else if (kind < 13) {
        DetachActor(world, actor);
    } else if (kind == 13) {
        // 키우면 조상마다 정밀도의 오차가 곱해진다.
        const double scale = Pick(2) == 0 ? 1.0 : 0.5;
        const double yaw = 90.0 * Pick(4);
        REQUIRE(
            world.With<SceneComponent>(RootOf(world, actor), [&](SceneComponent& root) noexcept {
                return root.SetRelativeScale(Vec3d(scale, scale, scale)) &&
                       root.SetRelativeRotation(Rotator<double>(0.0, yaw, 0.0).ToQuaternion());
            }));
    } else if (kind == 14) {
        world.MarkActorMoved(actor, true);
    } else if (kind == 15) {
        REQUIRE(link.SetFollows(actor, Pick(2) == 0));
    } else if (kind == 16) {
        const ObjectHandle owners[] = {player, other, {}};
        REQUIRE(link.server.SetOwner(actor, owners[Pick(3)]));
    } else if (kind == 17) {
        REQUIRE(link.server.Configure(
            actor, Pick(2) == 0 ? NetFilterKind::OwnerOnly : NetFilterKind::Always, Pick(2) == 0));
    } else {
        const ObjectHandle mine = link.Remote(actor);
        if (kind == 18) {
            REQUIRE(world.DestroyActor(actor));
        } else {
            const bool keeps = Pick(2) == 0;
            REQUIRE(link.server.Stop(actor, keeps));
            if (keeps && link.client.IsLive(mine)) {
                REQUIRE(kept.TryPushBack(mine));
            }
        }

        REQUIRE(models.TryRemoveAt(index));
    }
}

void RandomScene::Note() noexcept {
    for (Model& model : models) {
        const NetPlacement placement = PlacementOf(link.server, model.actor);
        Shape shape;
        shape.mode = placement.mode;
        shape.parent = link.server.Find(placement.parent.Handle());
        if (shape.mode == NetPlacementMode::Attached) {
            const ObjectHandle root = RootOf(link.Server(), model.actor);
            shape.component = ParentOf(link.Server(), root);
            shape.grips = SocketIsGrip(link.Server(), root);
        }

        shape.location = placement.location;
        shape.rotation = placement.rotation;
        shape.scale = placement.scale.x;
        REQUIRE(model.shapes.TryPushBack(shape));
    }
}

void RandomScene::ResolveFirst(bool arrives) noexcept {
    REQUIRE(flyingCount > 0);
    (void)link.Resolve(*flying[0], arrives);
    for (usize index = 1; index < flyingCount; ++index) {
        flying[index - 1] = Move(flying[index]);
    }

    flying[--flyingCount].Reset();
}

void RandomScene::Transfer(uint32 lossPercent) noexcept {
    if (flyingCount == MaxInFlight) {
        ResolveFirst(Pick(100) >= lossPercent);
    }

    auto packet = UniquePtr<HeldPacket>::TryMake(link.server.allocator);
    REQUIRE(packet);
    flying[flyingCount] = Move(packet.Value());
    link.Hold(*flying[flyingCount++]);
    Note();
    for (uint32 count = Pick(flyingCount + 1); count > 0; --count) {
        ResolveFirst(Pick(100) >= lossPercent);
    }

    link.client.receiver->Settle(nullptr, link.client.nowNs);
}

bool RandomScene::IsConsistent(const Model& model) noexcept {
    World& world = link.Client();
    const ObjectHandle mine = link.Remote(model.actor);
    if (!link.client.IsLive(mine) || world.GetActorState(mine).Value() == ActorState::Constructed) {
        return true;
    }

    const ObjectHandle root = RootOf(world, mine);
    const ObjectHandle parent = ParentOf(world, root);
    const Transform found = RelativeOf(world, root);
    NetObjectId parentId;
    if (parent.IsNull()) {
        // 아직 갈 수 없는 부모를 기다리면 어디에 서 있어도 된다.
        const ObjectHandle part = link.client.FindPart(link.server.Find(model.actor), 1);
        auto waits = world.With<NetTransform>(part, [](NetTransform& value) noexcept {
            return value.Placement().mode == NetPlacementMode::Attached;
        });
        if (!waits || waits.Value()) {
            return static_cast<bool>(waits);
        }
    } else {
        parentId = link.client.receiver->Find(world.GetOwningActor(parent));
        if (parentId.IsNull()) {
            return true; // 서버가 놓은 부모다. 자식의 새 배치가 곧 온다
        }
    }

    const bool grips = SocketIsGrip(world, root);
    const NetPlacementMode mode =
        parent.IsNull() ? NetPlacementMode::World : NetPlacementMode::Attached;
    for (const Shape& shape : model.shapes) {
        // 서버에서 이미 없어진 component는 짝을 찾을 수 없다.
        const ObjectHandle expected =
            parent.IsNull() ? ObjectHandle{} : link.RemoteOf(shape.component);
        const bool linked = parent.IsNull() || (shape.parent == parentId && shape.grips == grips &&
                                                (expected.IsNull() || expected == parent));
        if (shape.mode == mode && linked &&
            AngularDistance(shape.rotation, found.rotation) < 0.01 &&
            IsNear(shape.location, found.translation, LocalTolerance) &&
            IsNear(Vec3d(shape.scale, 0.0, 0.0), Vec3d(found.scale.x, 0.0, 0.0), 0.01)) {
            return true;
        }
    }

    printf("  actor %u: mode %u at (%g, %g, %g), scale %g was never sent\n", model.actor.slot,
           static_cast<uint32>(mode), found.translation.x, found.translation.y, found.translation.z,
           found.scale.x);
    return false;
}

bool RandomScene::IsConsistent() noexcept {
    bool consistent = true;
    for (const Model& model : models) {
        consistent = IsConsistent(model) && consistent;
    }

    return consistent;
}

} // namespace

TEST(NetTransform_RandomChangesSettle) {
    uint32 attached = 0;
    uint32 keptCount = 0;
    for (uint32 round = 0; round < 80; ++round) {
        const uint32 seed = 0x504c4143 + round;
        RandomScene scene(seed);
        PlacementLink& link = scene.link;
        const uint32 lossPercent = 20 * (round % 4);
        bool passed = true;
        for (uint32 step = 0; step < 100 && passed; ++step) {
            for (uint32 change = scene.Pick(4); change > 0; --change) {
                scene.Change();
            }

            link.server.Frame();
            link.client.Frame();
            scene.Transfer(lossPercent);
            passed = scene.IsConsistent() && link.error == ErrorCode::None;
        }

        while (scene.flyingCount > 0) {
            scene.ResolveFirst(scene.Pick(100) >= lossPercent);
        }

        for (const Model& model : scene.models) {
            REQUIRE(link.SetFollows(model.actor, true));
            REQUIRE(link.server.Configure(model.actor, NetFilterKind::Always, true));
        }

        link.Settle(5);
        // 끝내 오지 않을 부모를 기다리던 것도 놓인다.
        link.client.nowNs += 6'000'000'000;
        link.Settle(5);
        for (const Model& model : scene.models) {
            passed = link.Matches(model.actor) && passed;
            attached += PlacementOf(link.server, model.actor).mode == NetPlacementMode::Attached;
        }

        for (const ObjectHandle mine : scene.kept) {
            // 끝내기 전에 범위 밖에 있던 것은 그때 이미 없어졌을 수 있다.
            passed = link.client.receiver->Find(mine).IsNull() && passed;
            keptCount += link.client.IsLive(mine);
        }

        if (!passed) {
            printf("  seed 0x%08x, loss %u%%\n", seed, lossPercent);
        }

        CHECK(passed);
    }

    // 시험이 보려는 것을 실제로 만들었다.
    CHECK((attached > 80 && keptCount > 20));
}

} // namespace rocks::net::test::net_transform_random_tests_file
