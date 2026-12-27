#include "NetPrefabCompanionTestSupport.h"

#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/ActorReplication.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>
#include <stdio.h>

namespace rocks::net::test {
namespace net_prefab_companion_test_support_file {

void WriteReplication(World& world, ObjectHandle actor, StringView field,
                      const FieldValue& value) noexcept {
    auto type = world.Objects().AcquireType(world.Access(), actor);
    PropertyPathBuffer path;
    CHECK((type && ParsePropertyPath(type.Value(), field, path)));
    CHECK(PathWrite(world.Objects(), world.Access(), actor, path.View(), value));
}

} // namespace net_prefab_companion_test_support_file

using namespace net_prefab_companion_test_support_file;

void WriteReplicationFlag(World& world, ObjectHandle actor, StringView field, bool value) noexcept {
    FieldValue flag(NetAllocator());
    flag.kind = ValueKind::Bool;
    flag.boolean = value;
    WriteReplication(world, actor, field, flag);
}

void WriteFilter(World& world, ObjectHandle actor, NetFilterKind filter) noexcept {
    FieldValue kind(NetAllocator());
    kind.kind = ValueKind::Enum;
    kind.type = TypeIdOf<NetFilterKind>();
    kind.signedInteger = static_cast<int64>(filter);
    WriteReplication(world, actor, StringView("replication.filter"), kind);
}

usize CountPlaced(World& world) noexcept {
    usize count = 0;
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        const bool placed = static_cast<bool>(world.With<world_fixture::PlacedActor>(
            actor, [](world_fixture::PlacedActor&) noexcept {}));
        count += placed && !world.IsPendingDestroy(actor) ? 1 : 0;
    });
    return count;
}

void CrewLink::Build(Span<const CrewMember> members, const Guid& prefab) noexcept {
    REQUIRE((!members.IsEmpty() && members.Size() <= MaxCrew));
    size = members.Size();
    ObjectHandle(&roots)[MaxCrew] = authored;
    for (usize index = 0; index < size; ++index) {
        roots[index] = Author<world_fixture::PlacedActor>(false);
    }

    const Span<ObjectHandle> used(roots, size);
    Sort(used);
    for (usize index = 0; index < size; ++index) {
        const CrewMember& member = members[index];
        Flag(roots[index], member.replicated);
        WriteReplicationFlag(Source(), roots[index], StringView("replication.createOnClients"),
                             member.createOnClients);
        WriteFilter(Source(), roots[index], member.filter);
        MoveActor(Source(), roots[index], Vec3d(100.0 * static_cast<double>(index), 0.0, 0.0));
        if (member.parent != CrewMember::Free) {
            REQUIRE(member.parent < index);
            AttachActor(Source(), roots[index], ArmOf(Source(), roots[member.parent]),
                        member.socket);
        }
    }

    Publish(prefab, used);
}

void CrewLink::Launch(const SpawnPrefabParams& params, const Guid& prefab) noexcept {
    auto spawned = TrySpawn(prefab, params);
    REQUIRE((spawned && spawned.Value().actors.Size() == size));
    for (usize index = 0; index < size; ++index) {
        crew[index] = spawned.Value().actors[index];
    }
}

bool AttachPart(World& world, ObjectHandle component, ObjectHandle parent) noexcept {
    auto attached = world.With<SceneComponent>(component, [&](SceneComponent& scene) noexcept {
        return scene.AttachTo(parent, AttachmentRules::KeepRelativeTransform());
    });
    return static_cast<bool>(attached);
}

void DetachPart(World& world, ObjectHandle component) noexcept {
    CHECK(world.With<SceneComponent>(
        component, [](SceneComponent& scene) noexcept { return scene.Detach(); }));
}

void CrewLink::Open(Span<const CrewMember> members) noexcept {
    Build(members);
    Launch();
    Settle();
}

