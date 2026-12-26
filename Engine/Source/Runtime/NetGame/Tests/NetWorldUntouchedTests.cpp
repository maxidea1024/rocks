#include "NetWorldLevelTestSupport.h"

#include <Base/InitializerList.h>
#include <NetGame/NetComponentState.generated.h>
#include <NetGame/NetTransform.generated.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/Tests/WorldPlacedNetActorTestSupport.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>
#include <stdio.h>

// 저장된 그대로인 레벨 Actor를 보내지 않는 시험이다(Docs/Design/GameNetworking 6.55절).
// 클라이언트의 콘텐츠를 일부러 다르게 저장해, 무엇이 왔고 오지 않았는지를 값으로 가린다.
namespace rocks::net::test::net_world_untouched_tests_file {

using world_fixture::PlacedActor;
using world_fixture::PlacedMount;
using world_placed_net_actor_test::RosterSave;

namespace {

constexpr int32 SkewedScore = 55;

// 복제하는 member마다 값 하나를 바꾼다.
void Skew(World& author, SavedLevel& saved, ObjectHandle) noexcept {
    const ObjectHandle plain = author.FindActorByEntityId(saved.entities[LevelPlain]);
    MoveActor(author, plain, Vec3d(0.0, -900.0, 0.0));
    MoveComponent(author, MountOf(author, plain), Vec3d(0.0, -70.0, 0.0));
    MoveComponent(author, ArmOf(author, author.FindActorByEntityId(saved.entities[LevelFlagged])),
                  Vec3d(0.0, -80.0, 0.0));
    SetScore(author, author.FindActorByEntityId(saved.entities[LevelScored]), SkewedScore);
}

struct UntouchedLink : LevelLink {
    explicit UntouchedLink(SavedLevel::Edit edit = nullptr, WorldSaveSource* save = nullptr,
                           const NetServerReplicationDesc& desc = {}) noexcept
        : LevelLink(edit, &Skew, save, desc), logs(server.allocator) {
    }

    NetTouch TouchOf(uint32 member) noexcept {
        return server.Server().TouchOf(server.Find(There(member)));
    }

    // 서버의 값이 이쪽에 왔는지다.
    bool HasArrived(uint32 member) noexcept {
        if (member == LevelScored) {
            return ScoreOf(Client(), Here(member)) != SkewedScore;
        }

        if (member == LevelFlagged) {
            return MatchesPart(ArmOf(Server(), There(member)));
        }

        return Matches(There(member));
    }

    // member만 보냈고 나머지는 저장된 그대로다.
    bool SentOnly(uint32 member) noexcept {
        bool good = true;
        for (const uint32 other : {LevelPlain, LevelFlagged, LevelScored}) {
            const bool sent = other == member;
            if ((TouchOf(other) != NetTouch::None) != sent || HasArrived(other) != sent) {
                printf("  member %u: touch %u\n", other, static_cast<uint32>(TouchOf(other)));
                good = false;
            }
        }

        return good && server.Server().IsSettled(connection);
    }

