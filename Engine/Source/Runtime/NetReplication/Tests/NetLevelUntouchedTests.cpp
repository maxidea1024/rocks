#include "NetLevelTestSupport.h"

#include <Base/InitializerList.h>
#include <NetReplication/NetKeptValues.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 저장된 그대로인 레벨 객체를 보내지 않는 일이다(Docs/Design/GameNetworking 6.55절). 그대로인지는
// 시험이 정해 SetFirstTouch로 준다.
namespace rocks::net::test::net_level_untouched_tests_file {

using namespace reflection_fixture;

namespace {

constexpr uint32 MemberCount = 6;

bool HasArrivedAt(const ClientSide& client, NetObjectId id) noexcept {
    const NetStateRef ref = client.replication.StateOf(id);
    bool any = false;
    if (ref.IsValid()) {
        for (const uint32 revision : client.replication.Store().FieldRevisions(ref)) {
            any = any || revision != 0;
        }
    }

    return any;
}

// 구성원을 모두 그대로라고 한 레벨 하나를 이은 두 쪽이다.
struct UntouchedRig : LevelRig {
    explicit UntouchedRig(ReplicationTypes& all,
                          const NetServerReplicationDesc& desc = {.maxObjects = 256}) noexcept
        : LevelRig(all, desc), level(Open(1, {.members = MemberCount})) {
        for (uint32 member = 0; member < MemberCount; ++member) {
            server.replication.SetFirstTouch(IdOf(1, member), NetTouch::None);
        }
    }

    void Join() noexcept {
        serial = Load(1, {.members = MemberCount});
        Exchange();
        CHECK(StateOf(serial) == NetClientLevelState::Bound);
    }

    NetTouch TouchOf(uint32 member) noexcept {
        return server.replication.TouchOf(IdOf(1, member));
    }

    // 상태가 한 번이라도 온 객체인지다.
    bool HasArrived(uint32 member) noexcept {
        return HasArrivedAt(client, IdOf(1, member));
    }

