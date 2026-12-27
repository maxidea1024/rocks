#include "NetWorldLevelTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/Private/LevelStripAccess.h>
#include <WorldTestFixtures/ReplicatedHolderFixture.generated.h>

// 서버가 없애라고 했는데 이쪽에서 없애지 못해 남긴 Actor의 연결을 보는 시험이다
// (Docs/Design/GameNetworking 6.59절 "인스턴스 안의 참조").
namespace rocks::net::test::net_placed_link_kept_tests_file {

using world_fixture::ReplicatedHolderSettings;

namespace {

constexpr int32 NearCell = 1;
constexpr int32 FarCell = 2;

void ReplicateSettings(World& author, SavedLevel& saved, ObjectHandle level) noexcept {
    const ObjectHandle settings = author.LevelWorldSettings(level);
    REQUIRE(!settings.IsNull());
    CHECK(author.With<Actor>(settings,
                             [](Actor& value) noexcept { return value.SetReplicated(true); }));
    saved.extra = author.GetEntityId(settings);
}

// WorldSettings가 참조를 담은 레벨 near와, 그 대상이 놓인 레벨 far다.
struct SettingsLink : PlacementLink {
    SettingsLink() noexcept
        : near(server.allocator, server.types, &ReplicateSettings, nullptr, 2, WorldKind::Editor,
               ObjectTypeIdOf<ReplicatedHolderSettings>()),
          far(server.allocator, server.types, nullptr, nullptr, 3) {
        client.Open({.warnClientWrites = true, .verifyPlaced = true});
    }

    // aim과 memo가 모두 문을 기다린다.
    void OpenNear(World& world, TypeRegistry& types) noexcept {
        const ObjectHandle level = near.Adopt(world, types, {.cell = NearCell});
        const ObjectHandle settings = world.FindActorByEntityId(near.extra);
        CHECK(world.With<Level>(level, [&](Level& owner) noexcept {
            Array<LevelEntityLink>& rows = rocks::detail::LevelStripAccess::EntityLinks(owner);
            for (const FieldSchema& field : TypeOf<ReplicatedHolderSettings>().fields) {
                const StringView name(field.name.Data(), field.name.Size());
                if (name != StringView("aim") && name != StringView("memo")) {
                    continue;
                }

                LevelEntityLink row(rows.GetAllocator());
                row.referrer = WeakObjectRef<Object>(settings);
                LevelExpandedReferenceStep step;
                step.field = field.id;
                CHECK(row.path.TryPushBack(step));
                row.target.entity = far.entities[LevelDormant];
                CHECK(rows.TryPushBack(Move(row)));
            }

            CHECK(rows.Size() == 2);
        }));
        CHECK((world.AdoptEntityLinks(level) && world.NotifyLevelAdoptionFinished(level)));
    }

    ObjectHandle OpenFar(World& world, TypeRegistry& types) noexcept {
        const ObjectHandle level = far.Adopt(world, types, {.cell = FarCell});
        CHECK((world.AdoptEntityLinks(level) && world.NotifyLevelAdoptionFinished(level)));
        return world.FindActorByEntityId(far.entities[LevelDormant]);
    }

    SavedLevel near;
    SavedLevel far;
};

} // namespace

// 번호를 먼저 잊어 어느 값을 받았는지 모르므로, 복제하는 자리는 뒤에 온 대상이 채우지 않는다.
// 서버의 값이 바로 그 대상이었어도 같다. 복제하지 않는 자리는 채운다.
TEST(NetPlacedLink_ActorsThatCannotBeRemovedKeepServerValues) {
    for (const bool cleared : {true, false}) {
        SettingsLink link;
        World& there = link.Server();
        World& here = link.Client();
        link.OpenNear(there, link.server.types);
        const ObjectHandle door = link.OpenFar(there, link.server.types);
        const ObjectHandle settings = there.FindActorByEntityId(link.near.extra);
        CHECK(there.With<ReplicatedHolderSettings>(
            settings, [&](ReplicatedHolderSettings& value) noexcept {
                CHECK((value.aim.Handle() == door && value.memo.Handle() == door));
                value.aim = WeakObjectRef<Object>(cleared ? ObjectHandle{} : door);
            }));
        MarkField(there, settings, "aim");
        link.OpenNear(here, link.client.types);
        link.Settle();
        const ObjectHandle mine = here.FindActorByEntityId(link.near.extra);
        REQUIRE((!mine.IsNull() && link.Remote(settings) == mine));
        {
            GameLogCounter logs(link.server.allocator);
            link.server.Server().Unregister(link.server.Find(settings));
            link.Settle();
            CHECK(logs.errors == 1);
        }

        REQUIRE((link.client.IsLive(mine) && !here.IsActorHeldByServer(mine)));
        const ObjectHandle arrived = link.OpenFar(here, link.client.types);
        link.Settle();
        REQUIRE(!arrived.IsNull());
        CHECK(here.With<ReplicatedHolderSettings>(
            mine, [&](ReplicatedHolderSettings& value) noexcept {
                CHECK((value.aim.Handle().IsNull() && value.memo.Handle() == arrived));
            }));
    }
}

} // namespace rocks::net::test::net_placed_link_kept_tests_file
