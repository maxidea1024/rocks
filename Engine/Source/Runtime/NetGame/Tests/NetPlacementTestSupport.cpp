#include "NetPlacementTestSupport.h"

#include <NetGame/NetTransform.generated.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>
#include <stdio.h>

namespace rocks::net::test {

using world_fixture::PlacedActor;
using world_fixture::PlacedArm;
using world_fixture::PlacedMount;

namespace {

ObjectHandle Place(World& world, ObjectHandle component, ObjectHandle parent,
                   const Vec3d& location) noexcept {
    if (!parent.IsNull()) {
        AttachComponent(world, component, parent);
    } else if (!ParentOf(world, component).IsNull()) {
        DetachComponent(world, component);
    }

    MoveComponent(world, component, location);
    return component;
}

bool HasSameSocket(World& left, ObjectHandle first, World& right, ObjectHandle second) noexcept {
    auto same = left.With<SceneComponent>(first, [&](SceneComponent& scene) noexcept {
        const StringView name = scene.AttachSocketName();
        auto equal = right.With<SceneComponent>(second, [name](SceneComponent& other) noexcept {
            return other.AttachSocketName() == name;
        });
        return equal && equal.Value();
    });
    return same && same.Value();
}

} // namespace

ObjectHandle RootOf(World& world, ObjectHandle actor) noexcept {
    auto root =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    return root ? root.Value() : ObjectHandle{};
}

ObjectHandle ParentOf(World& world, ObjectHandle component) noexcept {
    auto parent = world.With<SceneComponent>(
        component, [](SceneComponent& scene) noexcept { return scene.Parent(); });
    return parent ? parent.Value() : ObjectHandle{};
}

Transform RelativeOf(World& world, ObjectHandle component) noexcept {
    auto relative = world.With<SceneComponent>(
        component, [](SceneComponent& scene) noexcept { return scene.RelativeTransform(); });
    CHECK(relative);
    return relative ? relative.Value() : Transform::Identity();
}

Vec3d LocationOf(World& world, ObjectHandle actor) noexcept {
    auto location =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.ActorLocation(); });
    CHECK(location);
    return location ? location.Value() : Vec3d();
}

Vec3d VelocityOf(World& world, ObjectHandle actor) noexcept {
    auto velocity =
        world.With<SceneComponent>(RootOf(world, actor), [](SceneComponent& scene) noexcept {
            return Vec3d(scene.ComponentVelocity());
        });
    CHECK(velocity);
    return velocity ? velocity.Value() : Vec3d();
}

bool IsNear(const Vec3d& left, const Vec3d& right, double tolerance) noexcept {
    return (left - right).IsNearlyZero(tolerance);
}

void MoveActor(World& world, ObjectHandle actor, const Vec3d& location) noexcept {
    CHECK(world.With<SceneComponent>(RootOf(world, actor), [&](SceneComponent& scene) noexcept {
        return scene.SetRelativeLocation(location);
    }));
}

void TeleportActor(World& world, ObjectHandle actor, const Vec3d& location) noexcept {
    auto moved = world.With<Actor>(actor, [&](Actor& value) noexcept {
        return value.TeleportTo(location, Quatd::Identity());
    });
    CHECK((moved && moved.Value()));
}

void AttachActor(World& world, ObjectHandle actor, ObjectHandle component,
                 StringView socket) noexcept {
    CHECK(world.With<SceneComponent>(RootOf(world, actor), [&](SceneComponent& scene) noexcept {
        return scene.AttachTo(component, AttachmentRules::KeepRelativeTransform(), socket);
    }));
}

void DetachActor(World& world, ObjectHandle actor) noexcept {
    CHECK(world.With<SceneComponent>(RootOf(world, actor), [](SceneComponent& scene) noexcept {
        return scene.Detach(AttachmentRule::KeepWorld);
    }));
}

void MoveComponent(World& world, ObjectHandle component, const Vec3d& location) noexcept {
    CHECK(world.With<SceneComponent>(component, [&](SceneComponent& scene) noexcept {
        return scene.SetRelativeLocation(location);
    }));
}