    ServerLevel& level;
    uint32 serial = 0;
};

} // namespace

TEST(NetLevel_UntouchedObjectsAreNotSent) {
    ReplicationTypes types;
    UntouchedRig rig(types);
    CHECK(rig.server.replication.UntouchedCount() == 0); // 아직 상태를 담지 않았다
    rig.Join();
    CHECK(rig.server.replication.UntouchedCount() == MemberCount);
    CHECK(rig.server.stats.Value(StatReplUntouchedObjects) == double{MemberCount});
    CHECK(rig.server.stats.Total(StatReplRecordsSent) == 0);
    CHECK(rig.HasConverged() && IsDumpReceived(rig.server, rig.client, rig.connection));
    for (uint32 member = 0; member < MemberCount; ++member) {
        CHECK((rig.TouchOf(member) == NetTouch::None && !rig.HasArrived(member)));
        // 레코드가 없어도 번호는 이어져 있다.
        CHECK(rig.client.replication.Find(rig.IdOf(1, member)) == rig.Placed(rig.serial, member));
    }
}

// 필드 하나가 바뀌면 그 객체만, 그 필드만이 아니라 전체가 간다. 나중에 온 연결에도 같다.
TEST(NetLevel_UntouchedObjectsAreSentWholeOnceTheyChange) {
    ReplicationTypes types;
    UntouchedRig rig(types);
    rig.Join();
    CHECK(rig.server.Get(rig.level.members[0].writer).SetSpeed(77));
    rig.Exchange();
    CHECK((rig.TouchOf(0) == NetTouch::Value && rig.HasArrived(0)));
    CHECK(rig.server.replication.UntouchedCount() == MemberCount - 1);
    CHECK(rig.server.stats.Total(StatReplRecordsSent) == 1);
    CHECK(rig.HasConverged()); // 모든 필드가 왔다

    // 부분의 값이 바뀌어도 객체 전체가 간다.
    CHECK(rig.server.Get(rig.level.members[1].writer).SetSpeed(78));
    rig.Exchange();
    CHECK((rig.TouchOf(1) == NetTouch::Value && rig.HasArrived(1)));
    for (uint32 member = 2; member < MemberCount; ++member) {
        CHECK((rig.TouchOf(member) == NetTouch::None && !rig.HasArrived(member)));
    }

    LevelRig guest(types);
    const uint32 connection = rig.server.replication.AddConnection(1).Value();
    const uint32 serial = guest.Load(1, {.members = MemberCount});
    rig.ExchangeWith(guest, connection);
    CHECK(guest.StateOf(serial) == NetClientLevelState::Bound);
    for (uint32 member = 0; member < MemberCount; ++member) {
        CHECK(HasArrivedAt(guest.client, rig.IdOf(1, member)) == (member < 2));
    }
}

// 레벨의 객체는 처음 받은 값도 그 tick을 볼 때 쓴다. 이미 보이는 객체다. 서버만 레벨을 닫으면
// 객체가 남으므로 기다리던 값을 쓰고 놓는다.
TEST(NetLevel_FirstValuesWaitUntilTheyAreSeen) {
    ReplicationTypes types;
    UntouchedRig rig(types);
    rig.Join();
    ReplicatedWriter& there = rig.server.Get(rig.level.members[0].writer);
    const NetObjectId id = rig.IdOf(1, 0);
    const ObjectHandle object = rig.Placed(rig.serial, 0);
    auto borrow = rig.client.registry.Resolve<ReplicatedWriter>(rig.client.host.access, object);
    REQUIRE(borrow);
    const ReplicatedWriter& here = *borrow.Value().Get().Value();
    rig.client.replication.SetViewTick(1);
    there.rank = 5;
    rig.server.Mark(rig.level.members[0].Root(), "rank");
    CHECK(there.SetSpeed(7));
    rig.Exchange();
    CHECK((rig.HasArrived(0) && here.speed == 7 && here.rank == 0));
    rig.client.replication.SetViewTick(rig.client.replication.LastServerTick());
    (void)rig.client.replication.ApplyPending(rig.client.context, 0);
    CHECK(here.rank == 5);

    there.rank = 6;
    rig.server.Mark(rig.level.members[0].Root(), "rank");
    rig.Exchange();
    CHECK(here.rank == 5);
    rig.Shut(1);
    rig.Exchange();
    CHECK((rig.client.replication.Find(id).IsNull() && here.rank == 6));
}

// 값이 아닌 것이 바뀌어도 보낸다. 바뀐 것이 없으면 보내지 않는다.
TEST(NetLevel_ChangesOtherThanValuesTouch) {
    struct Case {
        NetTouch why;
        void (*act)(UntouchedRig& rig, NetObjectId id) noexcept;
        bool arrives = true;
    };
    const Case cases[] = {
        {NetTouch::Owner,
         [](UntouchedRig& rig, NetObjectId id) noexcept {
             CHECK(rig.server.replication.SetOwner(id, rig.connection));
         }},
        {NetTouch::Owner,
         [](UntouchedRig& rig, NetObjectId id) noexcept {
             CHECK(rig.server.replication.SetController(id, rig.connection));
         }},
        {NetTouch::Group,
         [](UntouchedRig& rig, NetObjectId id) noexcept {
             auto group = rig.server.replication.AddGroup("Team");
             REQUIRE(group);
             CHECK(rig.server.replication.SetGroupMember(group.Value(), rig.connection, true));
             CHECK(rig.server.replication.SetObjectGroup(id, group.Value()));
         }},
        {NetTouch::Group,
         [](UntouchedRig& rig, NetObjectId id) noexcept {
             CHECK(rig.server.replication.SetFilter(id, NetObjectFilter::OwnerOnly, true));
         },
         false},
        {NetTouch::Group,
         [](UntouchedRig& rig, NetObjectId) noexcept {
             const ObjectHandle root = rig.level.members[0].Root();
             CHECK(rig.server.replication.SetFieldReplicated(
                 root, rig.server.FieldId(root, "speed"), false));
         }},
        {NetTouch::Linked,
         [](UntouchedRig& rig, NetObjectId id) noexcept {
             rig.server.replication.MarkTouched(id, NetTouch::Linked);
         }},
        {NetTouch::Resent,
         [](UntouchedRig& rig, NetObjectId id) noexcept {
             rig.server.replication.Resend(rig.connection, id);
         }},
        {NetTouch::Resent,
         [](UntouchedRig& rig, NetObjectId) noexcept {
             CHECK(
                 rig.server.replication.ResendInitialFields(rig.level.members[0].writer.Handle()));
         }},
        {NetTouch::None,
         [](UntouchedRig& rig, NetObjectId id) noexcept {
             CHECK(rig.server.replication.SetOwner(id, 0));
             CHECK(rig.server.replication.SetController(id, 0));
             CHECK(rig.server.replication.SetFilter(id, NetObjectFilter::Always, false));
             CHECK(rig.server.replication.SetObjectGroup(id, {}));
         },
         false},
    };
    for (const Case& entry : cases) {
        ReplicationTypes types;
        UntouchedRig rig(types);
        rig.Join();
        const NetObjectId id = rig.IdOf(1, 0);
        entry.act(rig, id);
        CHECK(rig.TouchOf(0) == entry.why);
        rig.Exchange();
        CHECK(rig.HasArrived(0) == entry.arrives);
        CHECK(rig.server.replication.UntouchedCount() ==
              MemberCount - (entry.why != NetTouch::None ? 1u : 0u));
        CHECK(rig.server.replication.IsSettled(rig.connection));

        // 상태를 담기 전에 바뀌어도 같다.
        UntouchedRig early(types);
        entry.act(early, early.IdOf(1, 0));
        early.Join();
        CHECK((early.TouchOf(0) == entry.why && early.HasArrived(0) == entry.arrives));
    }
}

TEST(NetLevel_PartsAddedToUntouchedObjectsTouch) {
    ReplicationTypes types;
    UntouchedRig rig(types);
    rig.Join();
    const RootRef<ReplicatedWriter> added = rig.server.Make<ReplicatedWriter>();
    CHECK(rig.server.replication.AddSubobject(rig.IdOf(1, 0), added.Handle(), rig.server.context));
    CHECK(rig.TouchOf(0) == NetTouch::Structure);
    rig.Exchange();
    CHECK((rig.HasArrived(0) && rig.HasConverged()));
    CHECK(rig.server.replication.RemoveSubobject(added.Handle()));
    rig.Exchange();
    CHECK(rig.HasConverged());
}

// 끝나는 객체는 전체를 보내고 끝난다. 마지막 값이 두 쪽에서 같다고 믿지 않는다.
TEST(NetLevel_UntouchedObjectsEndWithTheirState) {
    ReplicationTypes types;
    UntouchedRig rig(types);
    rig.Join();
    rig.server.replication.StopReplication(rig.IdOf(1, 0), rig.server.context);
    rig.server.replication.StopReplication(rig.IdOf(1, 3), rig.server.context);
    rig.server.replication.Unregister(rig.IdOf(1, 2));
    CHECK(rig.server.replication.UntouchedCount() == MemberCount - 3);
    rig.Exchange();
    CHECK((rig.server.stats.Total(StatReplRecordsSent) != 0 && rig.client.host.detached == 2));
    CHECK(rig.server.replication.IsSettled(rig.connection));
    CHECK(rig.server.replication.AwaitingReuse() == 0);
}

// 까닭이 먼저 있으면 그대로라고 해도 보낸다. 레벨에 없는 객체와 늦게 켠 객체도 같다.
TEST(NetLevel_FirstTouchKeepsTheReasonsToSend) {
    ReplicationTypes types;
    {
        LevelRig rig(types);
        rig.Open(1);
        const NetObjectId owned = rig.IdOf(1, 0);
        const NetObjectId judged = rig.IdOf(1, 1);
        CHECK(rig.server.replication.TouchOf(owned) == NetTouch::NotJudged);
        CHECK(rig.server.replication.SetOwner(owned, rig.connection));
        rig.server.replication.SetFirstTouch(owned, NetTouch::None);
        CHECK(rig.server.replication.TouchOf(owned) == NetTouch::Owner);
        rig.server.replication.SetFirstTouch(judged, NetTouch::Place, 1, 2);
        CHECK(rig.server.replication.TouchOf(judged) == NetTouch::Place);
        const NetObjectId late = rig.AddLate(*rig.FindOpen(1), 100);
        rig.server.replication.SetFirstTouch(late, NetTouch::None);
        CHECK(rig.server.replication.TouchOf(late) == NetTouch::Late);
        // 처음 값을 다시 보내기로 한 뒤에 판정해도 보낸다.
        CHECK(rig.server.replication.ResendInitialFields(rig.FindOpen(1)->members[3].Root()));
        rig.server.replication.SetFirstTouch(rig.IdOf(1, 3), NetTouch::None);
        CHECK(rig.server.replication.TouchOf(rig.IdOf(1, 3)) == NetTouch::Resent);
        // 상태를 담은 뒤에는 늦었다.
        rig.Speak();
        rig.server.replication.SetFirstTouch(rig.IdOf(1, 2), NetTouch::None);
        rig.Speak();
        CHECK(rig.server.replication.TouchOf(rig.IdOf(1, 2)) == NetTouch::NotJudged);
        CHECK(rig.server.replication.UntouchedCount() == 0);
        rig.server.replication.SetFirstTouch(NetObjectId{}, NetTouch::None);
        CHECK(rig.server.replication.TouchOf(NetObjectId{}) == NetTouch::NotJudged);
    }

    UntouchedRig off(types, {.maxObjects = 256, .skipUntouched = false});
    off.Join();
    CHECK((off.TouchOf(0) == NetTouch::Disabled && off.HasArrived(0) && off.HasConverged()));
}

// 처음 상태를 다 담지 못하면 보내는 객체로 남는다. 메모리가 돌아오면 두 쪽이 같아진다.
TEST(NetLevel_UntouchedObjectsSurviveAllocationFailures) {
    ReplicationTypes types;
    bool failed = true;
    uint64 attempt = 0;
    while (failed && ++attempt < 400) {
        rocks::test::NFailAllocator failing(types.allocator);
        ScopedNetAllocatorOverride memory(failing);
        UntouchedRig rig(types);
        failing.FailOnAttempt(attempt);
        rig.Speak(true);
        failed = failing.Attempts() >= attempt;
        failing.DisableFailure();
        rig.Join();
        for (uint32 member = 0; member < MemberCount; ++member) {
            const NetTouch touch = rig.TouchOf(member);
            CHECK((touch == NetTouch::None || touch == NetTouch::Memory));
            CHECK(rig.HasArrived(member) == (touch != NetTouch::None));
        }

        CHECK(rig.server.Get(rig.level.members[0].writer).SetSpeed(91));
        rig.Exchange();
        CHECK(rig.HasArrived(0));
    }

    CHECK(attempt > 1 && attempt < 400);
}

// 명단은 번호와 함께 저장된 그대로인지를 알린다. 이쪽만 바뀐 값을 찾는 데 쓴다.
TEST(NetLevel_RostersTellWhoIsAsSaved) {
    ReplicationTypes types;
    constexpr uint32 All = (1u << MemberCount) - 1;
    for (const uint32 untouched : {0u, All, 0b010110u, 0b100000u}) {
        LevelRig rig(types);
        (void)rig.Open(1, {.members = MemberCount, .untouched = untouched});
        const uint32 serial = rig.Load(1, {.members = MemberCount});
        rig.Exchange();
        CHECK((rig.StateOf(serial) == NetClientLevelState::Bound && rig.HasConverged()));
        CHECK((rig.client.host.bound == MemberCount && rig.client.host.boundAsSaved == untouched));
    }
}

// 끝난 구성원에는 묶는 일이 없다. 나머지의 차례가 밀리지 않는다.
TEST(NetLevel_EndedMembersAreNotAsSaved) {
    ReplicationTypes types;
    for (const uint32 untouched : {0b111111u, 0b101010u}) {
        LevelRig rig(types);
        (void)rig.Open(1, {.members = MemberCount, .untouched = untouched});
        rig.server.Pass(); // 그대로인지는 첫 패스가 정한다
        rig.server.replication.Unregister(rig.IdOf(1, 1));
        (void)rig.Load(1, {.members = MemberCount});
        rig.Exchange();
        // 1번이 빠지고 뒤의 것이 한 자리씩 앞에 온다.
        const uint32 expected = (untouched & 1u) | (untouched >> 2 << 1);
        CHECK(
            (rig.client.host.bound == MemberCount - 1 && rig.client.host.boundAsSaved == expected));
    }
}

TEST(NetKeptValues_FindTheFirstFieldThatDiffers) {
    ReplicationTypes types;
    ServerSide server(types);
    const RootRef<ReplicatedWriter> writer = server.Make<ReplicatedWriter>();
    const RootRef<ReplicatedReferences> references = server.Make<ReplicatedReferences>();
    NetKeptValues kept;
    const auto find = [&]() noexcept {
        return kept.FindChange(server.registry, server.access, types.schemas);
    };
    CHECK(find().found); // 비었다
    REQUIRE(kept.TryKeep(server.registry, server.access, types.schemas, writer.Handle()));
    CHECK((kept.Object() == writer.Handle() && !find().found));
    const int32 speed = server.Get(writer).speed;
    CHECK(server.Get(writer).SetSpeed(speed + 1));
    const NetKeptValues::Change change = find();
    CHECK((change.found && !change.outOfMemory && change.field != NetKeptValues::AnyField));
    // 돌려놓으면 그대로다.
    CHECK(server.Get(writer).SetSpeed(speed));
    CHECK(!find().found);

    // 참조는 번호가 없어도 handle로 견준다.
    REQUIRE(kept.TryKeep(server.registry, server.access, types.schemas, references.Handle()));
    CHECK(!find().found);

    rocks::test::NFailAllocator failing(types.allocator);
    ScopedNetAllocatorOverride memory(failing);
    NetKeptValues small;
    failing.FailFromAttempt(1);
    CHECK(!small.TryKeep(server.registry, server.access, types.schemas, writer.Handle()));
    failing.DisableFailure();
    CHECK(small.FindChange(server.registry, server.access, types.schemas).found);
}

// 복제하지 않는 객체와 null은 보내는 상태가 같다. 그대로라고 하면 나중에 지워도 가지 않는다.
TEST(NetKeptValues_ReferencesTheServerCannotNameDiffer) {
    using Point = void (*)(ReplicatedReferences& value, ObjectHandle to) noexcept;
    const Point points[] = {
        [](ReplicatedReferences& value, ObjectHandle to) noexcept {
            value.target = WeakObjectRef<Object>(to);
        },
        [](ReplicatedReferences& value, ObjectHandle to) noexcept {
            REQUIRE(value.members.TryPushBack(WeakObjectRef<Object>(to)));
        },
        [](ReplicatedReferences& value, ObjectHandle to) noexcept {
            REQUIRE(value.named.InsertOrAssign(3, WeakObjectRef<Object>(to)));
        },
    };
    ReplicationTypes types;
    for (const Point point : points) {
        ServerSide server(types);
        const RootRef<ReplicatedReferences> from = server.Make<ReplicatedReferences>();
        RootRef<ReplicatedWriter> to = server.Make<ReplicatedWriter>();
        const ObjectHandle target = to.Handle();
        point(server.Get(from), target);
        NetKeptValues kept;
        REQUIRE(kept.TryKeep(server.registry, server.access, types.schemas, from.Handle()));
        const auto find = [&](const NetServerReplication* sender) noexcept {
            return kept.FindChange(server.registry, server.access, types.schemas, sender);
        };
        CHECK(!find(nullptr).found);
        const NetKeptValues::Change unnamed = find(&server.replication);
        CHECK((unnamed.found && !unnamed.outOfMemory && unnamed.field != NetKeptValues::AnyField));

        // 번호가 있으면 그대로다. 등록을 풀면 다시 가리키지 못한다.
        auto id = server.replication.Register({.root = target}, server.context);
        REQUIRE(id);
        CHECK(!find(&server.replication).found);
        server.replication.Unregister(id.Value());
        CHECK(find(&server.replication).found);

        // 없어진 객체의 handle은 그대로 남는다.
        to = RootRef<ReplicatedWriter>();
        REQUIRE(server.registry.Collect(server.access));
        CHECK((!find(nullptr).found && find(&server.replication).found));
    }
}

} // namespace rocks::net::test::net_level_untouched_tests_file