    GameLogCounter logs;
};

constexpr uint32 NoMember = LevelMemberCount;

} // namespace

TEST(NetWorldUntouched_ActorsAsSavedAreNotSent) {
    UntouchedLink link;
    link.OpenBoth();
    link.Settle();
    CHECK((link.SentOnly(NoMember) && link.server.Server().UntouchedCount() == 3));
    CHECK((link.IsJoined(LevelPlain) && link.IsJoined(LevelFlagged) && link.IsJoined(LevelScored)));

    // 나중에 들어온 연결에도 보내지 않는다.
    OtherClient late(link.server);
    late.takesMessages = true;
    const ObjectHandle level = link.saved.Open(*late.client.world, late.client.types);
    REQUIRE(!level.IsNull());
    for (uint32 step = 0; step < 4; ++step) {
        link.server.Frame();
        link.server.Send();
        late.Receive();
    }

    const ObjectHandle scored =
        late.client.world->FindActorByEntityId(link.saved.entities[LevelScored]);
    CHECK(late.Remote(link.There(LevelScored)) == scored);
    CHECK(ScoreOf(*late.client.world, scored) == SkewedScore);

    // 바뀌면 모두에게 그 Actor의 전체가 간다.
    SetScore(link.Server(), link.There(LevelPlain), 8);
    link.Settle();
    CHECK((link.TouchOf(LevelPlain) == NetTouch::Value && link.SentOnly(LevelPlain)));
    CHECK(link.MatchesPart(MountOf(link.Server(), link.There(LevelPlain))));
    late.Receive();
    CHECK(IsNear(LocationOf(*late.client.world, late.Remote(link.There(LevelPlain))),
                 LocationOf(link.Server(), link.There(LevelPlain)), LocalTolerance));
    CHECK(IsQuiet(link.logs));
}

// 처음 상태를 담은 뒤에 바뀌는 것이다. 어느 길로 바뀌어도 그 Actor가 간다.
TEST(NetWorldUntouched_LaterChangesAreSent) {
    using Act = void (*)(UntouchedLink& link, World& world, ObjectHandle actor) noexcept;
    const Act acts[] = {
        [](UntouchedLink&, World& world, ObjectHandle actor) noexcept {
            MoveActor(world, actor, Vec3d(5.0, 0.0, 0.0));
        },
        [](UntouchedLink&, World& world, ObjectHandle actor) noexcept {
            MoveComponent(world, MountOf(world, actor), Vec3d(1.0, 2.0, 3.0));
        },
        [](UntouchedLink&, World& world, ObjectHandle actor) noexcept {
            FlagComponent(world, ArmOf(world, actor));
        },
        [](UntouchedLink&, World& world, ObjectHandle actor) noexcept {
            (void)AddMount(world, actor, RootOf(world, actor));
        },
        [](UntouchedLink&, World& world, ObjectHandle actor) noexcept {
            CHECK(world.With<SceneComponent>(
                MountOf(world, actor),
                [](SceneComponent& mount) noexcept { mount.SetVisibility(false); }));
        },
        [](UntouchedLink& link, World&, ObjectHandle actor) noexcept {
            const NetObjectId id = link.server.Find(actor);
            CHECK(link.server.Server().SetController(id, link.connection));
        },
    };
    for (const Act act : acts) {
        UntouchedLink link;
        link.OpenBoth();
        link.Settle();
        REQUIRE(link.SentOnly(NoMember));
        act(link, link.Server(), link.There(LevelPlain));
        link.Settle(4);
        CHECK(link.SentOnly(LevelPlain));
    }
}

// 서버의 OnAwake가 바꾼 것은 처음부터 간다.
TEST(NetWorldUntouched_ChangesInOnAwakeAreSent) {
    struct Case {
        NetTouch why;
        PlacedHook::Act act;
    };
    const Case cases[] = {
        {NetTouch::Value,
         [](PlacedHook&, World& world, PlacedActor& actor) noexcept {
             actor.score = 5;
             MarkField(world, actor.Handle(), "score");
         }},
        {NetTouch::Value,
         [](PlacedHook&, World& world, PlacedActor& actor) noexcept {
             CHECK(world.With<PlacedMount>(actor.mount.Handle(),
                                           [](PlacedMount& mount) noexcept { mount.charge = 5; }));
             MarkField(world, actor.mount.Handle(), "charge");
         }},
        {NetTouch::Place,
         [](PlacedHook&, World& world, PlacedActor& actor) noexcept {
             MoveActor(world, actor.Handle(), Vec3d(1.0, 0.0, 0.0));
         }},
        {NetTouch::Place,
         [](PlacedHook&, World& world, PlacedActor& actor) noexcept {
             CHECK(
                 world.With<SceneComponent>(actor.base.Handle(), [](SceneComponent& root) noexcept {
                     root.SetComponentVelocity(Vec3d(0.0, 90.0, 0.0));
                 }));
         }},
        {NetTouch::Place,
         [](PlacedHook&, World& world, PlacedActor& actor) noexcept {
             MoveComponent(world, actor.mount.Handle(), Vec3d(1.0, 0.0, 0.0));
         }},
        {NetTouch::Place,
         [](PlacedHook&, World& world, PlacedActor& actor) noexcept {
             DetachComponent(world, actor.mount.Handle());
         }},
        {NetTouch::Place,
         [](PlacedHook&, World& world, PlacedActor& actor) noexcept {
             AttachComponent(world, actor.mount.Handle(), actor.arm.Handle(), "Grip");
         }},
        {NetTouch::Place,
         [](PlacedHook&, World& world, PlacedActor& actor) noexcept {
             CHECK(world.With<SceneComponent>(actor.mount.Handle(),
                                              [](SceneComponent& mount) noexcept {
                                                  return mount.SetAbsolute(false, true, false);
                                              }));
         }},
        {NetTouch::Place,
         [](PlacedHook&, World&, PlacedActor& actor) noexcept {
             CHECK(actor.SetReplicateTransform(false));
         }},
        {NetTouch::Component,
         [](PlacedHook&, World& world, PlacedActor& actor) noexcept {
             CHECK(world.With<SceneComponent>(
                 actor.mount.Handle(),
                 [](SceneComponent& mount) noexcept { mount.SetVisibility(false); }));
         }},
        {NetTouch::Component,
         [](PlacedHook&, World& world, PlacedActor& actor) noexcept {
             CHECK(world.With<SceneComponent>(
                 actor.mount.Handle(),
                 [](SceneComponent& mount) noexcept { mount.SetHiddenInGame(true); }));
         }},
        {NetTouch::Component,
         [](PlacedHook&, World& world, PlacedActor& actor) noexcept {
             CHECK(world.With<Component>(actor.mount.Handle(), [](Component& mount) noexcept {
                 return mount.SetEnabled(false);
             }));
         }},
        {NetTouch::Structure,
         [](PlacedHook&, World& world, PlacedActor& actor) noexcept {
             FlagComponent(world, actor.arm.Handle());
         }},
        {NetTouch::Structure,
         [](PlacedHook&, World& world, PlacedActor& actor) noexcept {
             CHECK(world.DestroyComponent(actor.mount.Handle()));
         }},
    };
    uint32 number = 0;
    for (const Case& entry : cases) {
        UntouchedLink link;
        PlacedHook hook(PlacedActor::Moment::Awake, link.saved.entities[LevelPlain], entry.act);
        link.OpenBoth();
        link.Settle(4);
        const NetTouch touch = link.TouchOf(LevelPlain);
        const bool rest = link.TouchOf(LevelFlagged) == NetTouch::None &&
                          link.TouchOf(LevelScored) == NetTouch::None;
        if (hook.calls != 1 || touch != entry.why || !rest) {
            printf("  case %u: %u calls, touch %u\n", number, hook.calls,
                   static_cast<uint32>(touch));
            CHECK(false);
        }

        // 자리를 복제하지 않게 한 것 말고는 모두 와 있다.
        CHECK((link.HasArrived(LevelPlain) || number == 8));
        ++number;
    }
}

// 견주는 값에 없는 것이 바뀌었으면 보내지 않는다.
TEST(NetWorldUntouched_OtherChangesInOnAwakeAreNot) {
    UntouchedLink link;
    PlacedHook hook(PlacedActor::Moment::Awake, link.saved.entities[LevelPlain],
                    [](PlacedHook&, World& world, PlacedActor& actor) noexcept {
                        // arm은 복제하지 않는다. 잠깐 바꿨다 돌려놓은 값도 그대로다.
                        MoveComponent(world, actor.arm.Handle(), Vec3d(1.0, 0.0, 0.0));
                        const int32 score = actor.score;
                        actor.score = score + 1;
                        MarkField(world, actor.Handle(), "score");
                        actor.score = score;
                        MarkField(world, actor.Handle(), "score");
                    });
    link.OpenBoth();
    link.Settle();
    CHECK((hook.calls == 1 && link.SentOnly(NoMember)));
}

TEST(NetWorldUntouched_RestoredActorsAreSent) {
    RosterSave save;
    UntouchedLink link(nullptr, &save);
    save.entries[0].entity = link.saved.entities[LevelScored];
    save.entries[0].arrival.restored = true;
    save.entryCount = 1;
    link.OpenBoth();
    link.Settle();
    CHECK((link.TouchOf(LevelScored) == NetTouch::Saved && link.SentOnly(LevelScored)));
}

TEST(NetWorldUntouched_TheSettingSendsEverything) {
    NetServerReplicationDesc desc;
    desc.skipUntouched = false;
    UntouchedLink link(nullptr, nullptr, desc);
    link.OpenBoth();
    link.Settle();
    for (const uint32 member : {LevelPlain, LevelFlagged, LevelScored}) {
        CHECK((link.TouchOf(member) == NetTouch::Disabled && link.HasArrived(member)));
    }
}

// 다른 구성원에 붙은 채 저장된 것도 그대로다. 등록하는 차례와 무관하다. 보내지 않는 것에 붙었으면
// 월드 자리에 견주지 않은 것이 섞이므로 보낸다.
TEST(NetWorldUntouched_SavedAttachments) {
    for (const uint32 parent : {LevelFlagged, LevelDormant}) {
        LevelLink link(
            parent == LevelFlagged
                ? SavedLevel::Edit([](World& author, SavedLevel& saved, ObjectHandle) noexcept {
                      AttachActor(
                          author, author.FindActorByEntityId(saved.entities[LevelPlain]),
                          ArmOf(author, author.FindActorByEntityId(saved.entities[LevelFlagged])),
                          "Grip");
                  })
                : SavedLevel::Edit([](World& author, SavedLevel& saved, ObjectHandle) noexcept {
                      AttachActor(
                          author, author.FindActorByEntityId(saved.entities[LevelPlain]),
                          RootOf(author, author.FindActorByEntityId(saved.entities[LevelDormant])));
                  }));
        link.OpenBoth();
        link.Settle();
        const NetTouch touch =
            link.server.Server().TouchOf(link.server.Find(link.There(LevelPlain)));
        CHECK(touch == (parent == LevelFlagged ? NetTouch::None : NetTouch::Place));
        CHECK(IsNear(LocationOf(link.Client(), link.Here(LevelPlain)),
                     LocationOf(link.Server(), link.There(LevelPlain)), WorldTolerance));
        CHECK(link.Follows(LevelPlain) && link.Follows(LevelFlagged));
    }
}

TEST(NetWorldUntouched_RegeneratedActorsAreSent) {
    UntouchedLink link;
    link.serverLevel = link.saved.Adopt(link.Server(), link.server.types);
    const ObjectHandle fresh =
        Regenerate(link.Server(), link.server.allocator, link.There(LevelPlain));
    REQUIRE(!fresh.IsNull());
    REQUIRE(link.Server().NotifyLevelAdoptionFinished(link.serverLevel));
    REQUIRE(!link.OpenClient().IsNull());
    link.Settle(4);
    CHECK((link.There(LevelPlain) == fresh && link.SentOnly(LevelPlain)));
}

// 담거나 견줄 메모리가 없으면 보낸다. 그대로라고 잘못 판정하지 않는다.
TEST(NetWorldUntouched_AllocationFailuresSend) {
    bool failed = true;
    uint64 attempt = 0;
    while (failed && ++attempt < 400) {
        UntouchedLink link;
        PlacedHook hook(PlacedActor::Moment::Awake, link.saved.entities[LevelPlain],
                        [](PlacedHook&, World& world, PlacedActor& actor) noexcept {
                            MoveActor(world, actor.Handle(), Vec3d(1.0, 0.0, 0.0));
                        });
        link.server.failing.FailOnAttempt(attempt);
        (void)link.OpenServer();
        link.server.Frame();
        link.server.Send();
        failed = link.server.failing.Attempts() >= attempt;
        link.server.failing.DisableFailure();
        REQUIRE(!link.OpenClient().IsNull());
        link.Settle(5);
        CHECK((link.TouchOf(LevelPlain) != NetTouch::None && link.HasArrived(LevelPlain)));
        for (const uint32 member : {LevelFlagged, LevelScored}) {
            CHECK(link.HasArrived(member) == (link.TouchOf(member) != NetTouch::None));
        }
    }

    CHECK(attempt > 1 && attempt < 400);
}

// 받은 자리가 없는 객체에 붙은 고리는 그것을 제자리에서 떼어 푼다.
TEST(NetWorldUntouched_CyclesWithActorsNeverSentAreLoosened) {
    UntouchedLink link;
    link.OpenBoth();
    link.Settle();
    REQUIRE(link.SentOnly(NoMember));
    const ObjectHandle rider = link.There(LevelPlain);
    const ObjectHandle carrier = link.There(LevelFlagged);
    // 이쪽의 게임 코드가 거꾸로 붙인다.
    AttachActor(link.Client(), link.Here(LevelFlagged),
                RootOf(link.Client(), link.Here(LevelPlain)));
    const Vec3d before = LocationOf(link.Client(), link.Here(LevelFlagged));
    AttachActor(link.Server(), rider, RootOf(link.Server(), carrier));
    link.Settle(4);
    CHECK(ParentOf(link.Client(), RootOf(link.Client(), link.Here(LevelFlagged))).IsNull());
    CHECK(IsNear(LocationOf(link.Client(), link.Here(LevelFlagged)), before, LocalTolerance));
    CHECK(ParentOf(link.Client(), RootOf(link.Client(), link.Here(LevelPlain))) ==
          RootOf(link.Client(), link.Here(LevelFlagged)));
    CHECK((link.logs.warnings == 1 && link.logs.errors == 0));
}

// 두 상태 객체에 필드를 더하고 견주는 곳(NetPlacementSource::ReadValues, NetPlacedValues)을 잊으면,
// 저장된 그대로로 잘못 판정해 그 값이 영영 가지 않는다. 필드를 더했으면 견주게 한 뒤 여기에 적는다.
TEST(NetWorldUntouched_EveryStateFieldIsCompared) {
    struct Known {
        TypeId type;
        Span<const StringView> fields;
    };
    // part와 declared는 어느 component인지다. 구성이 같으면 같다. finalPlace는 끝날 때만 쓴다.
    static constexpr StringView Transforms[] = {"placement", "velocity", "finalPlace"};
    static constexpr StringView Components[] = {"part",    "declared",     "placement",
                                                "visible", "hiddenInGame", "enabled"};
    // follows와 teleports는 보낼 때마다 정하는 차례 번호다.
    static constexpr StringView Placements[] = {
        "follows", "teleports", "mode",     "target", "parent", "part",    "declared",
        "socket",  "location",  "rotation", "scale",  "welded", "absolute"};
    const Known known[] = {{ObjectTypeIdOf<NetTransform>(), Transforms},
                           {ObjectTypeIdOf<NetComponentState>(), Components},
                           {TypeIdOf<NetPlacement>(), Placements}};
    ServerWorld server;
    for (const Known& entry : known) {
        auto type = server.types.Acquire(entry.type);
        REQUIRE(type);
        usize count = 0;
        for (const FieldSchema& field : type.Value().Schema().fields) {
            bool listed = false;
            for (const StringView name : entry.fields) {
                listed = listed || field.name == name;
            }

            const bool sent = entry.type == TypeIdOf<NetPlacement>() || field.net != nullptr;
            CHECK((listed || !sent));
            count += listed ? 1 : 0;
        }

        CHECK(count == entry.fields.Size());
    }
}

} // namespace rocks::net::test::net_world_untouched_tests_file
