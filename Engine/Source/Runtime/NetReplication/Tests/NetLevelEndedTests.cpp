#include "NetLevelTestSupport.h"

#include <Base/InitializerList.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 복제를 끊은 뒤에 없어진 레벨의 객체와, 마지막 값을 담지 못하고 끊은 객체다
// (Docs/Design/GameNetworking 6.53절).
namespace rocks::net::test::net_level_ended_tests_file {

using namespace reflection_fixture;

namespace {

constexpr uint32 LateEntity = 100;

// 끊은 뒤의 파괴가 오는 때다.
enum class Moment : uint8 {
    Settled,       // 떼어 냄을 들은 뒤
    StopInFlight,  // 떼어 냄을 보내지 않았다
    RosterFlying,  // 명단의 번호가 도착하기 전에 끊고 없앴다
    BeforeLoading, // 받는 쪽이 올리기 전에 끊고 없앴다
    Count,
};

struct Ended {
    Ended(ReplicationTypes& types, Moment moment, bool isListed) noexcept
        : rig(types, {.maxObjects = 16}), level(rig.Open(1)), listed(isListed) {
        const auto place = [this]() noexcept {
            serial = rig.Load(1);
            const ObjectHandle outside = rig.Place(1, serial, LateEntity);
            placed = listed ? rig.Placed(serial, 0) : outside;
        };
        if (moment != Moment::BeforeLoading) {
            place();
        }

        if (moment == Moment::RosterFlying) {
            rig.Report();
            CHECK(rig.HearReport());
            rig.Speak();
        } else {
            rig.Exchange();
        }

        id = listed ? rig.IdOf(1, 0) : rig.AddLate(level, LateEntity);
        CHECK(!id.IsNull());
        if (moment == Moment::RosterFlying) {
            rig.Speak();
        } else {
            rig.Exchange();
        }

        CHECK(End().Error() == ErrorCode::AlreadyExists); // 아직 복제한다
        rig.server.replication.StopReplication(id, rig.server.context);
        if (moment == Moment::Settled) {
            rig.Exchange();
            CHECK((rig.client.host.detached == 1 && rig.client.host.IsDetached(placed)));
        }

        CHECK(End(listed ? 1u : 0u).Error() ==
              (listed ? ErrorCode::AlreadyExists : ErrorCode::InvalidArgument));
        CHECK(End());
        if (moment == Moment::BeforeLoading) {
            place();
        }
    }

    Result<void> End() noexcept {
        return End(listed ? 0u : NetLateMemberDesc::NotInRoster);
    }

    Result<void> End(uint32 member) noexcept {
        return rig.server.replication.Levels().AddEndedLate(
            level.id, LevelRig::EntityOf(1, listed ? member : LateEntity), member);
    }

