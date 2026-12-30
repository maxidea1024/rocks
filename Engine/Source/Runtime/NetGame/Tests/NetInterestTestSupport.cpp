#include "NetInterestTestSupport.h"

#include <NetBase/NetMemory.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>

namespace rocks::net::test {

TypeId PlacedType() noexcept {
    return ObjectTypeIdOf<world_fixture::PlacedActor>();
}

void WriteCullDistance(World& world, ObjectHandle actor, float distance) noexcept {
    auto type = world.Objects().AcquireType(world.Access(), actor);
    PropertyPathBuffer path;
    CHECK((type && ParsePropertyPath(type.Value(), StringView("replication.cullDistance"), path)));
    FieldValue value(NetAllocator());
    value.kind = ValueKind::Float32;
    value.float32 = distance;
    CHECK(PathWrite(world.Objects(), world.Access(), actor, path.View(), value));
}

RangeBed::RangeBed() noexcept : world(*server.world) {
    here = server.Connect();
    there = server.Connect();
    LookFrom(here, 0.0);
    LookFrom(there, Away);
}

void RangeBed::LookFrom(uint32 connection, double x) noexcept {
    const Vec3d views[] = {{x, 0.0, 0.0}};
    Interest().SetViews(connection, views);
}

ObjectHandle RangeBed::Spawn(double x, bool replicated, TypeId type) noexcept {
    const ObjectHandle actor = server.Spawn(type, false);
    if (!RootOf(world, actor).IsNull()) {
        MoveActor(world, actor, Vec3d(x, 0.0, 0.0));
    }

    if (replicated) {
        Share(actor);
    }

    return actor;
}

void RangeBed::Share(ObjectHandle actor, float range) noexcept {
    SetRange(actor, range);
    CHECK(server.SetFilter(actor, NetFilterKind::Spatial));
    CHECK(server.SetReplicated(actor, true));
}

void RangeBed::SetRange(ObjectHandle actor, float range) noexcept {
    WriteCullDistance(world, actor, range);
}

void RangeBed::Pass(uint32 count) noexcept {
    for (; count != 0; --count) {
        server.Frame();
        server.Send();
    }
}

bool RangeBed::IsWith(ObjectHandle child, ObjectHandle root) noexcept {
    const NetObjectId id = server.Find(child);
    const NetObjectId top = server.Find(root);
    return !id.IsNull() && !top.IsNull() && Interest().RootOf(id.Index()) == top.Index();
}

} // namespace rocks::net::test