void AttachComponent(World& world, ObjectHandle component, ObjectHandle parent,
                     StringView socket) noexcept {
    CHECK(world.With<SceneComponent>(component, [&](SceneComponent& scene) noexcept {
        return scene.AttachTo(parent, AttachmentRules::KeepRelativeTransform(), socket);
    }));
}

void DetachComponent(World& world, ObjectHandle component) noexcept {
    CHECK(world.With<SceneComponent>(component, [](SceneComponent& scene) noexcept {
        return scene.Detach(AttachmentRule::KeepWorld);
    }));
}

Vec3d ComponentLocationOf(World& world, ObjectHandle component) noexcept {
    auto location = world.With<SceneComponent>(
        component, [](SceneComponent& scene) noexcept { return scene.WorldLocation(); });
    CHECK(location);
    return location ? location.Value() : Vec3d();
}

void FlagComponent(World& world, ObjectHandle component, bool replicated) noexcept {
    CHECK(world.With<Component>(component, [replicated](Component& value) noexcept {
        return value.SetReplicated(replicated);
    }));
}

ObjectHandle AddArm(World& world, ObjectHandle actor, ObjectHandle parent, const Vec3d& location,
                    bool replicated) noexcept {
    auto added = world.AddComponent<PlacedArm>(actor);
    CHECK(added);
    if (!added) {
        return {};
    }

    if (replicated) {
        FlagComponent(world, added.Value());
    }

    return Place(world, added.Value(), parent, location);
}

ObjectHandle AddMount(World& world, ObjectHandle actor, ObjectHandle parent,
                      const Vec3d& location) noexcept {
    auto added = world.AddComponent<PlacedMount>(actor);
    CHECK(added);
    return added ? Place(world, added.Value(), parent, location) : ObjectHandle{};
}

ObjectHandle BaseOf(World& world, ObjectHandle actor) noexcept {
    auto base = world.With<PlacedActor>(
        actor, [](PlacedActor& value) noexcept { return value.base.Handle(); });
    return base ? base.Value() : ObjectHandle{};
}

ObjectHandle ArmOf(World& world, ObjectHandle actor) noexcept {
    auto arm = world.With<PlacedActor>(
        actor, [](PlacedActor& value) noexcept { return value.arm.Handle(); });
    return arm ? arm.Value() : ObjectHandle{};
}

ObjectHandle MountOf(World& world, ObjectHandle actor) noexcept {
    auto mount = world.With<PlacedActor>(
        actor, [](PlacedActor& value) noexcept { return value.mount.Handle(); });
    return mount ? mount.Value() : ObjectHandle{};
}

NetPlacement PlacementOf(ServerWorld& server, ObjectHandle actor) noexcept {
    const Span<const NetObjectPart> parts = server.Server().Parts(server.Find(actor));
    CHECK(parts.Size() > 1);
    if (parts.Size() < 2) {
        return NetPlacement{};
    }

    auto placement = server.world->With<NetTransform>(
        parts[1].object, [](NetTransform& value) noexcept { return value.Placement(); });
    CHECK(placement);
    return placement ? placement.Value() : NetPlacement{};
}

ObjectHandle PlacementLink::Add(TypeId type) noexcept {
    return server.Spawn(type == TypeId{} ? ObjectTypeIdOf<PlacedActor>() : type, true);
}

Result<void> PlacementLink::SetFollows(ObjectHandle actor, bool follows) noexcept {
    return Server().With<Actor>(
        actor, [follows](Actor& value) noexcept { return value.SetReplicateTransform(follows); });
}