    LevelRig rig;
    ServerLevel& level;
    bool listed;
    uint32 serial = 0;
    ObjectHandle placed{};
    NetObjectId id{};
};

} // namespace

// 어느 때에 없어져도 두 쪽 모두에 없고, 다시 켤 수 없다.
TEST(NetLevel_DetachedObjectsCanStillEnd) {
    ReplicationTypes types;
    LogCounter logs(types.allocator);
    for (const bool listed : {true, false}) {
        for (uint8 at = 0; at < static_cast<uint8>(Moment::Count); ++at) {
            const auto moment = static_cast<Moment>(at);
            Ended ended(types, moment, listed);
            LevelRig& rig = ended.rig;
            CHECK(ended.End().Error() == ErrorCode::AlreadyExists);
            CHECK(rig.AddLate(ended.level, listed ? 0 : LateEntity).IsNull());
            rig.Exchange();
            CHECK((rig.client.host.destroyed == 1 && rig.HasConverged()));
            CHECK(rig.client.host.lastReason == NetDestroyReason::Destroyed);
            const NetPlacedObject gone{.level = ended.serial,
                                       .member = listed ? 0 : NetPlacedObject::NotInRoster,
                                       .entity = LevelRig::EntityOf(1, listed ? 0 : LateEntity)};
            CHECK(rig.client.host.FindPlaced(gone).IsNull());
            CHECK(!rig.Placed(ended.serial, 1).IsNull());
            CHECK(rig.server.replication.AwaitingReuse() == 0);

            // 뒤에 다시 올린 쪽에도 없다. 명단의 끝을 들었으면 추가 block은 가지 않는다.
            rig.Unload(ended.serial);
            rig.Exchange();
            const uint32 again = rig.Load(1);
            (void)rig.Place(1, again, LateEntity);
            rig.Exchange();
            CHECK((rig.client.host.destroyed == 2 && rig.HasConverged()));
            CHECK(!rig.Placed(again, 1).IsNull());
            rig.Unload(again);
            rig.Shut(1);
            rig.Exchange();
            CHECK(rig.server.replication.AwaitingReuse() == 0);
        }
    }

    CHECK(logs.errors == 0);
}

// 떼어 내고 다시 켠 것을 떼어 낸 뒤에 없앤다. 연결은 앞의 번호를 모두 잊은 뒤에 파괴를 듣는다.
TEST(NetLevel_ReenabledObjectsCanStillEnd) {
    for (const bool settles : {true, false}) {
        ReplicationTypes types;
        LevelRig rig(types, {.maxObjects = 16});
        ServerLevel& level = rig.Open(1);
        const uint32 serial = rig.Load(1);
        rig.Exchange();
        rig.server.replication.StopReplication(rig.IdOf(1, 0), rig.server.context);
        const NetObjectId again = rig.AddLate(level, 0);
        REQUIRE(!again.IsNull());
        if (settles) {
            rig.Exchange();
            CHECK(rig.client.host.IsBound(rig.Placed(serial, 0)));
        }

        rig.server.replication.StopReplication(again, rig.server.context);
        CHECK(rig.server.replication.Levels().AddEndedLate(level.id, LevelRig::EntityOf(1, 0), 0));
        rig.Exchange();
        CHECK((rig.client.host.destroyed == 1 && rig.Placed(serial, 0).IsNull()));
        CHECK((rig.HasConverged() && rig.server.replication.AwaitingReuse() == 0));
    }
}

TEST(NetLevel_EndingWithoutMemoryChangesNothing) {
    ReplicationTypes types;
    SystemAllocator system;
    bool failed = true;
    uint32 attempts = 0;
    while (failed) {
        ++attempts;
        REQUIRE(attempts < 20);
        rocks::test::NFailAllocator failing(system);
        const ScopedNetAllocatorOverride memory(failing);
        LevelRig rig(types, {.maxObjects = 16});
        ServerLevel& level = rig.Open(1);
        const uint32 serial = rig.Load(1);
        rig.Exchange();
        rig.server.replication.StopReplication(rig.IdOf(1, 0), rig.server.context);
        rig.Exchange();
        NetServerLevels& levels = rig.server.replication.Levels();
        failing.FailOnAttempt(attempts);
        auto told = levels.AddEndedLate(level.id, LevelRig::EntityOf(1, 0), 0);
        failed = !told;
        failing.DisableFailure();
        if (failed) {
            CHECK(told.Error() == ErrorCode::OutOfMemory);
            rig.Exchange();
            CHECK(!rig.Placed(serial, 0).IsNull());
            // 아직 떼어 낸 것이다. 다시 켤 수 있다.
            if (attempts % 2 == 0) {
                CHECK(!rig.AddLate(level, 0).IsNull());
                rig.Exchange();
                CHECK(rig.HasConverged());
                continue;
            }

            CHECK(levels.AddEndedLate(level.id, LevelRig::EntityOf(1, 0), 0));
        }

        rig.Exchange();
        CHECK((rig.Placed(serial, 0).IsNull() && rig.HasConverged()));
    }

    CHECK(attempts > 1);
}

// 마지막 값을 담지 못해도 레벨의 객체는 받는 쪽에 남는다. 같은 자리의 새 객체를 다시 이을 수 있다.
TEST(NetLevel_LostRootsAreDetachedWhenStopped) {
    ReplicationTypes types;
    for (const Moment moment : {Moment::Settled, Moment::RosterFlying, Moment::BeforeLoading}) {
        LevelRig rig(types, {.maxObjects = 16});
        ServerLevel& level = rig.Open(1);
        uint32 serial = moment == Moment::BeforeLoading ? 0 : rig.Load(1);
        if (moment == Moment::RosterFlying) {
            rig.Report();
            CHECK(rig.HearReport());
            rig.Speak();
        } else {
            rig.Exchange();
        }

        const NetObjectId id = rig.IdOf(1, 0);
        level.members[0] = LevelMember{};
        REQUIRE(rig.server.registry.Collect(rig.server.access));
        LogCounter logs(types.allocator);
        rig.server.replication.StopReplication(id, rig.server.context);
        CHECK((logs.errors == 1 && !rig.server.replication.IsRegistered(id)));
        if (moment == Moment::BeforeLoading) {
            serial = rig.Load(1);
        }

        rig.Exchange();
        const ObjectHandle placed = rig.Placed(serial, 0);
        CHECK((rig.client.host.detached == 1 && rig.client.host.destroyed == 0));
        CHECK((!placed.IsNull() && rig.client.host.IsDetached(placed)));

        level.members[0] = rig.MakeMember(0);
        CHECK(!rig.AddLate(level, 0).IsNull());
        rig.Exchange();
        CHECK((rig.HasConverged() && rig.client.host.IsBound(placed)));
        CHECK((logs.errors == 1 && rig.server.replication.AwaitingReuse() == 0));
    }
}

} // namespace rocks::net::test::net_level_ended_tests_file
