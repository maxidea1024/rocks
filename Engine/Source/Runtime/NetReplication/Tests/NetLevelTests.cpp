#include "NetLevelTestSupport.h"

#include <Base/InitializerList.h>
#include <NetReplication/NetReplicationMessages.h>
#include <TestSupport/Test.h>

// 레벨에 놓인 객체의 상태 기계다(Docs/Design/GameNetworking 6.51·6.52·6.54절). 두 쪽이 따로 올리고
// 내리는 일과 메시지의 도착이 어떻게 엇갈려도 연결이 닫히지 않고, 둘 다 가진 객체는 같아진다.
namespace rocks::net::test::net_level_tests_file {

using namespace reflection_fixture;

namespace {

bool Lives(const LevelRig& rig, ObjectHandle object) noexcept {
    const auto state = rig.client.registry.InspectLifecycle(rig.client.host.access, object);
    return state && state.Value() == ObjectLifecycle::Alive;
}

int32 SpeedOf(LevelRig& rig, ObjectHandle writer) noexcept {
    auto borrow = rig.client.registry.Resolve<ReplicatedWriter>(rig.client.host.access, writer);
    return borrow ? borrow.Value().Get().Value()->speed : -1;
}

// 닫을 것이 모두 닫혔고 쥐고 있는 번호가 없다.
bool IsQuiet(LevelRig& rig) noexcept {
    return rig.up.Count() == 0 && rig.down.Count() == 0 &&
           rig.server.replication.IsSettled(rig.connection) &&
           rig.server.replication.AwaitingReuse() == 0;
}

} // namespace

TEST(NetLevel_BindsTheRosterAndSendsState) {
    ReplicationTypes types;
    LevelRig rig(types);
    ServerLevel& level = rig.Open(1, {.members = 7});
    const uint32 serial = rig.Load(1, {.members = 7});
    CHECK(rig.StateOf(serial) == NetClientLevelState::Unreported);
    rig.Exchange();
    CHECK(rig.StateOf(serial) == NetClientLevelState::Bound);
    CHECK(rig.LinkOf(1) == NetLevelLink::Open);
    CHECK(rig.server.replication.Levels().IsReady(rig.connection));
    CHECK(rig.HasConverged());
    CHECK((rig.client.host.spawned == 0 && rig.client.host.bound == 7));
    for (uint32 member = 0; member < 7; ++member) {
        const ObjectHandle placed = rig.Placed(serial, member);
        CHECK(rig.client.host.IsBound(placed));
        CHECK(rig.client.replication.Find(rig.IdOf(1, member)) == placed);
    }

    // 이어진 뒤에는 보통의 객체와 같다.
    CHECK(rig.server.Get(level.members[3].writer).SetSpeed(77));
    CHECK(rig.server.Get(level.members[1].writer).SetSpeed(78));
    CHECK(rig.server.replication.SetOwner(rig.IdOf(1, 0), rig.connection));
    CHECK(rig.server.replication.SetController(rig.IdOf(1, 0), rig.connection));
    rig.Exchange();
    CHECK(rig.HasConverged());
    CHECK(SpeedOf(rig, rig.Placed(serial, 3)) == 77);
    CHECK(rig.client.host.Knows(rig.Placed(serial, 0), NetRole::Controlling, true, 1));
    CHECK(rig.client.host.roleChanges == 1);
    CHECK(rig.client.host.bound == 7);
}

// 번호가 도착한 것을 확인하기 전에는 그 번호의 어떤 레코드도 가지 않는다.
TEST(NetLevel_NoRecordLeavesBeforeTheNumbersArrive) {
    ReplicationTypes types;
    LevelRig rig(types);
    ServerLevel& level = rig.Open(1);
    const uint32 serial = rig.Load(1);
    rig.Report();
    CHECK(rig.HearReport());
    rig.Speak();
    REQUIRE(rig.down.Count() == 1);
    CHECK(rig.LinkOf(1) == NetLevelLink::Sending);
    CHECK(rig.RecordOf(rig.IdOf(1, 0)) == NetRecordState::Binding);
    CHECK(rig.server.Get(level.members[0].writer).SetSpeed(50));
    rig.Speak();
    CHECK(rig.PassPackets() == 0);
    CHECK(!rig.server.replication.IsSettled(rig.connection));

    CHECK(rig.HearMessage());
    CHECK(rig.StateOf(serial) == NetClientLevelState::Bound);
    CHECK(rig.LinkOf(1) == NetLevelLink::Open);
    CHECK(rig.PassPackets() != 0);
    rig.Exchange();
    CHECK(rig.HasConverged());
    CHECK(SpeedOf(rig, rig.Placed(serial, 0)) == 50);
}

// 번호가 가는 동안 부탁한 다시 보내기도 번호가 도착한 뒤에 간다.
TEST(NetLevel_ResendsWaitForTheNumbers) {
    ReplicationTypes types;
    LevelRig rig(types);
    ServerLevel& level = rig.Open(1);
    const ObjectHandle writer = level.members[0].writer.Handle();
    const Guid fields[] = {rig.server.FieldId(writer, "speed")};
    REQUIRE(rig.server.replication.SetInitialOnlyFields(writer, fields));
    const uint32 serial = rig.Load(1);
    rig.Report();
    CHECK(rig.HearReport());
    rig.Speak();
    REQUIRE(rig.RecordOf(rig.IdOf(1, 0)) == NetRecordState::Binding);
    CHECK(rig.server.Get(level.members[0].writer).SetSpeed(50));
    CHECK(rig.server.replication.ResendInitialFields(writer));
    rig.Speak();
    CHECK(rig.PassPackets() == 0);
    rig.Exchange();
    CHECK(rig.StateOf(serial) == NetClientLevelState::Bound);
    CHECK(SpeedOf(rig, rig.Placed(serial, 0)) == 50);
    CHECK(rig.server.replication.IsSettled(rig.connection));
}

// 레벨에 놓인 객체는 두 쪽이 이미 갖고 있으므로 출처를 받지 않는다.
TEST(NetLevel_PlacedObjectsHaveNoOrigin) {
    ReplicationTypes types;
    LevelRig rig(types);
    NetServerLevels& levels = rig.server.replication.Levels();
    auto level = levels.TryAdd({.key = LevelRig::KeyOf(9), .name = "Nine", .memberCount = 1});
    REQUIRE(level);
    auto root = rig.server.Make<ReplicatedWriter>();
    const NetObjectDesc desc{.root = root.Handle(), .origin = {.prefab = Guid{1, 2}}};
    CHECK(levels.Register(level.Value(), 0, desc, rig.server.context).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(levels.AddLate(level.Value(), {.entity = Guid{3, 4}, .object = desc}, rig.server.context)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(levels.Register(level.Value(), 0, {.root = root.Handle()}, rig.server.context));
}

TEST(NetLevel_TheServerMayLoadLater) {
    ReplicationTypes types;
    LevelRig rig(types);
    const uint32 serial = rig.Load(1);
    rig.Exchange();
    CHECK(rig.StateOf(serial) == NetClientLevelState::Waiting);
    CHECK(rig.LinkOf(1) == NetLevelLink::Waiting);

    // 올렸지만 아직 다 등록하지 않은 레벨은 보내지 않는다.
    ServerLevel& level = rig.Open(1, {.publish = false});
    rig.Exchange();
    CHECK(rig.StateOf(serial) == NetClientLevelState::Waiting);
    CHECK(rig.server.replication.Levels().Publish(level.id));
    rig.Exchange();
    CHECK(rig.StateOf(serial) == NetClientLevelState::Bound);
    CHECK(rig.HasConverged());
}

// 알리기 전에 내린 레벨은 없던 것이다. 준비가 됐다는 말은 알릴 것이 없어도 한 번 간다.
TEST(NetLevel_ReportsOnlyWhatTheServerMustKnow) {
    ReplicationTypes types;
    LevelRig rig(types);
    const uint32 first = rig.Load(1);
    rig.Unload(first);
    CHECK(rig.client.replication.Levels().Count() == 0);
    rig.Report(false);
    CHECK(rig.up.Count() == 0);
    rig.Report();
    REQUIRE(rig.up.Count() == 1);
    CHECK(rig.HearReport());
    CHECK(rig.server.replication.Levels().IsReady(rig.connection));
    rig.Report();
    CHECK(rig.up.Count() == 0);

    // 자리가 없으면 다음에 알린다.
    const uint32 second = rig.Load(1);
    CHECK(second == first + 1);
    rig.up.room.now = 16;
    rig.Report();
    CHECK((rig.up.Count() == 0 && rig.StateOf(second) == NetClientLevelState::Unreported));
    rig.up.room.now = NetMaxReliableMessageBytes;
    rig.up.failure = ErrorCode::OutOfMemory;
    rig.Report();
    CHECK(rig.StateOf(second) == NetClientLevelState::Unreported);
    rig.up.failure = ErrorCode::None;
    rig.Report();
    CHECK((rig.up.Count() == 1 && rig.StateOf(second) == NetClientLevelState::Waiting));
}

// 한 메시지에 다 들어가지 않는 보고는 나뉘고, 준비됐다는 말은 마지막에만 있다.
TEST(NetLevel_LongReportsAreSplit) {
    ReplicationTypes types;
    LevelRig rig(types);
    constexpr uint32 Count = 40;
    for (uint32 key = 1; key <= Count; ++key) {
        (void)rig.Load(key, {.members = 1});
    }

    rig.up.room.now = 200;
    rig.Report();
    CHECK(rig.up.Count() > 3);
    while (rig.up.Count() != 0) {
        CHECK(!rig.server.replication.Levels().IsReady(rig.connection));
        CHECK(rig.HearReport());
    }

    CHECK(rig.server.replication.Levels().IsReady(rig.connection));
    for (uint32 key = 1; key <= Count; ++key) {
        CHECK(rig.LinkOf(key) == NetLevelLink::Waiting);
    }
}

// 내린 레벨의 번호로 이미 떠난 레코드는 읽어서 버린다. 구성이 바뀐 것과 큰 것도 그렇다.
TEST(NetLevel_RecordsOfAnUnloadedLevelAreDropped) {
    for (const bool large : {false, true}) {
        ReplicationTypes types;
        LevelRig rig(types);
        ServerLevel& level = rig.Open(1);
        const uint32 serial = rig.Load(1);
        const auto other = rig.server.Make<ReplicatedWriter>();
        auto id = rig.server.replication.Register({.root = other.Handle()}, rig.server.context);
        REQUIRE(id);
        CHECK(rig.plain.TryPushBack(id.Value()));
        rig.Exchange();
        REQUIRE(rig.HasConverged());

        const auto extra = rig.server.Make<ReplicatedWriter>();
        CHECK(rig.server.replication.AddSubobject(rig.IdOf(1, 0), extra.Handle(),
                                                  rig.server.context));
        CHECK(rig.server.replication.RemoveSubobject(level.members[1].writer.Handle()));
        ReplicatedInventory& inventory = rig.server.Get(level.members[1].inventory);
        for (int32 value = 0; value < (large ? 600 : 3); ++value) {
            CHECK(inventory.order.TryPushBack(value));
        }

        CHECK(rig.server.Get(other).SetSpeed(9));
        rig.Unload(serial);
        CHECK(rig.StateOf(serial) == NetClientLevelState::Leaving);
        CHECK(rig.client.replication.ObjectCount() == 1);
        rig.Speak();
        CHECK(rig.down.Count() == 0);
        // 패킷에 들어가지 않는 것은 메시지로 간다.
        CHECK(rig.PassPackets(NetMaxBodyBytes) != 0);
        rig.Speak();
        CHECK((rig.down.Count() != 0) == large);
        while (rig.HearMessage()) {
        }

        CHECK(rig.client.stats.Total(StatReplStaleBlockRecords) >= 2.0);
        CHECK(rig.client.replication.ObjectCount() == 1);
        CHECK(SpeedOf(rig, rig.client.replication.Find(id.Value())) == 9);
        CHECK((rig.client.host.destroyed == 0 && rig.client.host.subobjectsMade == 0));

        rig.Exchange();
        CHECK(rig.LinkOf(1) == NetLevelLink::None);
        CHECK(rig.client.replication.Levels().Count() == 0);
        CHECK((rig.HasConverged() && IsQuiet(rig)));

        const uint32 again = rig.Load(1);
        rig.Exchange();
        CHECK(rig.StateOf(again) == NetClientLevelState::Bound);
        // 작은 패킷만 오간 동안 큰 것은 밀렸다. 빈 패킷에도 들어가지 않으므로 메시지로 간다.
        CHECK(rig.server.replication.IsSettled(rig.connection) == !large);
        CHECK(rig.PassPackets(NetMaxBodyBytes) == 0);
        rig.Exchange();
        CHECK(rig.HasConverged());
    }
}

// 버린 레코드가 처음 정한 이름을 뒤에 다른 객체가 쓴다.
TEST(NetLevel_DroppedRecordsStillDefineNames) {
    ReplicationTypes types;
    LevelRig rig(types);
    ServerLevel& level = rig.Open(1);
    const uint32 serial = rig.Load(1);
    const auto other = rig.server.Make<ReplicatedReferences>();
    auto id = rig.server.replication.Register({.root = other.Handle()}, rig.server.context);
    REQUIRE(id);
    CHECK(rig.plain.TryPushBack(id.Value()));
    rig.Exchange();
    auto name = types.names.TryIntern("OnlyInTheLevel");
    REQUIRE(name);
    rig.server.Get(level.members[2].references).title = name.Value();
    rig.server.Mark(level.members[2].references.Handle(), "title");
    rig.Unload(serial);
    rig.Speak();
    CHECK(rig.PassPackets() != 0);
    CHECK(rig.client.stats.Total(StatReplStaleBlockRecords) != 0.0);

    rig.server.Get(other).title = name.Value();
    rig.server.Mark(other.Handle(), "title");
    rig.Exchange();
    CHECK(rig.HasConverged());
    CHECK(rig.client.Get<ReplicatedReferences>(id.Value())->title == name.Value());
}

// 번호를 보낸 뒤에 내렸다. 번호는 이을 객체가 없지만 그 번호의 레코드를 읽을 수는 있어야 한다.
TEST(NetLevel_NumbersMayArriveAfterTheUnload) {
    ReplicationTypes types;
    LevelRig rig(types);
    (void)rig.Open(1);
    const uint32 serial = rig.Load(1);
    rig.Report();
    CHECK(rig.HearReport());
    rig.Speak();
    rig.Unload(serial);
    CHECK(rig.HearMessage());
    CHECK((rig.client.host.bound == 0 && rig.client.replication.ObjectCount() == 0));
    CHECK(rig.PassPackets() != 0);
    CHECK(rig.client.stats.Total(StatReplStaleBlockRecords) == 4.0);
    rig.Exchange();
    CHECK((rig.client.replication.Levels().Count() == 0 && IsQuiet(rig)));
}

// 언로드 보고, 서버의 언로드, 번호의 도착이 어떤 차례로 와도 닫음은 하나다.
TEST(NetLevel_CrossedUnloadsCloseOnce) {
    // 걸음마다 하나를 한다: 받는 쪽이 내림, 서버가 내림, 보고, 보고를 들음, 말함, 들음.
    constexpr uint32 Steps = 6;
    uint32 orders = 0;
    for (uint32 clientAt = 0; clientAt <= Steps; ++clientAt) {
        for (uint32 serverAt = 0; serverAt <= Steps; ++serverAt) {
            ReplicationTypes types;
            LevelRig rig(types);
            (void)rig.Open(1);
            const uint32 serial = rig.Load(1);
            uint32 closed = 0;
            const auto hear = [&]() noexcept {
                const Span<const uint8> front = rig.down.Front();
                closed += !front.IsEmpty() && front[0] == NetLevelClosedMessageKind ? 1 : 0;
                return rig.HearMessage();
            };
            for (uint32 step = 0; step <= Steps; ++step) {
                if (step == clientAt) {
                    rig.Unload(serial);
                }

                if (step == serverAt) {
                    rig.Shut(1);
                }

                switch (step % 5) {
                case 0:
                    rig.Report();
                    break;
                case 1:
                    (void)rig.HearReport();
                    break;
                case 2:
                    rig.Speak();
                    break;
                case 3:
                    (void)hear();
                    break;
                default:
                    (void)rig.PassPackets();
                    break;
                }
            }

            for (uint32 round = 0; round < 6; ++round) {
                rig.Report();
                while (rig.HearReport()) {
                }

                rig.Speak();
                while (hear()) {
                }

                (void)rig.PassPackets();
            }

            CHECK(closed == (clientAt == 0 ? 0u : 1u)); // 알리기 전에 내렸으면 닫을 것이 없다
            CHECK((rig.client.replication.Levels().Count() == 0 && IsQuiet(rig)));
            CHECK(rig.client.replication.ObjectCount() == 0);
            CHECK(rig.server.replication.ObjectCount() == 0);
            ++orders;
        }
    }

    CHECK(orders == (Steps + 1) * (Steps + 1));
}

// 서버가 먼저 내리면 객체는 지금 값으로 멈춘다. 다시 올리면 받는 쪽도 다시 올려야 이어진다.
TEST(NetLevel_AReopenedLevelIsReloaded) {
    ReplicationTypes types;
    LevelRig rig(types);
    ServerLevel& level = rig.Open(1);
    const uint32 serial = rig.Load(1);
    CHECK(rig.server.Get(level.members[0].writer).SetSpeed(31));
    rig.Exchange();
    REQUIRE(rig.HasConverged());
    const ObjectHandle first = rig.Placed(serial, 0);

    rig.Shut(1);
    rig.Exchange();
    CHECK(rig.StateOf(serial) == NetClientLevelState::Closed);
    CHECK((Lives(rig, first) && !rig.client.host.IsBound(first)));
    CHECK((rig.client.host.unbound == 4 && rig.client.host.destroyed == 0));
    CHECK(SpeedOf(rig, first) == 31);
    CHECK(rig.client.replication.ObjectCount() == 0);
    CHECK(rig.client.replication.Levels().TakeReload() == 0);

    (void)rig.Open(1);
    rig.Exchange();
    CHECK(rig.client.host.bound == 4); // 옛 번으로는 잇지 않는다
    CHECK(rig.client.replication.Levels().TakeReload() == serial);
    CHECK(rig.client.replication.Levels().TakeReload() == 0);
    rig.Unload(serial);
    const uint32 again = rig.Load(1);
    rig.Exchange();
    CHECK(rig.StateOf(again) == NetClientLevelState::Bound);
    CHECK((rig.HasConverged() && IsQuiet(rig)));
}

// 서버가 다시 올리라고 하는 동안 받는 쪽이 스스로 내렸다.
TEST(NetLevel_AReloadRequestMayComeTooLate) {
    ReplicationTypes types;
    LevelRig rig(types);
    (void)rig.Open(1);
    const uint32 serial = rig.Load(1);
    rig.Exchange();
    rig.Shut(1);
    rig.Exchange();
    (void)rig.Open(1);
    rig.Speak();
    REQUIRE(rig.down.Count() == 1);
    CHECK(rig.down.Front()[0] == NetLevelReloadMessageKind);
    rig.Unload(serial);
    rig.Report();
    CHECK(rig.client.replication.Levels().Count() == 0);
    CHECK(rig.HearMessage());
    CHECK(rig.client.replication.Levels().TakeReload() == 0);
    const uint32 again = rig.Load(1);
    rig.Exchange();
    CHECK(rig.StateOf(again) == NetClientLevelState::Bound);
    CHECK((rig.HasConverged() && IsQuiet(rig)));
}

// 답을 기다리지 않고 내렸다 올리기를 되풀이한다.
TEST(NetLevel_QuickReloadsEndBound) {
    for (uint32 pattern = 0; pattern < 32; ++pattern) {
        ReplicationTypes types;
        LevelRig rig(types);
        (void)rig.Open(1);
        uint32 serial = rig.Load(1);
        for (uint32 turn = 0; turn < 10; ++turn) {
            if ((pattern & 1) != 0) {
                rig.Report();
            }

            if ((pattern & 2) != 0) {
                (void)rig.HearReport();
            }

            if ((pattern & 4) != 0) {
                rig.Speak();
            }

            if ((pattern & 8) != 0) {
                (void)rig.HearMessage();
            }

            if ((pattern & 16) != 0 && turn % 3 == 0) {
                rig.Shut(1);
                (void)rig.Open(1);
            }

            rig.Unload(serial);
            serial = rig.Load(1);
        }

        rig.Exchange();
        if (rig.client.replication.Levels().TakeReload() == serial) {
            rig.Unload(serial);
            serial = rig.Load(1);
            rig.Exchange();
        }

        CHECK(rig.StateOf(serial) == NetClientLevelState::Bound);
        CHECK((rig.client.replication.Levels().Count() == 1 && rig.HasConverged()));
        CHECK(IsQuiet(rig));
        CHECK(rig.server.replication.ObjectCount() == 4);
    }
}

// 명단이 한 메시지에 다 들어가지 않는다. 번호가 다 도착한 뒤에야 상태가 간다.
TEST(NetLevel_SplitRostersCanBeCutShort) {
    enum class Cut : uint8 {
        None,
        Client,
        Server,
        Connection,
    };
    for (const Cut cut : {Cut::None, Cut::Client, Cut::Server, Cut::Connection}) {
        ReplicationTypes types;
        LevelRig rig(types, {.maxObjects = 600});
        // 빈 자리를 드문드문 만들어 번호가 이어지지 않게 한다.
        Array<RootRef<ReplicatedWriter>> fillers(types.allocator);
        Array<NetObjectId> ids(types.allocator);
        for (uint32 count = 0; count < 560; ++count) {
            CHECK(fillers.TryPushBack(rig.server.Make<ReplicatedWriter>()));
            auto id = rig.server.replication.Register(
                {.root = fillers.Last().Handle(), .filter = NetObjectFilter::OwnerOnly},
                rig.server.context);
            REQUIRE(id);
            CHECK(ids.TryPushBack(id.Value()));
        }

        for (usize at = 0; at < ids.Size(); at += 2) {
            rig.server.replication.Unregister(ids[at]);
        }

        rig.down.room.now = 1200;
        const LevelOptions big{.members = 300};
        (void)rig.Open(1, big);
        const uint32 serial = rig.Load(1, big);
        rig.Report();
        CHECK(rig.HearReport());
        rig.Speak();
        REQUIRE(rig.down.Count() >= 2);
        CHECK(rig.HearMessage());
        CHECK((rig.client.host.bound > 0 && rig.client.host.bound < 300));
        CHECK(rig.StateOf(serial) == NetClientLevelState::Waiting);
        CHECK(rig.LinkOf(1) == NetLevelLink::Sending);
        CHECK(rig.PassPackets() == 0);
        if (cut == Cut::Client) {
            rig.Unload(serial);
        } else if (cut == Cut::Server) {
            rig.Shut(1);
        } else if (cut == Cut::Connection) {
            rig.server.replication.RemoveConnection(rig.connection);
            rig.Shut(1);
            CHECK(rig.server.replication.AwaitingReuse() == 0);
            CHECK(rig.server.replication.ObjectCount() == 280);
            rig.client.replication.Clear(rig.client.context);
            CHECK((rig.client.replication.ObjectCount() == 0 &&
                   rig.client.host.unbound == rig.client.host.bound));
            continue;
        }

        rig.Exchange();
        CHECK(IsQuiet(rig));
        CHECK(rig.client.host.unbound == (cut == Cut::None ? 0u : rig.client.host.bound));
        CHECK(rig.StateOf(serial) == (cut == Cut::None     ? NetClientLevelState::Bound
                                      : cut == Cut::Server ? NetClientLevelState::Closed
                                                           : NetClientLevelState::None));
        CHECK(rig.client.replication.ObjectCount() == (cut == Cut::None ? 300u : 0u));
        if (cut == Cut::None) {
            CHECK(rig.HasConverged());
        }
    }
}

// 복제하는 객체가 없는 레벨도 알린다. 묶을 것이 없으므로 메시지 없이 열린다.
TEST(NetLevel_AnEmptyRosterOpensAtOnce) {
    ReplicationTypes types;
    LevelRig rig(types);
    ServerLevel& level = rig.Open(1, {.members = 0});
    const uint32 serial = rig.Load(1, {.members = 0});
    rig.Exchange();
    CHECK(rig.StateOf(serial) == NetClientLevelState::Bound);
    CHECK((rig.LinkOf(1) == NetLevelLink::Open && rig.down.attempts == 0));

    const ObjectHandle placed = rig.Place(1, serial, 100);
    CHECK(!rig.AddLate(level, 100).IsNull());
    rig.Exchange();
    CHECK((rig.client.host.IsBound(placed) && rig.HasConverged()));
}

// 레벨의 내용이 다르면 아무것도 보내지 않는다. 부르는 쪽이 연결을 닫는다.
TEST(NetLevel_DifferentContentIsNotSent) {
    for (const bool serverFirst : {false, true}) {
        ReplicationTypes types;
        LevelRig rig(types);
        LogCounter logs(types.allocator);
        if (serverFirst) {
            (void)rig.Open(1);
        }

        const uint32 serial = rig.Load(1, {.hash = 0x4321});
        rig.Exchange(1);
        if (!serverFirst) {
            CHECK(rig.server.replication.Levels().MismatchOf(rig.connection) == nullptr);
            (void)rig.Open(1);
        }

        rig.Exchange(2);
        const NetLevelMismatch* mismatch =
            rig.server.replication.Levels().MismatchOf(rig.connection);
        REQUIRE(mismatch != nullptr);
        CHECK((mismatch->serverHash == 0x1234 && mismatch->clientHash == 0x4321));
        CHECK((mismatch->key == LevelRig::KeyOf(1) && logs.errors == 1));
        CHECK(rig.StateOf(serial) == NetClientLevelState::Waiting);
        CHECK(rig.down.attempts == 0);
    }
}

// 상대가 되풀이해 올려도 서버의 로그는 레벨마다 하나이고, 레벨이 달라도 끝이 있다.
TEST(NetLevel_OtherPlacesAreReportedOnce) {
    ReplicationTypes types;
    LevelRig rig(types, {.maxObjects = 512});
    LogCounter logs(types.allocator);
    constexpr uint32 Levels = 20;
    constexpr uint32 MostReports = 16;
    const NetLevelPlace here{.location = {100.0, 0.0, 0.0}};
    const NetLevelPlace there{.location = {200.0, 0.0, 0.0}};
    for (uint32 key = 1; key <= Levels; ++key) {
        (void)rig.Open(key, {.members = 1, .place = &here});
    }

    for (uint32 time = 0; time < 3; ++time) {
        const uint32 serial = rig.Load(1, {.members = 1, .place = &there});
        rig.Exchange();
        CHECK((rig.StateOf(serial) == NetClientLevelState::Bound && logs.errors == 1));
        rig.Unload(serial);
        rig.Exchange();
    }

    (void)rig.Load(2, {.members = 1, .place = &here});
    rig.Exchange();
    CHECK(logs.errors == 1);
    for (uint32 key = 3; key <= Levels; ++key) {
        (void)rig.Load(key, {.members = 1, .place = &there});
    }

    rig.Exchange();
    CHECK((logs.errors == MostReports && logs.warnings == 0));
}

// 서버가 내린 레벨과, 내렸다 다시 올려 닫는 중인 것이 있는 연결도 보인다.
TEST(NetLevel_ClosingEntriesAreDescribed) {
    ReplicationTypes types;
    LevelRig rig(types);
    const auto describe = [&](StringBuilder<512>& text) noexcept {
        text.Clear();
        CHECK(rig.server.replication.Levels().Describe({}, text));
        return text.View();
    };
    const auto has = [](StringView text, StringView part) noexcept {
        return text.Find(part) != IndexNone;
    };
    (void)rig.Open(1);
    const uint32 serial = rig.Load(1);
    rig.Exchange();
    StringBuilder<512> text(types.allocator);
    CHECK((has(describe(text), "open on 1 connections") && !has(text.View(), "closing")));

    // 이쪽이 내렸다 다시 올렸다. 앞의 것은 닫음이 도착할 때까지 남는다.
    rig.Unload(serial);
    (void)rig.Load(1);
    rig.Report();
    while (rig.HearReport()) {
    }

    rig.Speak();
    CHECK((has(describe(text), "closing for") && has(text.View(), "unloaded there")));
    CHECK((has(text.View(), "receiving the numbers") && has(text.View(), "(load 2)")));
    rig.Exchange();
    CHECK((has(describe(text), "open on 1 connections") && !has(text.View(), "closing")));

    // 서버가 내렸다.
    rig.Shut(1);
    rig.Speak();
    CHECK((has(describe(text), ": removed; 1 connections have not confirmed it") &&
           has(text.View(), "closing for") && !has(text.View(), "open on")));
}

// 다른 월드에서 보낸 메시지는 두 쪽 다 버린다.
TEST(NetLevel_MessagesOfAnotherWorldAreSkipped) {
    ReplicationTypes types;
    LevelRig rig(types, {.maxObjects = 64, .worldEpoch = 3}, {.worldEpoch = 4});
    (void)rig.Open(1);
    const uint32 serial = rig.Load(1);
    rig.Report();
    CHECK(rig.HearReport());
    CHECK(rig.LinkOf(1) == NetLevelLink::None);
    CHECK(!rig.server.replication.Levels().IsReady(rig.connection));

    LevelRig source(types, {.maxObjects = 64, .worldEpoch = 5});
    (void)source.Open(1);
    LevelRig reporter(types, {}, {.worldEpoch = 5});
    (void)reporter.Load(1);
    reporter.Report();
    CHECK(source.server.replication.Levels().ReadReport(source.connection, reporter.up.Front(),
                                                        nullptr) == NetFrameOutcome::Accepted);
    source.Speak();
    REQUIRE(source.down.Count() == 1);
    CHECK(rig.client.replication.ReadMessage(source.down.Front(), rig.client.context));
    CHECK(rig.StateOf(serial) == NetClientLevelState::Waiting);
    CHECK(rig.client.stats.Total(StatReplEpochSkipped) == 1.0);
}

// 밖의 객체가 레벨의 객체를 가리킨다. 번호를 알기 전과 레벨이 없는 동안에는 null이다.
TEST(NetLevel_ReferencesFollowTheLevel) {
    ReplicationTypes types;
    LevelRig rig(types);
    ServerLevel& level = rig.Open(1);
    const auto outside = rig.server.Make<ReplicatedReferences>();
    auto id = rig.server.replication.Register({.root = outside.Handle()}, rig.server.context);
    REQUIRE(id);
    CHECK(rig.plain.TryPushBack(id.Value()));
    rig.server.Get(outside).target = WeakObjectRef<Object>(level.members[1].Root());
    rig.server.Mark(outside.Handle(), "target");
    const auto target = [&]() noexcept {
        const ReplicatedReferences* copy = rig.client.Get<ReplicatedReferences>(id.Value());
        return copy != nullptr ? copy->target.Handle() : ObjectHandle{};
    };
    rig.Exchange();
    CHECK((rig.HasConverged() && target().IsNull()));

    const uint32 serial = rig.Load(1);
    rig.Exchange();
    CHECK(target() == rig.Placed(serial, 1));
    rig.Unload(serial);
    (void)rig.client.replication.ApplyPending(rig.client.context, 0);
    CHECK(target().IsNull());
    const uint32 again = rig.Load(1);
    rig.Exchange();
    CHECK((target() == rig.Placed(again, 1) && rig.HasConverged()));

    // 서버가 닫아도 같다. 객체는 있지만 이제 그 번호의 것이 아니다.
    rig.Shut(1);
    rig.Exchange();
    CHECK(target().IsNull());
}

// 값을 옮기는 도중에 게임 코드가 레벨을 내린다. 그 적용이 끝난 뒤에 번호를 버린다.
TEST(NetLevel_NoticesMayUnloadTheLevel) {
    ReplicationTypes types;
    LevelRig rig(types);
    ServerLevel& level = rig.Open(1);
    struct Unloader {
        LevelRig* rig;
        uint32 serial;
        uint32 seen;
    } unloader{&rig, rig.Load(1), 0};
    rig.Exchange();
    rig.client.host.onCallUser = &unloader;
    rig.client.host.onCall = [](void* user, HostCall call, NetObjectId) noexcept {
        auto& self = *static_cast<Unloader*>(user);
        if (call == HostCall::RoleChanged) {
            ++self.seen;
            self.rig->client.replication.Levels().Remove(self.serial);
            CHECK(self.rig->StateOf(self.serial) == NetClientLevelState::Leaving);
            CHECK(self.rig->client.host.unbound == 0);
        }
    };
    for (uint32 member = 0; member < 4; ++member) {
        CHECK(rig.server.replication.SetOwner(rig.IdOf(1, member), rig.connection));
    }

    CHECK(rig.server.Get(level.members[3].writer).SetSpeed(61));
    rig.Speak();
    CHECK(rig.PassPackets() != 0);
    CHECK((unloader.seen != 0 && rig.client.host.unbound == 4));
    CHECK(rig.client.replication.ObjectCount() == 0);
    rig.client.host.onCall = nullptr;
    rig.client.host.DropLevel(unloader.serial);
    rig.Exchange();
    CHECK((rig.client.replication.Levels().Count() == 0 && IsQuiet(rig)));
}

// 답이 오지 않는 레벨과 서버가 먼저 내린 레벨은 한 번씩 알린다. 멈춘 시간은 세지 않는다.
TEST(NetLevel_LongWaitsAreReportedOnce) {
    ReplicationTypes types;
    LevelRig rig(types);
    LogCounter logs(types.allocator);
    const uint32 serial = rig.Load(1);
    (void)rig.Load(2, {.members = 0}); // 받을 번호가 없으면 기다리지 않는다
    rig.Exchange(1);
    constexpr uint64 Second = 1'000'000'000;
    uint64 now = Second;
    const auto wait = [&](uint32 steps) noexcept {
        for (uint32 step = 0; step < steps; ++step) {
            now += Second / 5;
            (void)rig.client.replication.ApplyPending(rig.client.context, now);
        }
    };
    wait(1);
    now += 60 * Second; // 디버거에 멈춰 있었다
    wait(20);
    CHECK(logs.warnings == 0);
    wait(10);
    CHECK(logs.warnings == 1);
    wait(60);
    CHECK(logs.warnings == 1);

    (void)rig.Open(1);
    rig.Exchange(3);
    CHECK(rig.StateOf(serial) == NetClientLevelState::Bound);
    wait(60);
    CHECK(logs.warnings == 1);
    rig.Shut(1);
    rig.Exchange(3);
    wait(20);
    CHECK(logs.warnings == 1);
    wait(60);
    CHECK((logs.warnings == 2 && logs.errors == 0));
}

// 다시 접속하면 두 쪽이 처음부터 다시 묶는다. 레벨의 객체는 그대로 있다.
TEST(NetLevel_ClearLoosensWithoutDestroying) {
    ReplicationTypes types;
    LevelRig rig(types);
    (void)rig.Open(1);
    const uint32 serial = rig.Load(1);
    rig.Exchange();
    const ObjectHandle placed = rig.Placed(serial, 0);
    rig.client.replication.Clear(rig.client.context);
    CHECK((Lives(rig, placed) && !rig.client.host.IsBound(placed)));
    CHECK((rig.client.host.unbound == 4 && rig.client.host.destroyed == 0));
    CHECK(rig.client.replication.Levels().Count() == 0);
    CHECK(rig.client.replication.ObjectCount() == 0);
}

} // namespace rocks::net::test::net_level_tests_file