ObjectHandle PlacementLink::RemoteOf(ObjectHandle component) noexcept {
    const ObjectHandle owner = Server().GetOwningActor(component);
    const ObjectHandle remote = Remote(owner);
    if (remote.IsNull()) {
        return {};
    }

    // 차례는 도착하는 동안 서로 다를 수 있다. 번호로 짝짓는다.
    const NetObjectId id = server.Find(owner);
    const NetObjectReference named = server.Server().FindReference(component);
    if (!named.IsNull()) {
        const NetClientReplication& received = client.receiver->Replication();
        for (uint32 part = 1; part < received.PartCount(id); ++part) {
            const ObjectHandle found = client.FindPart(id, part);
            if (!found.IsNull() && received.FindReference(found).part == named.part) {
                return found;
            }
        }

        return {};
    }

    // 배치 번호를 쓰는 Actor의 component는 번호로 가리킨다.
    if (const uint16 placed = Server().GetPlacedIndex(component); placed != 0) {
        return Client().FindPlacedComponent(remote, placed);
    }

    if (component == ArmOf(Server(), owner)) {
        return ArmOf(Client(), remote);
    }

    // 선언된 루트는 이쪽이 루트를 바꿨어도 그 component다.
    const ObjectHandle base = BaseOf(Server(), owner);
    if (component == base) {
        return BaseOf(Client(), remote);
    }

    return component == RootOf(Server(), owner) ? RootOf(Client(), remote) : ObjectHandle{};
}

bool PlacementLink::Matches(ObjectHandle actor) noexcept {
    const ObjectHandle mine = Remote(actor);
    if (!client.IsLive(mine)) {
        printf("  actor %u is missing\n", actor.slot);
        return false;
    }

    const ObjectHandle root = RootOf(Server(), actor);
    const ObjectHandle remoteRoot = RootOf(Client(), mine);
    if (root.IsNull() || remoteRoot.IsNull()) {
        return root.IsNull() && remoteRoot.IsNull();
    }

    const NetPlacement placement = PlacementOf(server, actor);
    const bool attached = placement.mode == NetPlacementMode::Attached;
    const ObjectHandle parent = attached ? RemoteOf(ParentOf(Server(), root)) : ObjectHandle{};
    bool same = Client().IsActorMovedByServer(mine) && ParentOf(Client(), remoteRoot) == parent;
    same = same && !(attached && parent.IsNull());
    if (attached) {
        const Transform expected = RelativeOf(Server(), root);
        const Transform found = RelativeOf(Client(), remoteRoot);
        same = same && HasSameSocket(Server(), root, Client(), remoteRoot) &&
               IsNear(expected.translation, found.translation, LocalTolerance) &&
               IsNear(expected.scale, found.scale, 1.0e-6) &&
               AngularDistance(expected.rotation, found.rotation) < 0.01;
    }

    struct Pose {
        Transform world;
        uint32 absolute = 0;
    };
    const auto read = [](SceneComponent& scene) noexcept {
        return Pose{.world = scene.WorldTransformOrComponents(),
                    .absolute = (scene.IsAbsoluteLocation() ? 1u : 0u) |
                                (scene.IsAbsoluteRotation() ? 2u : 0u) |
                                (scene.IsAbsoluteScale() ? 4u : 0u)};
    };
    auto pose = Server().With<SceneComponent>(root, read);
    auto remotePose = Client().With<SceneComponent>(remoteRoot, read);
    same = same && pose && remotePose && pose.Value().absolute == remotePose.Value().absolute &&
           AngularDistance(pose.Value().world.rotation, remotePose.Value().world.rotation) < 0.02 &&
           IsNear(pose.Value().world.scale, remotePose.Value().world.scale, 1.0e-3);
    const Vec3d expected = LocationOf(Server(), actor);
    const Vec3d found = LocationOf(Client(), mine);
    // 용접된 것의 속도는 양쪽 모두 weld 루트의 것이다.
    const auto speed = [](Actor& value) noexcept { return value.Velocity(); };
    auto velocity = Server().With<Actor>(actor, speed);
    auto remoteVelocity = Client().With<Actor>(mine, speed);
    same = same && IsNear(expected, found, WorldTolerance) && velocity && remoteVelocity &&
           IsNear(velocity.Value(), remoteVelocity.Value(), 0.6);
    if (!same) {
        printf("  actor %u: mode %u, parent %u (expected %u), at (%g, %g, %g), expected (%g, %g, "
               "%g)\n",
               actor.slot, static_cast<uint32>(placement.mode), ParentOf(Client(), remoteRoot).slot,
               parent.slot, found.x, found.y, found.z, expected.x, expected.y, expected.z);
    }

    return same;
}