bool CrewLink::HasSameParent(ObjectHandle actor) noexcept {
    const ObjectHandle mine = Remote(actor);
    if (!client.IsLive(mine)) {
        printf("  companion %u is missing\n", actor.slot);
        return false;
    }

    const ObjectHandle root = RootOf(Server(), actor);
    const ObjectHandle remoteRoot = RootOf(Client(), mine);
    ObjectHandle at = ParentOf(Server(), root);
    // 받는 연결이 다를 수 있는 것에는 붙이지 않는다. 이 연결이 둘 다 받아도 그렇다.
    const auto follows = [&](ObjectHandle above) noexcept {
        const NetObjectId leader = server.Find(Server().GetOwningActor(above));
        const bool seen = server.Server().IsSeenWith(server.Find(actor), leader);
        apart += seen || leader.IsNull() ? 0 : 1;
        return seen && !RemoteOf(above).IsNull();
    };
    const bool direct = at.IsNull() || follows(at);
    while (!at.IsNull() && !follows(at)) {
        at = ParentOf(Server(), at);
    }

    const ObjectHandle parent = at.IsNull() ? ObjectHandle{} : RemoteOf(at);
    const ObjectHandle found = ParentOf(Client(), remoteRoot);
    auto sameSocket = Server().With<SceneComponent>(root, [&](SceneComponent& scene) noexcept {
        auto same = Client().With<SceneComponent>(remoteRoot, [&](SceneComponent& other) noexcept {
            return other.AttachSocketName() == scene.AttachSocketName();
        });
        return same && same.Value();
    });
    const bool same = server.Server().IsCompanion(server.Find(actor)) && found == parent &&
                      (!direct || (sameSocket && sameSocket.Value())) &&
                      !Client().IsActorMovedByServer(mine) && !Client().IsActorReceived(mine);
    if (!same) {
        printf("  companion %u: parent %u, expected %u\n", actor.slot, found.slot, parent.slot);
    }

    return same;
}

bool CrewLink::HasLeadersAudience(ObjectHandle actor) noexcept {
    const NetServerReplication& replication = server.Server();
    const NetObjectId id = server.Find(actor);
    if (!replication.IsCompanion(id)) {
        return true;
    }

    // 제품과 따로 찾는다.
    NetObjectId leader;
    for (ObjectHandle at = ParentOf(Server(), RootOf(Server(), actor)); !at.IsNull();
         at = ParentOf(Server(), at)) {
        const ObjectHandle owner = Server().GetOwningActor(at);
        const NetObjectId found = server.Find(owner);
        if (owner == actor) {
            continue;
        }

        if (Server().WantsActorReplication(owner)) {
            leader = found;
            break;
        }

        if (replication.IsCompanion(found) && at == RootOf(Server(), owner)) {
            leader = found;
        }
    }

    if (leader.IsNull()) {
        return true;
    }

    // 이미 같으면 바꾸지 않고 거짓을 준다.
    auto changed = server.Server().CopyAudience(id, leader);
    const bool same = changed && !changed.Value();
    if (!same) {
        printf("  companion %u does not follow what it is attached to\n", actor.slot);
    }

    return same;
}

bool CrewLink::IsPlaced(usize index) noexcept {
    if (!HasSameParent(There(index))) {
        return false;
    }

    const Vec3d expected = LocationOf(Server(), There(index));
    const Vec3d here = LocationOf(Client(), Here(index));
    const bool same = IsNear(expected, here, WorldTolerance);
    if (!same) {
        printf("  member %u: at (%g, %g, %g), expected (%g, %g, %g)\n", static_cast<uint32>(index),
               here.x, here.y, here.z, expected.x, expected.y, expected.z);
    }

    return same;
}

LateCrewClient::LateCrewClient(CrewLink& link) noexcept
    : link(link), other(link.server),
      shelf(*other.client.world, other.client.types, other.client.names, other.client.objects) {
    other.client.receiver->SetPrefabSource(shelf);
    link.Fill(shelf, Crew, Span<const ObjectHandle>(link.authored, link.size));
}

void LateCrewClient::Receive(uint32 steps) noexcept {
    for (uint32 step = 0; step < steps; ++step) {
        link.server.Send();
        other.Receive();
    }
}

} // namespace rocks::net::test
