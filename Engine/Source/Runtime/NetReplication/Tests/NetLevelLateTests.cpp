#include "NetLevelTestSupport.h"

#include <Base/InitializerList.h>
#include <TestSupport/Test.h>

// 레벨의 객체가 끝나거나, 실행 중에 복제를 켜고 끈다(Docs/Design/GameNetworking 6.53절).
namespace rocks::net::test::net_level_late_tests_file {

using namespace reflection_fixture;

namespace {

// 루트가 Writer인 객체의 값이다.
int32 SpeedOf(LevelRig& rig, ObjectHandle writer) noexcept {
    auto borrow = rig.client.registry.Resolve<ReplicatedWriter>(rig.client.host.access, writer);
    return borrow ? borrow.Value().Get().Value()->speed : -1;
}

void Stop(LevelRig& rig, NetObjectId id) noexcept {
    rig.server.replication.StopReplication(id, rig.server.context);
}

} // namespace

// 번호를 주기 전에 끝난 구성원은 명단에 끝이 적혀 간다.
TEST(NetLevel_MembersThatEndedEarlyArriveEnded) {
    ReplicationTypes types;
    LevelRig rig(types);
    // 셋은 처음부터 없거나 켜지 않았다.
    NetServerLevels& replicated = rig.server.replication.Levels();
    auto added = replicated.TryAdd(
        {.key = LevelRig::KeyOf(9), .name = "Skipped", .memberCount = 3, .rosterHash = 0x1234});
    REQUIRE(added);
    const LevelMember alive = rig.MakeMember(0);
    CHECK(!replicated.Publish(added.Value()));
    CHECK(replicated.Register(added.Value(), 0, {.root = alive.Root()}, rig.server.context));
    replicated.SkipMember(added.Value(), 1, NetMemberEnd::Destroyed);
    CHECK(!replicated.Publish(added.Value()));
    replicated.SkipMember(added.Value(), 2, NetMemberEnd::Detached);
    replicated.SkipMember(added.Value(), 0, NetMemberEnd::Destroyed); // 등록한 것에는 뜻이 없다
    CHECK(replicated.Publish(added.Value()));
    CHECK(!replicated.MemberId(added.Value(), 0).IsNull());
    CHECK(replicated.MemberId(added.Value(), 1).IsNull());

    const uint32 serial = rig.Load(9, {.members = 3});
    const ObjectHandle second = rig.Placed(serial, 1);
    const ObjectHandle third = rig.Placed(serial, 2);
    rig.Exchange();
    CHECK(rig.StateOf(serial) == NetClientLevelState::Bound);
    CHECK((rig.client.host.bound == 1 && rig.client.host.destroyed == 1));
    CHECK((rig.client.host.detached == 1 && rig.client.host.lastDetached == third));
    CHECK((rig.Placed(serial, 1).IsNull() && !second.IsNull()));
    CHECK(rig.client.host.IsDetached(third));
    CHECK(rig.server.replication.IsSettled(rig.connection));

    replicated.Remove(added.Value());
    rig.Exchange();
    CHECK((rig.server.replication.AwaitingReuse() == 0 && rig.client.host.unbound == 1));
}

// 이미 아는 연결에는 레코드로, 나중에 온 연결에는 명단으로 끝이 간다.
TEST(NetLevel_MembersEndAtAnyMoment) {
    // 끝내는 때: 보고 전, 번호가 날아가는 동안, 묶은 뒤, 상태를 받은 뒤.
    for (uint32 moment = 0; moment < 4; ++moment) {
        ReplicationTypes types;
        LevelRig rig(types);
        ServerLevel& level = rig.Open(1, {.members = 6});
        const uint32 serial = rig.Load(1, {.members = 6});
        CHECK(rig.server.Get(level.members[3].writer).SetSpeed(40));
        const ObjectHandle gone = rig.Placed(serial, 0);
        const ObjectHandle kept = rig.Placed(serial, 3);
        const auto end = [&](uint32 now) noexcept {
            if (now != moment) {
                return;
            }

            rig.server.replication.Unregister(rig.IdOf(1, 0));
            CHECK(rig.server.Get(level.members[3].writer).SetSpeed(41));
            Stop(rig, rig.IdOf(1, 3));
        };
        end(0);
        rig.Report();
        CHECK(rig.HearReport());
        rig.Speak();
        end(1);
        rig.Speak();
        CHECK(rig.PassPackets() == 0);
        CHECK(rig.HearMessage());
        end(2);
        rig.Speak();
        (void)rig.PassPackets();
        end(3);
        rig.Exchange();
        CHECK(rig.HasConverged());
        CHECK((rig.client.host.destroyed == 1 && rig.client.host.detached == 1));
        CHECK((rig.Placed(serial, 0).IsNull() && !gone.IsNull()));
        CHECK(rig.client.host.IsDetached(kept));
        // 묶기 전에 끊은 것은 처음부터 이쪽의 것이라 값이 오지 않는다.
        CHECK(SpeedOf(rig, kept) == (moment == 0 ? 0 : 41));
        CHECK(rig.client.replication.ObjectCount() == 4);

        // 다시 올려도 끝난 것은 끝난 채다.
        rig.Unload(serial);
        const uint32 again = rig.Load(1, {.members = 6});
        rig.Exchange();
        CHECK((rig.HasConverged() && rig.Placed(again, 0).IsNull()));
        CHECK(rig.client.host.IsDetached(rig.Placed(again, 3)));
        rig.Unload(again);
        rig.Shut(1);
        rig.Exchange();
        CHECK(rig.server.replication.AwaitingReuse() == 0);
        CHECK(rig.server.replication.ObjectCount() == 0);
    }
}

TEST(NetLevel_ReplicationMayStartLate) {
    ReplicationTypes types;
    LevelRig rig(types);
    ServerLevel& level = rig.Open(1);
    const uint32 serial = rig.Load(1);
    const ObjectHandle placed = rig.Place(1, serial, 102);
    const ObjectHandle second = rig.Place(1, serial, 100); // 부분이 둘이다
    rig.Exchange();
    CHECK(!rig.client.host.IsBound(placed));

    const NetObjectId id = rig.AddLate(level, 102);
    REQUIRE(!id.IsNull());
    CHECK(!rig.AddLate(level, 100).IsNull());
    CHECK(rig.AddLate(level, 0).IsNull()); // 아직 복제한다
    CHECK(rig.server.Get(level.lates[0].writer).SetSpeed(8));
    rig.Speak();
    CHECK((rig.down.Count() == 2 && rig.RecordOf(id) == NetRecordState::Binding));
    CHECK(rig.server.Get(level.lates[0].writer).SetSpeed(9)); // 번호가 가는 동안 바뀐다
    rig.Exchange();
    CHECK((rig.HasConverged() && rig.client.replication.Find(id) == placed));
    CHECK((rig.client.host.IsBound(second) && rig.client.host.lastPartsHash == 0x99));
    CHECK(SpeedOf(rig, placed) == 9);

    // 나중에 올린 연결에는 명단 뒤에 간다.
    rig.Unload(serial);
    const uint32 again = rig.Load(1);
    const ObjectHandle replaced = rig.Place(1, again, 102);
    (void)rig.Place(1, again, 100);
    rig.Exchange();
    CHECK((rig.HasConverged() && rig.client.host.IsBound(replaced)));
    CHECK(SpeedOf(rig, replaced) == 9);
}

// 켜고 끄기를 되풀이한다. 번호와 자리가 늘지 않는다.
TEST(NetLevel_TogglingDoesNotGrow) {
    ReplicationTypes types;
    LevelRig rig(types, {.maxObjects = 12});
    ServerLevel& level = rig.Open(1);
    const uint32 serial = rig.Load(1);
    const ObjectHandle outside = rig.Place(1, serial, 102);
    rig.Exchange();
    CHECK(level.lates.TryPushBack(rig.MakeMember(102)));
    for (uint32 turn = 0; turn < 60; ++turn) {
        const bool listed = turn % 2 == 0;
        const LevelMember& object = listed ? level.members[0] : level.lates[0];
        if (listed) {
            Stop(rig, rig.server.replication.Find(object.Root()));
            CHECK(rig.server.Get(object.writer).SetSpeed(static_cast<int32>(turn)));
            // 앞의 끝이 가기 전에 다시 켜기도 한다.
            if (turn % 4 == 0) {
                rig.Exchange(1);
            }
        }

        auto added = rig.server.replication.Levels().AddLate(
            level.id,
            {.entity = LevelRig::EntityOf(1, listed ? 0 : 102),
             .member = listed ? 0 : NetLateMemberDesc::NotInRoster,
             .object = {.root = object.Root()}},
            rig.server.context);
        REQUIRE(added);
        rig.Exchange(listed && turn % 3 == 0 ? 1 : 4);
        if (!listed) {
            Stop(rig, added.Value());
        }
    }

    rig.Exchange();
    CHECK((rig.HasConverged() && rig.server.replication.AwaitingReuse() == 0));
    CHECK(rig.client.host.IsBound(rig.Placed(serial, 0)));
    CHECK((rig.client.host.IsDetached(outside) && SpeedOf(rig, outside) == 103));
    CHECK(SpeedOf(rig, rig.Placed(serial, 0)) == 58);
}

// 받는 쪽 게임이 이미 없앤 객체의 번호다. 레코드는 버리고, 끝나면 번호를 잊는다.
TEST(NetLevel_NumbersOfMissingObjectsAreForgotten) {
    ReplicationTypes types;
    LevelRig rig(types, {.maxObjects = 8});
    LogCounter logs(types.allocator);
    ServerLevel& level = rig.Open(1);
    const uint32 serial = rig.Load(1);
    rig.client.host.Lose(rig.Placed(serial, 0));
    rig.Exchange();
    CHECK((rig.client.host.bound == 3 && logs.warnings == 1));
    CHECK(rig.client.replication.ObjectCount() == 3);
    CHECK(rig.StateOf(serial) == NetClientLevelState::Bound);
    const NetObjectId first = rig.IdOf(1, 0);
    CHECK(rig.client.replication.Find(first).IsNull());
    CHECK(rig.client.stats.Total(StatReplStaleBlockRecords) == 1.0);

    // 추가 block도 같다. 끝난 번호는 다른 객체가 쓴다.
    for (uint32 turn = 0; turn < 12; ++turn) {
        const NetObjectId id = rig.AddLate(level, 100 + turn * 3);
        REQUIRE(!id.IsNull());
        rig.Exchange();
        CHECK(rig.client.replication.Find(id).IsNull());
        rig.server.replication.Unregister(id);
        rig.Exchange();
    }

    rig.server.replication.Unregister(first);
    rig.Exchange();
    CHECK((rig.server.replication.AwaitingReuse() == 0 && logs.warnings == 1));
    const auto other = rig.server.Make<ReplicatedWriter>();
    auto plain = rig.server.replication.Register({.root = other.Handle()}, rig.server.context);
    REQUIRE(plain);
    rig.Exchange();
    CHECK(!rig.client.replication.Find(plain.Value()).IsNull());
}

// 명단에 없지만 저장에서 이미 없어진 객체다.
TEST(NetLevel_EndedObjectsOutsideTheRosterAreDestroyed) {
    ReplicationTypes types;
    LevelRig rig(types);
    ServerLevel& level = rig.Open(1);
    const uint32 serial = rig.Load(1);
    const ObjectHandle placed = rig.Place(1, serial, 100);
    NetServerLevels& replicated = rig.server.replication.Levels();
    CHECK(replicated.AddEndedLate(level.id, LevelRig::EntityOf(1, 100)));
    CHECK(replicated.AddEndedLate(level.id, LevelRig::EntityOf(1, 100)).Error() ==
          ErrorCode::AlreadyExists);
    CHECK(replicated.AddEndedLate(level.id, LevelRig::EntityOf(1, 103))); // 이쪽에도 없다
    CHECK(rig.AddLate(level, 100).IsNull());
    rig.Exchange();
    CHECK((rig.client.host.destroyed == 1 && !placed.IsNull()));
    CHECK(rig.client.host.lastReason == NetDestroyReason::Destroyed);
    CHECK(rig.client.host.FindPlaced({.level = serial, .entity = LevelRig::EntityOf(1, 100)})
              .IsNull());
    CHECK(rig.HasConverged());
}

// 추가 block이 가는 동안 두 쪽이 레벨을 내린다. 쥔 번호는 닫음이 도착한 뒤에 놓인다.
TEST(NetLevel_LateNumbersCrossUnloads) {
    for (uint32 pattern = 0; pattern < 16; ++pattern) {
        ReplicationTypes types;
        LevelRig rig(types, {.maxObjects = 16});
        ServerLevel& level = rig.Open(1);
        const uint32 serial = rig.Load(1);
        (void)rig.Place(1, serial, 100);
        rig.Exchange();
        const NetObjectId id = rig.AddLate(level, 100);
        REQUIRE(!id.IsNull());
        if ((pattern & 1) != 0) {
            rig.Speak();
        }

        if ((pattern & 2) != 0) {
            rig.Unload(serial);
            rig.Report();
        }

        if ((pattern & 4) != 0) {
            rig.server.replication.Unregister(id);
        }

        if ((pattern & 8) != 0) {
            rig.Shut(1);
        }

        // 아직 도착하지 않은 번호를 다른 객체가 쓰면 안 된다.
        Array<RootRef<ReplicatedWriter>> others(types.allocator);
        for (uint32 count = 0; count < 4; ++count) {
            CHECK(others.TryPushBack(rig.server.Make<ReplicatedWriter>()));
            auto other = rig.server.replication.Register({.root = others.Last().Handle()},
                                                         rig.server.context);
            REQUIRE(other);
            CHECK(rig.plain.TryPushBack(other.Value()));
        }

        rig.Speak();
        (void)rig.PassPackets();
        rig.Exchange();
        CHECK(rig.HasConverged());
        CHECK(rig.server.replication.AwaitingReuse() == 0);
    }
}

// 표가 꽉 찼을 때 상대가 아직 아는 번호를 주지 않는다. 확인이 오면 바로 준다.
TEST(NetLevel_HeldNumbersAreNotReused) {
    // spoke가 거짓이면 추가 block을 보내지 않았다. 그 번호를 아는 연결이 없다.
    for (const bool spoke : {false, true}) {
        for (const bool byServer : {false, true}) {
            ReplicationTypes types;
            LevelRig rig(types, {.maxObjects = 6});
            ServerLevel& level = rig.Open(1);
            const uint32 serial = rig.Load(1);
            (void)rig.Place(1, serial, 102);
            rig.Exchange();
            const NetObjectId id = rig.AddLate(level, 102);
            REQUIRE((!id.IsNull() && id.Index() == 5));
            if (spoke) {
                rig.Speak();
            }

            if (byServer) {
                rig.Shut(1);
            } else {
                rig.Unload(serial);
                rig.Report();
                CHECK(rig.HearReport());
                rig.server.replication.Unregister(id);
            }

            const auto other = rig.server.Make<ReplicatedWriter>();
            const NetObjectDesc desc{.root = other.Handle()};
            auto early = rig.server.replication.Register(desc, rig.server.context);
            CHECK(static_cast<bool>(early) == !spoke);
            CHECK((early || early.Error() == ErrorCode::CapacityExceeded));
            rig.Speak();
            if (spoke) {
                // 닫음을 보냈을 뿐 도착하지 않았다.
                CHECK(rig.server.replication.Register(desc, rig.server.context).Error() ==
                      ErrorCode::CapacityExceeded);
                rig.Exchange();
                early = rig.server.replication.Register(desc, rig.server.context);
            }

            REQUIRE(early);
            CHECK(early.Value() != id);
            CHECK(rig.plain.TryPushBack(early.Value()));
            rig.Exchange();
            CHECK((rig.HasConverged() && rig.server.replication.AwaitingReuse() == 0));
        }
    }
}

// 떼어 낸 구성원의 마지막 값이 가리키는, 나중에 끝낸 객체의 번호다. 마지막 값이 도착해야 다시 쓴다.
// 레벨은 그대로 있어도 그 뒤의 번호를 막지 않는다.
TEST(NetLevel_LastValuesKeepLaterNumbers) {
    ReplicationTypes types;
    LevelRig rig(types, {.maxObjects = 6});
    ServerLevel& level = rig.Open(1);
    const uint32 serial = rig.Load(1);
    const auto target = rig.server.Make<ReplicatedWriter>();
    auto named = rig.server.replication.Register({.root = target.Handle()}, rig.server.context);
    REQUIRE((named && named.Value().Index() == 5));
    rig.Exchange();
    rig.server.Get(level.members[2].references).target = WeakObjectRef<Object>(target.Handle());
    rig.server.Mark(level.members[2].references.Handle(), "target");
    Stop(rig, rig.IdOf(1, 2));
    rig.server.Pass();
    TestPacket last;
    WritePacket(rig.server, rig.connection, last);
    REQUIRE((last.bytes != 0 && !last.more));
    const ObjectHandle theirs = rig.client.replication.Find(named.Value());
    Stop(rig, named.Value());
    rig.server.Pass();
    (void)rig.PassPackets();
    const auto other = rig.server.Make<ReplicatedWriter>();
    const NetObjectDesc desc{.root = other.Handle()};
    CHECK(rig.server.replication.Register(desc, rig.server.context).Error() ==
          ErrorCode::CapacityExceeded);
    Resolve(rig.server, rig.connection, last, false);
    rig.Exchange();
    CHECK(rig.client.host.IsDetached(rig.Placed(serial, 2)));
    {
        auto kept = rig.client.registry.Resolve<ReplicatedReferences>(rig.client.host.access,
                                                                      rig.Placed(serial, 2));
        REQUIRE(kept);
        CHECK((!theirs.IsNull() && kept.Value().Get().Value()->target.Handle() == theirs));
    }

    auto reused = rig.server.replication.Register(desc, rig.server.context);
    REQUIRE((reused && reused.Value().Index() == 5));
    CHECK(rig.plain.TryPushBack(reused.Value()));
    rig.Exchange();
    CHECK((rig.HasConverged() && rig.LinkOf(1) == NetLevelLink::Open));
}

// 떼어 낸 구성원의 마지막 값이 늦는 동안 다시 켠다. 앞의 놓기가 새로 이은 것을 놓지 않는다.
TEST(NetLevel_ReenablingFinishesAPendingRelease) {
    ReplicationTypes types;
    LevelRig rig(types);
    ServerLevel& level = rig.Open(1);
    const uint32 serial = rig.Load(1);
    rig.Exchange();
    const ObjectHandle placed = rig.Placed(serial, 0);
    const NetObjectId first = rig.IdOf(1, 0);
    CHECK(rig.server.Get(level.members[0].writer).SetSpeed(12));
    Stop(rig, first);
    {
        // 저장하는 중이라 값을 쓸 수 없다. 그래서 놓지 못하고 기다린다.
        auto pin = rig.client.registry.PinForEncode(rig.client.host.access, placed);
        REQUIRE(pin);
        rig.Exchange(2);
        CHECK(rig.client.host.detached == 0);
        CHECK(!rig.AddLate(level, 0).IsNull());
        rig.Exchange(2);
        CHECK((rig.client.host.detached == 1 && rig.client.host.IsBound(placed)));
    }

    CHECK(rig.server.Get(level.members[0].writer).SetSpeed(13));
    rig.Exchange();
    CHECK((rig.HasConverged() && SpeedOf(rig, placed) == 13));
    CHECK(rig.client.host.detached == 1);
    // 앞 번호가 아니라 지금의 번호를 말한다.
    CHECK(rig.client.replication.FindReference(placed).object ==
          rig.server.replication.Find(level.members[0].Root()));
}

// 막혔던 마지막 값은 닫음을 처리하기 전에 한 번 더 쓴다.
TEST(NetLevel_ClosingWritesTheLastValues) {
    ReplicationTypes types;
    LogCounter logs(types.allocator);
    LevelRig rig(types);
    ServerLevel& level = rig.Open(1);
    const uint32 serial = rig.Load(1);
    rig.Exchange();
    const ObjectHandle placed = rig.Placed(serial, 0);
    CHECK(rig.server.Get(level.members[0].writer).SetSpeed(12));
    Stop(rig, rig.IdOf(1, 0));
    {
        auto pin = rig.client.registry.PinForEncode(rig.client.host.access, placed);
        REQUIRE(pin);
        rig.Exchange(2);
        CHECK((rig.client.host.detached == 0 && SpeedOf(rig, placed) == 1));
    }

    rig.Shut(1);
    rig.Speak();
    CHECK(rig.HearMessage());
    CHECK((SpeedOf(rig, placed) == 12 && rig.client.host.IsDetached(placed)));
    CHECK((rig.client.host.detached == 1 && rig.client.host.unbound == 3));
    CHECK((logs.errors == 0 && rig.client.stats.Total(StatReplDetachedUnfinished) == 0.0));
}

// 레벨 메시지를 처리하는 도중의 통지에서 게임 코드가 그 레벨을 내린다.
TEST(NetLevel_LevelMessagesMayUnloadTheLevel) {
    // 명단에 적힌 떼어 냄, 다시 켜기 전에 끝내는 앞의 놓기, 닫음 앞에 억지로 놓기, 닫음 앞의 적용이
    // 마지막 값을 쓰고 놓기다.
    for (uint32 moment = 0; moment < 4; ++moment) {
        ReplicationTypes types;
        LevelRig rig(types);
        ServerLevel& level = rig.Open(1);
        struct Unloader {
            LevelRig* rig;
            uint32 serial;
            uint32 seen;
        } unloader{&rig, rig.Load(1), 0};
        const auto listen = [&]() noexcept {
            rig.client.host.onCallUser = &unloader;
            rig.client.host.onCall = [](void* user, HostCall call, NetObjectId) noexcept {
                auto& self = *static_cast<Unloader*>(user);
                if (call == HostCall::Detach) {
                    ++self.seen;
                    self.rig->client.replication.Levels().Remove(self.serial);
                }
            };
        };
        if (moment == 0) {
            Stop(rig, rig.IdOf(1, 0));
            rig.Report();
            CHECK(rig.HearReport());
            rig.Speak();
            listen();
            CHECK(rig.HearMessage());
        } else {
            rig.Exchange();
            const ObjectHandle placed = rig.Placed(unloader.serial, 0);
            CHECK(rig.server.Get(level.members[0].writer).SetSpeed(12));
            Stop(rig, rig.IdOf(1, 0));
            const auto hear = [&]() noexcept {
                if (moment == 1) {
                    CHECK(!rig.AddLate(level, 0).IsNull());
                } else {
                    rig.Shut(1);
                }

                rig.Speak();
                listen();
                CHECK(rig.HearMessage());
            };
            {
                auto pin = rig.client.registry.PinForEncode(rig.client.host.access, placed);
                REQUIRE(pin);
                rig.Exchange(2);
                CHECK(rig.client.host.detached == 0);
                if (moment != 3) {
                    hear();
                }
            }

            if (moment == 3) {
                hear();
                CHECK(SpeedOf(rig, placed) == 12);
            }
        }

        CHECK((unloader.seen == 1 && rig.client.replication.ObjectCount() == 0));
        CHECK(rig.client.host.unbound == 3);
        rig.client.host.onCall = nullptr;
        rig.client.host.DropLevel(unloader.serial);
        rig.Exchange();
        CHECK(rig.client.replication.Levels().Count() == 0);
        const uint32 again = rig.Load(1);
        if (moment >= 2) {
            (void)rig.Open(1);
        }

        rig.Exchange();
        CHECK((rig.StateOf(again) == NetClientLevelState::Bound && rig.HasConverged()));
    }
}

} // namespace rocks::net::test::net_level_late_tests_file