bool PlacementLink::MatchesPart(ObjectHandle component) noexcept {
    const ObjectHandle mine = RemoteOf(component);
    auto state = Client().GetComponentState(mine);
    if (!state || (state.Value() != ComponentState::Playing &&
                   state.Value() != ComponentState::Initialized)) {
        printf("  component %u is missing or has not started\n", component.slot);
        return false;
    }

    const auto isEnabled = [](Component& value) noexcept { return value.IsEnabled(); };
    auto enabled = Server().With<Component>(component, isEnabled);
    auto remoteEnabled = Client().With<Component>(mine, isEnabled);
    if (!enabled || !remoteEnabled || enabled.Value() != remoteEnabled.Value()) {
        printf("  component %u has another enabled value\n", component.slot);
        return false;
    }

    struct Seen {
        Transform world;
        bool visible = false;
        bool hidden = false;
        bool follows = false;
        bool moved = false;
    };
    const auto read = [](SceneComponent& scene) noexcept {
        return Seen{.world = scene.WorldTransformOrComponents(),
                    .visible = scene.GetVisibleFlag(),
                    .hidden = scene.IsHiddenInGame(),
                    .follows = scene.ReplicatesTransform(),
                    .moved = scene.IsMovedByServer()};
    };
    auto there = Server().With<SceneComponent>(component, read);
    if (!there) {
        return true; // SceneComponent가 아니다
    }

    auto here = Client().With<SceneComponent>(mine, read);
    bool same = here && there.Value().visible == here.Value().visible &&
                there.Value().hidden == here.Value().hidden;
    const ObjectHandle owner = Server().GetOwningActor(component);
    if (component == RootOf(Server(), owner) || !there.Value().follows || !same) {
        if (!same) {
            printf("  component %u is shown differently\n", component.slot);
        }

        return same;
    }

    ObjectHandle at = ParentOf(Server(), component);
    const bool direct = at.IsNull() || !RemoteOf(at).IsNull();
    while (!at.IsNull() && RemoteOf(at).IsNull()) {
        at = ParentOf(Server(), at);
    }

    const ObjectHandle parent = at.IsNull() ? ObjectHandle{} : RemoteOf(at);
    same = here.Value().moved && ParentOf(Client(), mine) == parent;
    if (!at.IsNull() && direct) {
        const Transform expected = RelativeOf(Server(), component);
        const Transform found = RelativeOf(Client(), mine);
        same = same && HasSameSocket(Server(), component, Client(), mine) &&
               IsNear(expected.translation, found.translation, LocalTolerance) &&
               IsNear(expected.scale, found.scale, 1.0e-6) &&
               AngularDistance(expected.rotation, found.rotation) < 0.01;
    }

    const Transform& expected = there.Value().world;
    const Transform& found = here.Value().world;
    same = same && IsNear(expected.translation, found.translation, WorldTolerance) &&
           IsNear(expected.scale, found.scale, 1.0e-3) &&
           AngularDistance(expected.rotation, found.rotation) < 0.02;
    if (!same) {
        printf("  component %u: parent %u (expected %u), moved by server %d, at (%g, %g, %g), "
               "expected (%g, %g, %g)\n",
               component.slot, ParentOf(Client(), mine).slot, parent.slot,
               here.Value().moved ? 1 : 0, found.translation.x, found.translation.y,
               found.translation.z, expected.translation.x, expected.translation.y,
               expected.translation.z);
    }

    return same;
}

void PlacementLink::Settle(uint32 steps) noexcept {
    const uint32 percent = lossPercent;
    lossPercent = 0;
    for (uint32 step = 0; step < steps; ++step) {
        CHECK(Step());
    }

    lossPercent = percent;
}

} // namespace rocks::net::test
