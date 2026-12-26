#include "NetWorldLevelTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/Private/LevelStripAccess.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>

// 셀 사이 연결이 채운 참조와 이쪽만 바뀐 값을 가리는 시험이다(Docs/Design/GameNetworking 6.57절).
// 대상의 셀은 두 쪽에서 다른 때에 올라오므로, 채워진 참조가 서버와 달라도 게임의 잘못이 아니다.
namespace rocks::net::test::net_untouched_link_tests_file {

using world_fixture::PlacedActor;

namespace {

Guid DoorField() noexcept {
    for (const FieldSchema& field : TypeOf<PlacedActor>().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == StringView("door")) {
            return field.id;
        }
    }

    CHECK(false);
    return Guid{};
}

// 셀 둘이다. near의 LevelPlain에 있는 door가 far의 LevelPlain을 가리킨다.
struct CellLink : PlacementLink {
    CellLink() noexcept
        : logs(server.allocator), near(server.allocator, server.types, nullptr, nullptr, 2),
          far(server.allocator, server.types, nullptr, nullptr, 3) {
        client.Open({.warnClientWrites = true});
    }

    // 쿠킹한 셀을 올리는 것과 같은 차례다: 편입, 연결, 끝났다는 알림.
    ObjectHandle OpenNear(World& world, TypeRegistry& types) noexcept {
        const ObjectHandle level = near.Adopt(world, types, {.cell = 1});
        const ObjectHandle plain = world.FindActorByEntityId(near.entities[LevelPlain]);
        CHECK(world.With<Level>(level, [&](Level& owner) noexcept {
            Array<LevelEntityLink>& rows = rocks::detail::LevelStripAccess::EntityLinks(owner);
            LevelEntityLink row(rows.GetAllocator());
            row.referrer = WeakObjectRef<Object>(plain);
            LevelExpandedReferenceStep step;
            step.field = DoorField();
            CHECK(row.path.TryPushBack(step));
            row.target.entity = far.entities[LevelPlain];
            CHECK(rows.TryPushBack(Move(row)));
        }));
        CHECK(world.AdoptEntityLinks(level));
        CHECK(world.NotifyLevelAdoptionFinished(level));
        return level;
    }

    ObjectHandle OpenFar(World& world, TypeRegistry& types) noexcept {
        return far.Open(world, types, {.cell = 2});
    }

    ObjectHandle Here(const SavedLevel& level) noexcept {
        return Client().FindActorByEntityId(level.entities[LevelPlain]);
    }

    ObjectHandle DoorHere() noexcept {
        ObjectHandle door;
        CHECK(Client().With<PlacedActor>(
            Here(near), [&](PlacedActor& actor) noexcept { door = actor.door.Handle(); }));
        return door;
    }

    // near의 LevelPlain이 서버에서 그대로이고 두 쪽이 이어졌다.
    bool IsAsSaved() noexcept {
        const ObjectHandle there = Server().FindActorByEntityId(near.entities[LevelPlain]);
        const NetObjectId id = server.Find(there);
        return !id.IsNull() && client.Find(id) == Here(near) &&
               server.Server().TouchOf(id) == NetTouch::None;
    }

    GameLogCounter logs;
    SavedLevel near;
    SavedLevel far;
};

} // namespace

TEST(NetUntouchedLink_FilledReferencesAreNotReported) {
    CellLink link;
    // 서버에는 대상의 셀이 없다.
    REQUIRE(!link.OpenNear(link.Server(), link.server.types).IsNull());
    REQUIRE(!link.OpenFar(link.Client(), link.client.types).IsNull());
    REQUIRE(!link.OpenNear(link.Client(), link.client.types).IsNull());
    CHECK((link.DoorHere() == link.Here(link.far) && !link.DoorHere().IsNull()));
    link.Settle(8);
    CHECK((link.IsAsSaved() && IsQuiet(link.logs)));
    CHECK(link.DoorHere() == link.Here(link.far));
}

// 이을 때에는 대상이 이미 내려갔다.
TEST(NetUntouchedLink_UnloadedTargetsAreNotReported) {
    CellLink link;
    REQUIRE(!link.OpenNear(link.Server(), link.server.types).IsNull());
    const ObjectHandle far = link.OpenFar(link.Client(), link.client.types);
    REQUIRE((!far.IsNull() && !link.OpenNear(link.Client(), link.client.types).IsNull()));
    REQUIRE((link.Client().DestroyLevel(far) && link.Client().Settle()));
    link.Settle(8);
    CHECK((link.IsAsSaved() && IsQuiet(link.logs)));
}

// 연결이 있는 필드라도 게임이 다른 것을 썼으면 알린다. 옆의 필드도 그렇다.
TEST(NetUntouchedLink_GameWritesAreReported) {
    for (const bool writesDoor : {true, false}) {
        CellLink link;
        REQUIRE(!link.OpenNear(link.Server(), link.server.types).IsNull());
        REQUIRE(!link.OpenFar(link.Client(), link.client.types).IsNull());
        REQUIRE(!link.OpenNear(link.Client(), link.client.types).IsNull());
        const ObjectHandle plain = link.Here(link.near);
        const ObjectHandle other =
            link.Client().FindActorByEntityId(link.near.entities[LevelFlagged]);
        CHECK(link.Client().With<PlacedActor>(plain, [&](PlacedActor& actor) noexcept {
            if (writesDoor) {
                actor.door = WeakObjectRef<Actor>(other);
            } else {
                actor.score = 5;
            }
        }));
        MarkField(link.Client(), plain, writesDoor ? "door" : "score");
        link.Settle(8);
        CHECK((link.IsAsSaved() && link.logs.warnings == 1 && link.logs.errors == 0));
    }
}

// 서버에서 대상이 있으면 연결이 채운 값이 저장된 것과 다르다. 그 값이 간다.
TEST(NetUntouchedLink_ReferencesFilledOnTheServerAreSent) {
    CellLink link;
    REQUIRE(!link.OpenFar(link.Server(), link.server.types).IsNull());
    REQUIRE(!link.OpenNear(link.Server(), link.server.types).IsNull());
    REQUIRE(!link.OpenNear(link.Client(), link.client.types).IsNull());
    link.Settle(8);
    const NetObjectId id =
        link.server.Find(link.Server().FindActorByEntityId(link.near.entities[LevelPlain]));
    CHECK((link.server.Server().TouchOf(id) == NetTouch::Value && !link.IsAsSaved()));
    CHECK(link.DoorHere().IsNull());
    // 대상의 셀이 뒤에 오면 채워진다.
    REQUIRE(!link.OpenFar(link.Client(), link.client.types).IsNull());
    link.Settle(8);
    CHECK((link.DoorHere() == link.Here(link.far) && !link.DoorHere().IsNull()));
    CHECK(IsQuiet(link.logs));
}

} // namespace rocks::net::test::net_untouched_link_tests_file
