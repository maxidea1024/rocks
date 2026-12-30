#include "NetLevelTestSupport.h"

#include <Base/InitializerList.h>
#include <Object/NetApplyContext.h>
#include <TestSupport/Test.h>

// 한 레벨을 여러 연결이 알 때, 연결이 끊길 때, 이은 객체가 처음 값을 받을 때의
// 시험이다(Docs/Design/GameNetworking 6.52·6.54·6.60절).
namespace rocks::net::test::net_level_connection_tests_file {

using namespace reflection_fixture;

namespace {

int32 SpeedOf(LevelRig& rig, ObjectHandle writer) noexcept {
    auto borrow = rig.client.registry.Resolve<ReplicatedWriter>(rig.client.host.access, writer);
    return borrow ? borrow.Value().Get().Value()->speed : -1;
}

// 남은 자리를 모두 쓸 수 있는지다. 하나라도 새면 모자란다.
bool CanFill(LevelRig& rig, uint32 count) noexcept {
    Array<RootRef<ReplicatedWriter>> objects(rig.types.allocator);
    Array<NetObjectId> ids(rig.types.allocator);
    bool filled = true;
    for (uint32 at = 0; at < count; ++at) {
        CHECK(objects.TryPushBack(rig.server.Make<ReplicatedWriter>()));
        auto id =
            rig.server.replication.Register({.root = objects.Last().Handle()}, rig.server.context);
        filled = filled && id;
        if (id) {
            CHECK(ids.TryPushBack(id.Value()));
        }
    }

    for (const NetObjectId id : ids) {
        rig.server.replication.Unregister(id);
    }

    return filled;
}

// 이 연결이 아는 객체가 두 쪽에서 같다.
bool HasGuestConverged(LevelRig& rig, LevelRig& guest, uint32 connection,
                       const ServerLevel& level) noexcept {
    Array<NetObjectId> ids(rig.types.allocator);
    for (const LevelMember& member : level.members) {
        if (const NetObjectId id = rig.server.replication.Find(member.Root()); !id.IsNull()) {
            CHECK(ids.TryPushBack(id));
        }
    }

    return HasConverged(rig.server, guest.client, connection, ids.View()) &&
           rig.server.replication.IsSettled(connection);
}

// 구성원 둘이 저마다 배치 부분을 갖는 레벨이다. 배치는 시험이 정한 까닭으로만 기다린다.
class PlacedLevel final : public PlacementAnswers {
public:
    explicit PlacedLevel(ReplicationTypes& types) noexcept
        : rig(types, {.maxObjects = 16}, {.placementType = TypeIdOf<ReplicatedPlace>()}) {
        rig.client.host.placement = this;
        const TypeId parts[] = {TypeIdOf<ReplicatedWriter>(), TypeIdOf<ReplicatedPlace>()};
        const NetClientLevelMember members[] = {{.parts = parts}, {.parts = parts}};
        auto loaded = rig.client.replication.Levels().TryAdd(
            {.key = LevelRig::KeyOf(1), .name = "Placed", .rosterHash = 1, .members = members});
        CHECK(loaded);
        serial = loaded ? loaded.Value() : 0;
        NetServerLevels& levels = rig.server.replication.Levels();
        auto added = levels.TryAdd({.key = LevelRig::KeyOf(1), .memberCount = 2, .rosterHash = 1});
        CHECK(added);
        level = added ? added.Value() : NetServerLevelId{};
        for (uint32 member = 0; member < 2; ++member) {
            CHECK(!rig.client.host.MakePlaced({.level = serial, .member = member}, parts).IsNull());
            roots[member] = rig.server.Make<ReplicatedWriter>();
            places[member] = rig.server.Make<ReplicatedPlace>();
            const NetBasePart base[] = {{.object = places[member].Handle()}};
            CHECK(levels.Register(level, member,
                                  {.root = roots[member].Handle(), .subobjects = base},
                                  rig.server.context));
        }

        CHECK(levels.Publish(level));
        for (uint32 member = 0; member < 2; ++member) {
            ids[member] = levels.MemberId(level, member);
            CHECK(!ids[member].IsNull());
        }
    }

    PlacedLevel(const PlacedLevel&) = delete;
    PlacedLevel& operator=(const PlacedLevel&) = delete;

    // 복제를 끝낸 뒤에도 같은 번호다.
    NetObjectId IdOf(uint32 member) const noexcept {
        return ids[member];
    }

    // 번호까지만 받게 한다. 구성원의 레코드는 아직 오지 않는다.
    void Bind() noexcept {
        rig.Report();
        CHECK(rig.HearReport());
        rig.Speak();
        CHECK(rig.HearMessage());
    }

    NetPlacementAnswer PlacementOf(NetObjectId id) noexcept override {
        if (id == IdOf(0) && !parent.IsNull() && rig.client.replication.Find(parent).IsNull()) {
            return NetPlacementAnswer{.state = NetPlacementState::Missing};
        }

        if (id == IdOf(0) && cycles && placed[1] == 0) {
            return NetPlacementAnswer{.state = NetPlacementState::Cycle, .blocker = IdOf(1)};
        }

        return NetPlacementAnswer{};
    }

    bool Place(NetObjectId id) noexcept override {
        ++placed[id == IdOf(0) ? 0 : 1];
        return true;
    }

    bool Hold(NetObjectId) noexcept override {
        return false;
    }

    bool UseFinalPlace(NetObjectId) noexcept override {
        ++forced;
        return false;
    }

    LevelRig rig;
    RootRef<ReplicatedWriter> roots[2];
    RootRef<ReplicatedPlace> places[2];
    NetServerLevelId level{};
    NetObjectId ids[2]{};
    uint32 serial = 0;
    // 첫 구성원은 이 객체가 생길 때까지 기다린다.
    NetObjectId parent{};
    // 첫 구성원은 둘째가 옮겨질 때까지 둘째와의 고리에 있다.
    bool cycles = false;
    uint32 placed[2]{};
    uint32 forced = 0;
};

// 많은 레벨을 내리는 차례다: 앞에서부터, 뒤에서부터, 하나 걸러.
constexpr uint32 OrderCount = 3;

uint32 PickOf(uint32 order, uint32 at, uint32 count) noexcept {
    return order == 0       ? at
           : order == 1     ? count - 1 - at
           : at < count / 2 ? at * 2
                            : (at - count / 2) * 2 + 1;
}

} // namespace

// 한 연결이 내리거나 끊겨도 다른 연결이 아는 번호는 남는다.
TEST(NetLevel_ConnectionsHoldTheNumbersApart) {
    for (const bool disconnects : {false, true}) {
        ReplicationTypes types;
        LevelRig rig(types, {.maxObjects = 7});
        LevelRig guest(types);
        auto added = rig.server.replication.AddConnection(0);
        REQUIRE(added);
        const uint32 second = added.Value();
        ServerLevel& level = rig.Open(1);
        const uint32 serial = rig.Load(1);
        (void)rig.Place(1, serial, 102);
        const uint32 theirs = guest.Load(1);
        const ObjectHandle outside = guest.Place(1, theirs, 102);
        rig.Exchange();
        rig.ExchangeWith(guest, second);
        CHECK((rig.HasConverged() && HasGuestConverged(rig, guest, second, level)));
        const NetObjectId late = rig.AddLate(level, 102);
        REQUIRE(!late.IsNull());
        rig.Exchange();
        rig.ExchangeWith(guest, second);
        CHECK((rig.HasConverged() && guest.client.host.IsBound(outside)));

        // 하나가 떠난다. 다른 쪽은 계속 받는다.
        if (disconnects) {
            rig.server.replication.RemoveConnection(rig.connection);
        } else {
            rig.Unload(serial);
            rig.Exchange();
            CHECK(rig.LinkOf(1) == NetLevelLink::None);
        }

        CHECK(rig.server.Get(level.members[0].writer).SetSpeed(70));
        CHECK(rig.server.Get(level.lates[0].writer).SetSpeed(71));
        rig.ExchangeWith(guest, second);
        CHECK(guest.client.host.unbound == 0);
        CHECK(SpeedOf(guest, guest.Placed(theirs, 0)) == 70);
        CHECK(SpeedOf(guest, outside) == 71);

        // 구성원 하나와 추가 객체가 끝난다. 구성원의 번호는 레벨이 갖고, 추가 객체의 것은 남은
        // 연결이 확인하면 놓인다.
        rig.server.replication.Unregister(rig.IdOf(1, 0));
        rig.server.replication.Unregister(late);
        CHECK(!CanFill(rig, 2));
        rig.ExchangeWith(guest, second);
        CHECK(guest.client.host.destroyed == 2);
        CHECK((CanFill(rig, 2) && !CanFill(rig, 3)));
        if (!disconnects) {
            const uint32 again = rig.Load(1);
            rig.Exchange();
            CHECK((rig.HasConverged() && rig.Placed(again, 0).IsNull()));
        }

        // 레벨을 내린다. 마지막 연결이 닫음을 확인해야 번호가 놓인다.
        rig.Shut(1);
        if (!disconnects) {
            rig.Exchange();
        }

        CHECK(!CanFill(rig, 6));
        rig.ExchangeWith(guest, second);
        CHECK(guest.StateOf(theirs) == NetClientLevelState::Closed);
        CHECK((CanFill(rig, 6) && rig.server.replication.ObjectCount() == 0));
    }
}

// 어느 상태에서 끊겨도 자리가 새지 않는다. 서버의 레벨을 먼저 내리든 나중에 내리든 같다.
TEST(NetLevel_DisconnectsReleaseInEveryState) {
    enum class State : uint8 {
        Unreported,
        Waiting,
        Sending,
        Open,
        LateSending,
        Closing,      // 닫음이 도착하지 않았다
        ClosedByUs,   // 이쪽이 닫았고 상대는 내리지 않았다
        Reopened,     // 닫는 항목과 새 항목이 같은 자리를 안다
        ReopenedOpen, // 앞의 것은 닫혔고 새 항목은 보내는 중이다
        Count,
    };
    for (uint32 at = 0; at < static_cast<uint32>(State::Count); ++at) {
        for (const bool shutFirst : {false, true}) {
            const auto state = static_cast<State>(at);
            ReplicationTypes types;
            LevelRig rig(types, {.maxObjects = 7});
            uint32 serial = rig.Load(1);
            (void)rig.Place(1, serial, 102);
            if (state != State::Waiting) {
                (void)rig.Open(1);
            }

            const auto hearReports = [&]() noexcept {
                rig.Report();
                while (rig.HearReport()) {
                }
            };
            if (state != State::Unreported) {
                hearReports();
                rig.Speak();
            }

            if (state >= State::Open) {
                rig.Exchange();
            }

            if (state >= State::LateSending) {
                CHECK(!rig.AddLate(*rig.FindOpen(1), 102).IsNull());
                rig.Speak();
                CHECK(rig.down.Count() == 1);
            }

            if (state >= State::Closing) {
                if (state == State::Closing) {
                    rig.Speak();
                } else {
                    rig.Exchange();
                }
            }

            if (state == State::ClosedByUs) {
                rig.Shut(1);
                rig.Exchange();
                CHECK(rig.StateOf(serial) == NetClientLevelState::Closed);
            } else if (state >= State::Closing) {
                rig.Unload(serial);
                if (state != State::Closing) {
                    serial = rig.Load(1);
                }

                hearReports();
                rig.Speak();
                CHECK(rig.down.Count() != 0);
                if (state == State::ReopenedOpen) {
                    CHECK(rig.HearMessage());
                }
            }

            const auto shut = [&]() noexcept {
                if (rig.FindOpen(1) != nullptr) {
                    rig.Shut(1);
                }
            };
            if (shutFirst) {
                shut();
            }

            rig.server.replication.RemoveConnection(rig.connection);
            shut();
            CHECK((rig.server.replication.AwaitingReuse() == 0 && CanFill(rig, 6)));
            CHECK(rig.server.replication.ObjectCount() == 0);

            // 받는 쪽도 모두 푼다. 놓인 객체는 남는다.
            rig.client.replication.Clear(rig.client.context);
            CHECK((rig.client.replication.ObjectCount() == 0 &&
                   rig.client.host.bound == rig.client.host.unbound));
            CHECK(rig.client.host.destroyed == 0);
        }
    }
}

// 다시 접속하면 처음부터 다시 묶는다. 앞의 접속이 어디에서 끊겼든 같다.
TEST(NetLevel_ReconnectingBindsTheSameObjects) {
    // 묶인 때, 버리는 번호가 있는 때, 서버가 닫은 때, 답을 기다리는 때다.
    for (uint32 state = 0; state < 4; ++state) {
        ReplicationTypes types;
        LevelRig rig(types);
        if (state != 3) {
            (void)rig.Open(1);
            (void)rig.Open(2);
        }

        uint32 serial = rig.Load(1);
        const uint32 other = rig.Load(2);
        rig.Exchange();
        if (state == 1) {
            rig.Unload(other);
            CHECK(rig.client.replication.Levels().Count() == 2);
        } else if (state == 2) {
            rig.Shut(1);
            rig.Exchange();
        }

        const ObjectHandle placed = rig.Placed(serial, 0);
        rig.server.replication.RemoveConnection(rig.connection);
        rig.client.replication.Clear(rig.client.context);
        CHECK(rig.client.replication.Levels().Count() == 0);
        auto added = rig.server.replication.AddConnection(0);
        REQUIRE(added);
        rig.connection = added.Value();
        // 앞 접속의 메시지는 새 접속에 오지 않는다.
        while (rig.up.Count() != 0) {
            rig.up.Pop();
        }

        while (rig.down.Count() != 0) {
            rig.down.Pop();
        }

        if (rig.FindOpen(1) == nullptr) {
            (void)rig.Open(1);
        }

        serial = rig.Announce(1); // 번호는 다시 1부터라 같은 객체를 가리킨다
        CHECK(serial == 1);
        rig.Exchange();
        CHECK((rig.StateOf(serial) == NetClientLevelState::Bound && rig.HasConverged()));
        CHECK((rig.client.host.IsBound(placed) && rig.client.host.destroyed == 0));
        CHECK(rig.client.replication.Find(rig.IdOf(1, 0)) == placed);
    }
}

// 아무것도 넣지 않은 연결은 서버가 내렸다 올려도 다시 올리지 않는다.
TEST(NetLevel_UnheardLevelsReopenWithoutReload) {
    // 채널이 차 있음, 구성원이 없음, 구성원이 없고 켰다 끈 객체가 있음이다.
    for (uint32 reason = 0; reason < 3; ++reason) {
        ReplicationTypes types;
        LevelRig rig(types, {.maxObjects = 16});
        const LevelOptions options{.members = reason == 0 ? 4u : 0u};
        ServerLevel& level = rig.Open(1, options);
        const uint32 serial = rig.Load(1, options);
        const ObjectHandle outside = rig.Place(1, serial, 102);
        if (reason == 0) {
            rig.down.room.now = 8;
        } else if (reason == 2) {
            const NetObjectId id = rig.AddLate(level, 102);
            rig.server.replication.StopReplication(id, rig.server.context);
        }

        rig.Exchange(2);
        CHECK(rig.down.attempts == 0);
        rig.Shut(1);
        rig.Exchange(2);
        CHECK((rig.down.attempts == 0 && rig.LinkOf(1) == NetLevelLink::Waiting));
        CHECK(rig.server.replication.AwaitingReuse() == 0);
        CHECK(rig.StateOf(serial) ==
              (reason == 0 ? NetClientLevelState::Waiting : NetClientLevelState::Bound));

        rig.down.room.now = NetMaxReliableMessageBytes;
        ServerLevel& again = rig.Open(1, options);
        CHECK(!rig.AddLate(again, 102).IsNull());
        rig.Exchange();
        CHECK(rig.client.replication.Levels().TakeReload() == 0);
        CHECK((rig.StateOf(serial) == NetClientLevelState::Bound && rig.HasConverged()));
        CHECK(rig.client.host.IsBound(outside));

        // 하나라도 들었으면 그 값은 저장된 것이 아니므로 다시 올려야 한다.
        rig.Shut(1);
        rig.Exchange();
        CHECK(rig.StateOf(serial) == NetClientLevelState::Closed);
        (void)rig.Open(1, options);
        rig.Exchange();
        CHECK(rig.client.replication.Levels().TakeReload() == serial);
    }
}

// 아무것도 넣지 않은 채 서버가 내린 뒤에 받는 쪽도 내리거나, 서버가 다른 내용으로 다시 올린다.
TEST(NetLevel_UnheardLevelsMayChange) {
    enum class Change : uint8 {
        Unload,
        OtherHash,
        OtherCount,
        Count
    };
    for (uint32 at = 0; at < static_cast<uint32>(Change::Count); ++at) {
        const auto change = static_cast<Change>(at);
        ReplicationTypes types;
        LogCounter logs(types.allocator);
        LevelRig rig(types);
        (void)rig.Open(1);
        const uint32 serial = rig.Load(1);
        rig.down.room.now = 8;
        rig.Exchange(2);
        rig.Shut(1);
        rig.Exchange(2);
        CHECK((rig.down.attempts == 0 && rig.LinkOf(1) == NetLevelLink::Waiting));
        rig.down.room.now = NetMaxReliableMessageBytes;
        if (change == Change::Unload) {
            rig.Unload(serial);
            rig.Exchange();
            CHECK((rig.LinkOf(1) == NetLevelLink::None &&
                   rig.client.replication.Levels().Count() == 0));
            (void)rig.Open(1);
            const uint32 again = rig.Load(1);
            rig.Exchange();
            CHECK((rig.StateOf(again) == NetClientLevelState::Bound && rig.HasConverged()));
            CHECK(logs.errors == 0);
            continue;
        }

        (void)rig.Open(1, {.members = change == Change::OtherCount ? 5u : 4u,
                           .hash = change == Change::OtherHash ? 0x4321u : 0x1234u});
        rig.Exchange(2);
        CHECK(rig.server.replication.Levels().MismatchOf(rig.connection) != nullptr);
        CHECK((rig.down.attempts == 0 && logs.errors == 1));
        CHECK(rig.StateOf(serial) == NetClientLevelState::Waiting);
    }
}

// 옛 레코드의 결말이 닫힌 동안이나 다시 연 뒤에 온다. 새 번의 기록을 바꾸지 않는다.
TEST(NetLevel_LateFatesDoNotTouchTheNewBinding) {
    for (uint32 shape = 0; shape < 4; ++shape) {
        const bool delivered = shape % 2 != 0;
        const bool whileClosed = shape / 2 != 0;
        ReplicationTypes types;
        LevelRig rig(types);
        ServerLevel& level = rig.Open(1);
        const uint32 serial = rig.Load(1);
        rig.Exchange();
        CHECK(rig.server.Get(level.members[0].writer).SetSpeed(50));
        rig.server.Pass();
        TestPacket old;
        WritePacket(rig.server, rig.connection, old);
        REQUIRE((old.bytes != 0 && !old.more));
        rig.Unload(serial);
        if (delivered) {
            CHECK(ReadPacket(rig.client, old.Body()) == ErrorCode::None);
        }

        rig.Report();
        CHECK(rig.HearReport());
        CHECK(rig.RecordOf(rig.IdOf(1, 0)) == NetRecordState::None);
        if (whileClosed) {
            Resolve(rig.server, rig.connection, old, delivered);
            CHECK(rig.RecordOf(rig.IdOf(1, 0)) == NetRecordState::None);
        }

        rig.Speak();
        CHECK(rig.HearMessage());
        const uint32 again = rig.Load(1);
        rig.Report();
        CHECK(rig.HearReport());
        rig.Speak();
        CHECK(rig.HearMessage());
        CHECK(rig.RecordOf(rig.IdOf(1, 0)) == NetRecordState::Present);
        if (!whileClosed) {
            Resolve(rig.server, rig.connection, old, delivered);
            CHECK(rig.RecordOf(rig.IdOf(1, 0)) == NetRecordState::Present);
        }

        rig.Exchange();
        CHECK((rig.HasConverged() && SpeedOf(rig, rig.Placed(again, 0)) == 50));
    }
}

// 옛 레코드의 결말이 하나도 오지 않은 채 거듭 다시 연다. 회차가 다 차면 결말이 올 때까지 멈춘다.
TEST(NetLevel_BindingWaitsForOldFates) {
    ReplicationTypes types;
    LevelRig rig(types);
    ServerLevel& level = rig.Open(1);
    Array<TestPacket> old(types.allocator);
    uint32 serial = rig.Load(1);
    for (uint32 turn = 0; turn < 12; ++turn) {
        rig.Report();
        while (rig.HearReport()) {
        }

        CHECK(rig.server.Get(level.members[0].writer).SetSpeed(static_cast<int32>(100 + turn)));
        rig.Speak();
        while (rig.HearMessage()) {
        }

        CHECK(rig.StateOf(serial) == NetClientLevelState::Bound);
        TestPacket packet;
        WritePacket(rig.server, rig.connection, packet);
        if (packet.bytes != 0) {
            CHECK(old.TryPushBack(packet));
        }

        rig.Unload(serial);
        serial = rig.Load(1);
    }

    CHECK((old.Size() > 1 && old.Size() < 12)); // 멈춘 때가 있다
    rig.Exchange();
    CHECK(!rig.server.replication.IsSettled(rig.connection));
    for (const TestPacket& packet : old) {
        Resolve(rig.server, rig.connection, packet, false);
    }

    rig.Exchange();
    CHECK((rig.HasConverged() && SpeedOf(rig, rig.Placed(serial, 0)) == 111));
}

// 여는 때 이 연결의 범위 밖인 구성원이다. 번호는 받고 레코드는 들어온 뒤에 온다.
TEST(NetLevel_MembersMayStartOutOfScope) {
    ReplicationTypes types;
    LevelRig rig(types);
    ServerLevel& level = rig.Open(1);
    const uint32 serial = rig.Load(1);
    const NetObjectId id = rig.IdOf(1, 0);
    CHECK(rig.server.replication.SetFilter(id, NetObjectFilter::OwnerOnly, false));
    CHECK(rig.server.Get(level.members[0].writer).SetSpeed(33));
    rig.Exchange();
    const ObjectHandle placed = rig.Placed(serial, 0);
    CHECK((rig.RecordOf(id) == NetRecordState::Paused && rig.client.host.IsBound(placed)));
    CHECK((SpeedOf(rig, placed) == 0 && rig.server.replication.IsSettled(rig.connection)));

    CHECK(rig.server.replication.SetOwner(id, rig.connection));
    rig.Exchange();
    CHECK((rig.HasConverged() && SpeedOf(rig, placed) == 33));
    CHECK(rig.server.replication.SetOwner(id, 0));
    rig.Exchange();
    CHECK(rig.RecordOf(id) == NetRecordState::Paused);
    CHECK((rig.client.host.destroyed == 0 && rig.client.host.IsBound(placed)));

    // 멈춘 채 끝나도 받는 쪽에서 없어진다.
    rig.server.replication.Unregister(id);
    rig.Exchange();
    CHECK((rig.client.host.destroyed == 1 && rig.Placed(serial, 0).IsNull()));
}

// 묶기 전에 한쪽이 기본 부분을 이미 없앴다.
TEST(NetLevel_BasePartsMayBeMissing) {
    {
        // 서버의 것이 없다. 받는 쪽의 것도 없앤다.
        ReplicationTypes types;
        LevelRig rig(types);
        NetServerLevels& replicated = rig.server.replication.Levels();
        auto added = replicated.TryAdd(
            {.key = LevelRig::KeyOf(1), .name = "Parts", .memberCount = 2, .rosterHash = 0x1234});
        REQUIRE(added);
        const LevelMember first = rig.MakeMember(0);
        const LevelMember second = rig.MakeMember(1);
        const NetBasePart parts[] = {{.type = TypeIdOf<ReplicatedWriter>()}};
        CHECK(replicated.Register(added.Value(), 0, {.root = first.Root()}, rig.server.context));
        CHECK(replicated.Register(added.Value(), 1, {.root = second.Root(), .subobjects = parts},
                                  rig.server.context));
        CHECK(replicated.Publish(added.Value()));
        const uint32 serial = rig.Load(1, {.members = 2});
        rig.Exchange();
        const NetObjectId ids[] = {replicated.MemberId(added.Value(), 0),
                                   replicated.MemberId(added.Value(), 1)};
        CHECK(HasConverged(rig.server, rig.client, rig.connection, ids));
        CHECK((rig.client.host.subobjectsDestroyed == 1 &&
               rig.client.host.IsBound(rig.Placed(serial, 1))));
    }

    // 받는 쪽의 것이 없다. 그 부분의 값은 버리고 나머지는 온다.
    ReplicationTypes types;
    LogCounter logs(types.allocator);
    LevelRig rig(types);
    ServerLevel& level = rig.Open(1);
    const uint32 serial = rig.Load(1);
    const ObjectHandle root = rig.Placed(serial, 1);
    CHECK(rig.client.host.LoseBasePart(root, 1));
    rig.Exchange();
    CHECK((rig.StateOf(serial) == NetClientLevelState::Bound && rig.client.host.IsBound(root)));
    CHECK(rig.server.Get(level.members[1].writer).SetSpeed(5));
    rig.server.Get(level.members[1].inventory).coins = 9;
    rig.server.Mark(level.members[1].inventory.Handle(), "coins");
    rig.Exchange();
    CHECK(rig.server.replication.IsSettled(rig.connection));
    const ReplicatedInventory* inventory = rig.client.Get<ReplicatedInventory>(rig.IdOf(1, 1));
    CHECK((inventory != nullptr && inventory->coins == 9));
    CHECK(logs.errors == 0);
    rig.Unload(serial);
    rig.Exchange();
    CHECK(rig.client.replication.Levels().Count() == 0);
}

// 저장된 값과 같은 필드는 알리지 않는다. 다르면 객체에 있던 값이 이전 값이다.
TEST(NetLevel_FirstValuesTellOnlyWhatDiffers) {
    struct Heard {
        uint32 power = 0;
        uint32 charge = 0;
        uint32 others = 0;
        uint32 subscribed = 0;
        int32 previous = 0;
        NetApplyKind kind = NetApplyKind::None;
    };

    ReplicationTypes types;
    LevelRig rig(types);
    const TypeId parts[] = {TypeIdOf<ReplicatedListener>()};
    const NetClientLevelMember members[] = {{.parts = parts}};
    auto serial = rig.client.replication.Levels().TryAdd(
        {.key = LevelRig::KeyOf(1), .name = "Heard", .rosterHash = 1, .members = members});
    REQUIRE(serial);
    const ObjectHandle placed =
        rig.client.host.MakePlaced({.level = serial.Value(), .member = 0}, parts);

    NetServerLevels& replicated = rig.server.replication.Levels();
    auto level = replicated.TryAdd({.key = LevelRig::KeyOf(1), .memberCount = 1, .rosterHash = 1});
    REQUIRE(level);
    const auto root = rig.server.Make<ReplicatedListener>();
    rig.server.Get(root).power = 5;
    rig.server.Get(root).charge = 6;
    CHECK(replicated.Register(level.Value(), 0, {.root = root.Handle()}, rig.server.context));
    CHECK(replicated.Publish(level.Value()));

    Heard heard;
    {
        auto borrow =
            rig.client.registry.Resolve<ReplicatedListener>(rig.client.host.access, placed);
        REQUIRE(borrow);
        ReplicatedListener& saved = *borrow.Value().Get().Value();
        saved.power = 5;
        saved.charge = 2;
        saved.user = &heard;
        saved.onCall = [](void* user, ReplicatedListener&, const ReplicatedCall& call) noexcept {
            auto& told = *static_cast<Heard*>(user);
            if (call.name == "On.charge") {
                ++told.charge;
                told.previous = call.previous;
                told.kind = NetApplyContext::Current().kind;
            } else {
                ++(call.name == "On.power" || call.name == "Apply.power" ? told.power
                                                                         : told.others);
            }
        };
    }

    CHECK(rig.client.registry.TrySubscribeAll(
        rig.client.host.access, placed,
        FieldChangeDelegate::CreateLambda(
            [&heard](ObjectHandle, Guid) noexcept { ++heard.subscribed; })));
    rig.Exchange();
    const NetObjectId ids[] = {replicated.MemberId(level.Value(), 0)};
    CHECK(HasConverged(rig.server, rig.client, rig.connection, ids));
    CHECK((heard.charge == 1 && heard.previous == 2 && heard.kind == NetApplyKind::Update));
    CHECK((heard.power == 0 && heard.others == 0 && heard.subscribed == 1));
}

// 이은 객체의 배치는 첫 레코드가 올 때까지 받은 적이 없다. 그 앞에서 다시 옮기면 원점으로 간다.
TEST(NetLevel_PlacesAreNotUsedBeforeTheyArrive) {
    ReplicationTypes types;
    PlacedLevel scene(types);
    LevelRig& rig = scene.rig;
    scene.Bind();
    const NetObjectId id = scene.IdOf(0);
    CHECK(rig.client.host.IsBound(rig.client.replication.Find(id)));
    rig.client.replication.RequestPlace(id);
    CHECK(rig.client.replication.ApplyPending(rig.client.context, 0) == 0);
    CHECK((scene.placed[0] == 0 && !rig.client.replication.IsPlacePending(id)));

    rig.Exchange();
    CHECK((scene.placed[0] == 1 && scene.placed[1] == 1));
    rig.client.replication.RequestPlace(id);
    CHECK(rig.client.replication.ApplyPending(rig.client.context, 0) == 0);
    CHECK(scene.placed[0] == 2);
}

// 고리를 풀려고 상대를 다시 옮길 때도 같다. 상대의 자리가 온 뒤에 풀린다.
TEST(NetLevel_CyclesDoNotUsePlacesThatDidNotArrive) {
    ReplicationTypes types;
    PlacedLevel scene(types);
    LevelRig& rig = scene.rig;
    const NetObjectId other = scene.IdOf(1);
    CHECK(rig.server.replication.SetFilter(other, NetObjectFilter::OwnerOnly, false));
    scene.cycles = true;
    rig.Exchange();
    CHECK(rig.client.host.IsBound(rig.client.replication.Find(other)));
    CHECK((scene.placed[0] == 0 && scene.placed[1] == 0));
    CHECK(rig.client.replication.IsPlacePending(scene.IdOf(0)));

    CHECK(rig.server.replication.SetOwner(other, rig.connection));
    rig.Exchange();
    CHECK((scene.placed[0] == 1 && scene.placed[1] == 1));
    CHECK(!rig.client.replication.IsPlacePending(scene.IdOf(0)));
}

// 끝난 구성원이 아직 만들지 못한 부모를 기다린다. 닫음을 처리할 때 부모를 만들고 그 자리에 놓는다.
TEST(NetLevel_ClosingMakesTheParentsItWaitsFor) {
    ReplicationTypes types;
    LogCounter logs(types.allocator);
    PlacedLevel scene(types);
    LevelRig& rig = scene.rig;
    rig.Exchange();
    CHECK(scene.placed[0] == 1);

    const auto parent = rig.server.Make<ReplicatedWriter>();
    auto made = rig.server.replication.Register({.root = parent.Handle()}, rig.server.context);
    REQUIRE(made);
    scene.parent = made.Value();
    rig.client.host.spawnError = ErrorCode::Busy;
    const NetObjectId id = scene.IdOf(0);
    rig.server.Get(scene.places[0]).target = WeakObjectRef<Object>(parent.Handle());
    rig.server.Mark(scene.places[0].Handle(), "target");
    rig.server.replication.StopReplication(id, rig.server.context);
    rig.Exchange(2);
    CHECK((rig.client.host.detached == 0 && scene.placed[0] == 1));
    CHECK(rig.client.replication.Find(scene.parent).IsNull());

    rig.client.host.spawnError = ErrorCode::None;
    rig.server.replication.Levels().Remove(scene.level);
    rig.Speak();
    CHECK(rig.HearMessage());
    CHECK(rig.StateOf(scene.serial) == NetClientLevelState::Closed);
    CHECK(!rig.client.replication.Find(scene.parent).IsNull());
    CHECK((scene.placed[0] == 2 && scene.forced == 0 && rig.client.host.detached == 1));
    CHECK((logs.errors == 0 && rig.client.stats.Total(StatReplDetachedUnfinished) == 0.0));
}

// 많은 레벨을 앞에서부터, 뒤에서부터, 하나 걸러 내린다.
TEST(NetLevel_ManyEntriesAreErasedInAnyOrder) {
    ReplicationTypes types;
    LevelRig rig(types);
    constexpr uint32 Count = 300;
    constexpr LevelOptions Empty{.members = 0};
    for (uint32 order = 0; order < OrderCount; ++order) {
        uint32 serials[Count]{};
        for (uint32 key = 0; key < Count; ++key) {
            serials[key] = rig.Load(key + 1, Empty);
        }

        rig.Exchange(2);
        const uint32 first = serials[0];
        for (uint32 at = 0; at < Count; ++at) {
            const uint32 key = PickOf(order, at, Count);
            rig.Unload(first + key);
            serials[key] = 0;
            if (at % 7 == 0) {
                rig.Exchange(2);
                for (uint32 other = 0; other < Count; other += 13) {
                    CHECK(rig.LinkOf(other + 1) ==
                          (serials[other] != 0 ? NetLevelLink::Waiting : NetLevelLink::None));
                }
            }
        }

        rig.Exchange(2);
        CHECK(rig.client.replication.Levels().Count() == 0);
        CHECK(rig.server.replication.IsSettled(rig.connection));
    }
}

// 서버가 먼저 닫은 항목은 내렸다는 보고가 지운다. 지운 자리를 모으기 전에 같은 레벨을 다시 올린다.
TEST(NetLevel_ClosedEntriesAreErasedWhileOthersArrive) {
    ReplicationTypes types;
    LevelRig rig(types);
    constexpr uint32 Count = 200;
    constexpr LevelOptions One{.members = 1};
    for (uint32 order = 0; order < OrderCount; ++order) {
        uint32 serials[Count]{};
        for (uint32 key = 0; key < Count; ++key) {
            (void)rig.Open(key + 1, One);
            serials[key] = rig.Load(key + 1, One);
        }

        rig.Exchange(3);
        CHECK(rig.HasConverged());
        for (uint32 key = 0; key < Count; ++key) {
            rig.Shut(key + 1);
        }

        rig.Exchange(2);
        bool reloaded[Count]{};
        for (uint32 at = 0; at < Count; ++at) {
            const uint32 key = PickOf(order, at, Count);
            CHECK(rig.StateOf(serials[key]) == NetClientLevelState::Closed);
            rig.Unload(serials[key]);
            serials[key] = 0;
            if (at % 5 == 0) {
                serials[key] = rig.Load(key + 1, One);
                reloaded[key] = true;
            }

            if (at % 7 == 0) {
                rig.Exchange(2);
                for (uint32 other = 0; other < Count; ++other) {
                    if (serials[other] == 0 || reloaded[other]) {
                        CHECK(rig.LinkOf(other + 1) ==
                              (reloaded[other] ? NetLevelLink::Waiting : NetLevelLink::None));
                    }
                }
            }
        }

        // 다시 올린 것은 그대로 이어진다.
        for (uint32 key = 0; key < Count; ++key) {
            if (reloaded[key]) {
                (void)rig.Open(key + 1, One);
            }
        }

        rig.Exchange(3);
        CHECK((rig.HasConverged() && rig.client.replication.Levels().Count() == Count / 5));
        for (uint32 key = 0; key < Count; ++key) {
            if (reloaded[key]) {
                CHECK(rig.StateOf(serials[key]) == NetClientLevelState::Bound);
                rig.Unload(serials[key]);
                rig.Shut(key + 1);
            }
        }

        rig.Exchange(3);
        CHECK(rig.client.replication.Levels().Count() == 0);
        CHECK((rig.server.replication.IsSettled(rig.connection) &&
               rig.server.replication.AwaitingReuse() == 0));
    }
}

} // namespace rocks::net::test::net_level_connection_tests_file
