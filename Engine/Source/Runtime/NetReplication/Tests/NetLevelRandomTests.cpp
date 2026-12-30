#include "NetLevelTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 레벨의 수렴과 할당 실패다(Docs/Design/GameNetworking 6.60절): 두 쪽이 따로 올리고 내리는 동안
// 구성원이 끝나고, 복제를 켜고 끄고, 값이 바뀐다. 패킷은 늦거나 사라지고 메시지는 늦는다. 그 뒤에
// 충분히 주고받으면 둘 다 가진 객체가 같고 어느 쪽에도 남은 번호가 없다.
namespace rocks::net::test::net_level_random_tests_file {

using namespace reflection_fixture;

namespace {

constexpr uint32 KeyCount = 4;
constexpr uint32 LateCount = 3;
constexpr uint32 DynamicCount = 8;
constexpr uint32 MaxNumbers = 200;
constexpr usize MaxFlying = 24;
constexpr LevelOptions Members{.members = 5};
// 초기 집합을 이만큼의 단계마다 다시 찍는다.
constexpr uint32 SyncInterval = 11;

struct Flying {
    TestPacket packet;
    uint32 arrivesAt = 0;
    uint32 resolvesAt = 0;
    bool used = false;
    bool handled = false;
    bool lost = false;
    bool received = false;
};

struct Seen {
    uint32 bound = 0;
    uint32 detached = 0;
    uint32 destroyed = 0;
    uint32 lates = 0;
    uint32 dynamics = 0;
    uint32 inherited = 0;
    uint32 reloads = 0;
    uint32 shortages = 0;
    uint32 ended = 0;
    uint32 untouched = 0;
    uint32 synced = 0; // 초기 집합에 들었던 객체다
    double stale = 0.0;
};

class Simulation {
public:
    Simulation(ReplicationTypes& types, uint64 seed) noexcept
        : random_(seed), rig_(types,
                              {.maxObjects = seed % 2 == 0 ? 60u : MaxNumbers,
                               .recordGuards = seed % 3 == 0,
                               .checksumInterval = seed % 4 == 0 ? 2u : 0u},
                              {.recordGuards = seed % 3 == 0,
                               .checksum = seed % 4 == 0,
                               .maxObjects = seed % 2 == 0 ? 60u : MaxNumbers}) {
        for (uint32 at = 0; at < DynamicCount; ++at) {
            CHECK(rig_.plain.TryPushBack(NetObjectId{}));
        }
    }

    void Run(uint32 steps) noexcept {
        for (uint32 step = 0; step < steps; ++step) {
            for (uint32 change = random_.NextUInt32Below(4); change != 0; --change) {
                Mutate();
            }

            Step(true);
        }
    }

    bool Settle(Seen& seen) noexcept {
        for (uint32 step = 0; step < 120; ++step) {
            Step(false);
        }

        bool good = Holds(rig_.HasConverged(), "different values") &&
                    Holds(rig_.server.replication.ArePagesRight(rig_.connection), "pages") &&
                    Holds(rig_.server.replication.AwaitingReuse() == 0, "a slot was not freed") &&
                    Holds(rig_.server.stats.Total(StatReplOversize) == 0, "too large") &&
                    Holds(rig_.client.stats.Total(StatReplChecksumMismatch) == 0, "sums differ") &&
                    Holds(rig_.client.stats.Total(StatReplCreateReplaced) == 0, "replaced");
        uint32 loaded = 0;
        for (uint32 key = 0; key < KeyCount; ++key) {
            const bool open = rig_.FindOpen(key + 1) != nullptr;
            loaded += loads_[key] != 0 ? 1 : 0;
            const NetClientLevelState expected = loads_[key] == 0 ? NetClientLevelState::None
                                                 : open           ? NetClientLevelState::Bound
                                                                  : rig_.StateOf(loads_[key]);
            good = good && Holds(rig_.StateOf(loads_[key]) == expected, "a level is not bound") &&
                   Holds(loads_[key] == 0 || open || expected == NetClientLevelState::Waiting ||
                             expected == NetClientLevelState::Closed,
                         "a level the server does not have is bound");
        }

        good = good && Holds(rig_.client.replication.Levels().Count() == loaded, "levels remain") &&
               Holds(HoldsEnds(), "an object that ended is still there, or another is gone");
        seen.bound += rig_.client.host.bound;
        seen.detached += rig_.client.host.detached;
        seen.destroyed += rig_.client.host.destroyed;
        seen.stale += rig_.client.stats.Total(StatReplStaleBlockRecords);
        seen.lates += lates_;
        seen.dynamics += dynamics_;
        seen.inherited += inherited_;
        seen.reloads += reloads_;
        seen.shortages += shortages_;
        seen.ended += ended_;
        seen.untouched += rig_.server.replication.UntouchedCount();
        seen.synced += synced_;
        return good && Holds(IsSynced(), "an initial sync did not end");
    }

private:
    static bool Holds(bool condition, StringView otherwise) noexcept {
        if (!condition) {
            Log::Error(LogCategory{"NetTest"}, "Not converged: {Reason}", otherwise);
        }

        return condition;
    }

    // 언제 찍은 초기 집합이든 끝났고, 모두 확정한 지금은 새로 찍을 것도 없다.
    bool IsSynced() noexcept {
        NetServerReplication& server = rig_.server.replication;
        const bool ended = server.InitialSyncOf(rig_.connection).remaining == 0;
        server.BeginInitialSync(rig_.connection);
        return ended && server.InitialSyncOf(rig_.connection).objects == 0;
    }

    // 두 쪽이 다 올린 레벨에서, 파괴로 끝낸 것만 받는 쪽에 없다.
    bool HoldsEnds() noexcept {
        for (uint32 key = 0; key < KeyCount; ++key) {
            if (loads_[key] == 0 || rig_.FindOpen(key + 1) == nullptr) {
                continue;
            }

            for (uint32 member = 0; member < Members.members; ++member) {
                if (rig_.Placed(loads_[key], member).IsNull() != gone_[key][member]) {
                    return false;
                }
            }

            for (uint32 late = 0; late < LateCount; ++late) {
                const NetPlacedObject placed{.level = loads_[key],
                                             .entity = LevelRig::EntityOf(key + 1, 100 + late)};
                if (gone_[key][Members.members + late] &&
                    !rig_.client.host.FindPlaced(placed).IsNull()) {
                    return false;
                }
            }
        }

        return true;
    }

    // 끊은 뒤에 없어졌다. 아직 복제하거나 이미 알렸으면 거절된다.
    void End(uint32 key, ServerLevel& level, uint32 entity, uint32 member) noexcept {
        const Guid id = LevelRig::EntityOf(key + 1, entity);
        if (rig_.server.replication.Levels().AddEndedLate(level.id, id, member)) {
            ++ended_;
            gone_[key][member == NetLateMemberDesc::NotInRoster ? Members.members + entity - 100
                                                                : member] = true;
        }
    }

    void Load(uint32 key) noexcept {
        loads_[key] = rig_.Load(key + 1, Members);
        for (uint32 late = 0; late < LateCount; ++late) {
            // 이쪽에는 없는 객체도 있다.
            if (random_.NextUInt32Below(4) != 0) {
                (void)rig_.Place(key + 1, loads_[key], 100 + late);
            }
        }
    }

    void Mutate() noexcept {
        const uint32 key = random_.NextUInt32Below(KeyCount);
        const uint32 pick = random_.NextUInt32Below(28);
        if (pick >= 24) {
            ChangeDynamic(random_.NextUInt32Below(DynamicCount));
            return;
        }

        if (pick == 0) {
            if (loads_[key] != 0) {
                rig_.Unload(loads_[key]);
                loads_[key] = 0;
            } else {
                Load(key);
            }

            return;
        }

        ServerLevel* level = rig_.FindOpen(key + 1);
        if (level == nullptr) {
            // 앞에 뺀 레벨의 번호를 아직 쥐고 있으면 모자랄 수 있다.
            if (rig_.server.replication.AwaitingReuse() < 20) {
                LevelOptions options = Members;
                options.untouched = random_.NextUInt32Below(1u << Members.members);
                (void)rig_.TryOpen(key + 1, options);
                for (bool& gone : gone_[key]) {
                    gone = false;
                }
            }

            return;
        }

        if (pick == 1 && random_.NextUInt32Below(2) == 0) {
            rig_.Shut(key + 1);
            return;
        }

        const uint32 member = random_.NextUInt32Below(Members.members);
        const NetObjectId id = rig_.server.replication.Find(level->members[member].Root());
        if (pick < 4) {
            const uint32 how = random_.NextUInt32Below(4);
            if (how == 0) {
                rig_.server.replication.Unregister(id);
                gone_[key][member] = gone_[key][member] || !id.IsNull();
            } else if (how == 1) {
                End(key, *level, member, member);
            } else {
                rig_.server.replication.StopReplication(id, rig_.server.context);
            }

            return;
        }

        if (pick < 7) {
            // 끊은 것만 다시 켜진다. 파괴로 끝냈거나 아직 복제하면 거절된다.
            CountLate(rig_.AddLate(*level, member));
            return;
        }

        if (pick < 9) {
            ToggleLate(key, *level);
            return;
        }

        if (pick < 11 && !id.IsNull()) {
            CHECK(rig_.server.replication.SetOwner(id, pick == 9 ? rig_.connection : 0));
            return;
        }

        Change(level->members[member], static_cast<int32>(random_.NextUInt32Below(200)));
    }

    void ToggleLate(uint32 key, ServerLevel& level) noexcept {
        if (level.lates.Size() < LateCount) {
            const auto entity = static_cast<uint32>(100 + level.lates.Size());
            CountLate(rig_.AddLate(level, entity));
            return;
        }

        const uint32 late = random_.NextUInt32Below(LateCount);
        const LevelMember& object = level.lates[late];
        const NetObjectId id = rig_.server.replication.Find(object.Root());
        if (!id.IsNull()) {
            rig_.server.replication.StopReplication(id, rig_.server.context);
            return;
        }

        if (random_.NextUInt32Below(6) == 0) {
            End(key, level, 100 + late, NetLateMemberDesc::NotInRoster);
            return;
        }

        NetBasePart parts[1] = {
            {.object = object.writer.Handle(), .type = TypeIdOf<ReplicatedWriter>()}};
        NetObjectDesc desc{.root = object.Root()};
        if ((100 + late) % 3 == 1) {
            desc.subobjects = parts;
        }

        auto added = rig_.server.replication.Levels().AddLate(
            level.id, {.entity = LevelRig::EntityOf(level.key, 100 + late), .object = desc},
            rig_.server.context);
        CHECK(
            (added || added.Error() == ErrorCode::CapacityExceeded ||
             (added.Error() == ErrorCode::InvalidArgument && gone_[key][Members.members + late])));
        CountLate(added ? added.Value() : NetObjectId{});
    }

    void CountLate(NetObjectId id) noexcept {
        if (!id.IsNull()) {
            ++lates_;
            wasLate_[id.Index()] = true;
        }
    }

    // 레벨에 없는 객체를 만들고, 바꾸고, 끝낸다. 레벨의 객체가 쓰던 번호를 이어받기도 한다.
    void ChangeDynamic(uint32 at) noexcept {
        NetServerReplication& server = rig_.server.replication;
        NetObjectId& id = rig_.plain[at];
        if (id.IsNull()) {
            dynamic_[at] = rig_.server.Make<ReplicatedWriter>();
            auto added = server.Register({.root = dynamic_[at].Handle()}, rig_.server.context);
            CHECK((added || added.Error() == ErrorCode::CapacityExceeded));
            if (added) {
                id = added.Value();
                ++dynamics_;
                inherited_ += wasLate_[id.Index()] ? 1 : 0;
                wasLate_[id.Index()] = false;
            }

            return;
        }

        switch (random_.NextUInt32Below(4)) {
        case 0:
            server.Unregister(id);
            id = NetObjectId{};
            return;
        case 1:
            server.StopReplication(id, rig_.server.context);
            id = NetObjectId{};
            return;
        default:
            CHECK(rig_.server.Get(dynamic_[at])
                      .SetSpeed(static_cast<int32>(random_.NextUInt32Below(200))));
            return;
        }
    }

    void Change(const LevelMember& member, int32 value) noexcept {
        if (!member.references.Handle().IsNull()) {
            // 다른 레벨의 객체를 가리킨다.
            const ServerLevel* other = rig_.FindOpen(random_.NextUInt32Below(KeyCount) + 1);
            const ObjectHandle target =
                other != nullptr
                    ? other->members[static_cast<usize>(value) % Members.members].Root()
                    : ObjectHandle{};
            rig_.server.Get(member.references).target = WeakObjectRef<Object>(target);
            rig_.server.Mark(member.references.Handle(), "target");
            return;
        }

        if (!member.inventory.Handle().IsNull() && value % 2 == 0) {
            ReplicatedInventory& inventory = rig_.server.Get(member.inventory);
            if (inventory.order.Size() > 20) {
                inventory.order.Clear();
            }

            for (int32 count = value % 50 == 0 ? 500 : 1; count != 0; --count) {
                CHECK(inventory.order.TryPushBack(value));
            }

            return;
        }

        CHECK(rig_.server.Get(member.writer).SetSpeed(value));
    }

    void Step(bool rough) noexcept {
        ++now_;
        if (rough && random_.NextUInt32Below(8) == 0) {
            failing_.FailOnAttempt(1 + random_.NextUInt32Below(20));
        }

        NetServerReplication& server = rig_.server.replication;
        rig_.up.room.now = rough && random_.NextUInt32Below(3) == 0 ? 120 : 65'536;
        rig_.Report(true);
        if (!rough || random_.NextUInt32Below(3) != 0) {
            Hear();
        }

        if (!rough || random_.NextUInt32Below(4) != 0) {
            const auto passed = server.BeginPass(++rig_.server.tick, rig_.server.context);
            CHECK((passed || passed.Error() == ErrorCode::OutOfMemory));
        }

        rig_.down.room.now = rough && random_.NextUInt32Below(3) == 0
                                 ? random_.NextUInt32Below(4'000)
                                 : NetMaxReliableMessageBytes;
        server.Levels().SendMessages(rig_.connection, rig_.down, &rig_.server.stats);
        if (now_ % SyncInterval == 0) {
            server.BeginInitialSync(rig_.connection);
            synced_ += server.InitialSyncOf(rig_.connection).objects;
        }

        // Debug에서는 묻는 동안 레코드마다의 표시와 수가 맞는지도 본다.
        (void)server.InitialSyncOf(rig_.connection);
        (void)server.SendLargeRecords(rig_.connection, rig_.down, rig_.server.context);
        while (stamps_.Size() < rig_.down.Count()) {
            CHECK(stamps_.TryPushBack(nextNumber_++));
        }

        Send(rough);
        (void)rig_.client.replication.ApplyPending(rig_.client.context, 0);
        Receive();
        while (rig_.down.Count() != 0 && (!rough || random_.NextUInt32Below(3) == 0)) {
            // 먼저 보낸 패킷은 이제 늦은 것이다.
            lastReceived_ = stamps_[0] > lastReceived_ ? stamps_[0] : lastReceived_;
            if (!rig_.down.DeliverNext(rig_.server, rig_.client, rig_.connection)) {
                CHECK(rig_.down.error == ErrorCode::OutOfMemory);
                ++shortages_;
                break;
            }

            CHECK(stamps_.TryRemoveAt(0));
        }

        Resolve();
        failing_.DisableFailure();
        Reload();
    }

    void Hear() noexcept {
        while (rig_.up.Count() != 0) {
            const NetFrameOutcome outcome = rig_.server.replication.Levels().ReadReport(
                rig_.connection, rig_.up.Front(), &rig_.server.stats);
            CHECK(outcome != NetFrameOutcome::Rejected);
            if (outcome != NetFrameOutcome::Accepted) {
                ++shortages_;
                return;
            }

            rig_.up.Pop();
        }
    }

    void Reload() noexcept {
        for (uint32 serial = rig_.client.replication.Levels().TakeReload(); serial != 0;
             serial = rig_.client.replication.Levels().TakeReload()) {
            ++reloads_;
            for (uint32 key = 0; key < KeyCount; ++key) {
                if (loads_[key] == serial) {
                    rig_.Unload(serial);
                    Load(key);
                }
            }
        }
    }

    void Send(bool rough) noexcept {
        for (Flying& flying : flying_) {
            if (flying.used) {
                continue;
            }

            WritePacket(rig_.server, rig_.connection, flying.packet,
                        rough ? TestPacketBytes : NetMaxBodyBytes);
            if (flying.packet.bytes == 0) {
                return;
            }

            flying.used = true;
            flying.handled = false;
            flying.received = false;
            flying.packet.number = nextNumber_++;
            flying.lost = rough && random_.NextUInt32Below(4) == 0;
            flying.arrivesAt = now_ + (rough ? random_.NextUInt32Below(5) : 0);
            flying.resolvesAt = flying.arrivesAt + (rough ? random_.NextUInt32Below(5) : 0);
            if (!flying.packet.more) {
                return;
            }
        }
    }

    void Receive() noexcept {
        for (Flying& flying : flying_) {
            if (!flying.used || flying.handled || flying.arrivesAt > now_) {
                continue;
            }

            flying.handled = true;
            if (flying.lost || flying.packet.number < lastReceived_) {
                continue;
            }

            lastReceived_ = flying.packet.number;
            const ErrorCode error = ReadPacket(rig_.client, flying.packet.Body());
            CHECK((error == ErrorCode::None || error == ErrorCode::OutOfMemory));
            flying.received = error == ErrorCode::None;
            shortages_ += error == ErrorCode::None ? 0 : 1;
        }
    }

    // 번호 순으로 판정한다.
    void Resolve() noexcept {
        for (;;) {
            Flying* next = nullptr;
            for (Flying& flying : flying_) {
                if (flying.used && flying.handled && flying.resolvesAt <= now_ &&
                    (next == nullptr || flying.packet.number < next->packet.number)) {
                    next = &flying;
                }
            }

            if (next == nullptr) {
                return;
            }

            test::Resolve(rig_.server, rig_.connection, next->packet, next->received);
            next->used = false;
        }
    }

    SystemAllocator system_;
    rocks::test::NFailAllocator failing_{system_};
    ScopedNetAllocatorOverride memory_{failing_};
    RandomStream random_;
    LevelRig rig_;
    // rig_.plain과 나란하다.
    RootRef<ReplicatedWriter> dynamic_[DynamicCount];
    // 추가 객체가 쓴 번호다.
    bool wasLate_[MaxNumbers]{};
    uint32 loads_[KeyCount]{};
    // 구성원, 추가 객체 순이다.
    bool gone_[KeyCount][Members.members + LateCount]{};
    Flying flying_[MaxFlying];
    // down의 메시지와 나란하다.
    Array<uint64> stamps_{system_};
    uint64 nextNumber_ = 1;
    uint64 lastReceived_ = 0;
    uint32 now_ = 0;
    uint32 lates_ = 0;
    uint32 dynamics_ = 0;
    uint32 inherited_ = 0;
    uint32 reloads_ = 0;
    uint32 shortages_ = 0;
    uint32 ended_ = 0;
    uint32 synced_ = 0;
};

} // namespace

TEST(NetLevel_ConvergesAfterRandomLoadsAndLoss) {
    ReplicationTypes types;
    LogCounter logs(types.allocator);
    Seen seen;
    for (uint64 seed = 1; seed <= 60; ++seed) {
        auto simulation = UniquePtr<Simulation>::TryMake(types.allocator, types, seed);
        REQUIRE(simulation);
        for (uint32 round = 0; round < 3; ++round) {
            simulation.Value()->Run(150);
            if (!simulation.Value()->Settle(seen)) {
                CHECK(false);
                Log::Error(LogCategory{"NetTest"}, "Seed {Seed} round {Round} did not converge",
                           seed, round);
                return;
            }
        }
    }

    CHECK(logs.errors == 0);
    CHECK((seen.bound > 2'000 && seen.detached > 200 && seen.destroyed > 50));
    CHECK((seen.lates > 300 && seen.reloads > 30 && seen.shortages > 100));
    CHECK((seen.ended > 50 && seen.untouched > 50 && seen.synced > 500));
    CHECK((seen.dynamics > 300 && seen.inherited > 30 && seen.stale > 100.0));
}

// 한 시나리오의 모든 할당을 하나씩 실패시킨다. 다시 하면 같은 끝에 닿는다.
TEST(NetLevel_EveryAllocationMayFail) {
    ReplicationTypes types;
    LogCounter logs(types.allocator);
    SystemAllocator system;
    bool failed = true;
    uint32 attempts = 0;
    while (failed) {
        ++attempts;
        REQUIRE(attempts < 5'000);
        rocks::test::NFailAllocator failing(system);
        const ScopedNetAllocatorOverride memory(failing);
        LevelRig rig(types, {.maxObjects = 64});
        failing.FailOnAttempt(attempts);
        const auto exchange = [&]() noexcept {
            for (uint32 round = 0; round < 8; ++round) {
                rig.Report();
                while (rig.up.Count() != 0 && rig.server.replication.Levels().ReadReport(
                                                  rig.connection, rig.up.Front(),
                                                  &rig.server.stats) == NetFrameOutcome::Accepted) {
                    rig.up.Pop();
                }

                (void)rig.server.replication.BeginPass(++rig.server.tick, rig.server.context);
                rig.server.replication.Levels().SendMessages(rig.connection, rig.down,
                                                             &rig.server.stats);
                (void)rig.server.replication.SendLargeRecords(rig.connection, rig.down,
                                                              rig.server.context);
                while (rig.down.DeliverNext(rig.server, rig.client, rig.connection)) {
                }

                CHECK((rig.down.Count() == 0 || rig.down.error == ErrorCode::OutOfMemory));
                TestPacket packet;
                do {
                    WritePacket(rig.server, rig.connection, packet);
                    const ErrorCode error =
                        packet.bytes != 0 ? ReadPacket(rig.client, packet.Body()) : ErrorCode::None;
                    CHECK((error == ErrorCode::None || error == ErrorCode::OutOfMemory));
                    Resolve(rig.server, rig.connection, packet, error == ErrorCode::None);
                } while (packet.bytes != 0 && packet.more);
                (void)rig.client.replication.ApplyPending(rig.client.context, 0);
            }
        };
        const auto open = [&]() noexcept {
            ServerLevel* level = rig.TryOpen(1);
            level = level != nullptr ? level : rig.TryOpen(1);
            CHECK(level != nullptr);
            return level;
        };
        const auto load = [&]() noexcept {
            uint32 serial = rig.TryLoad(1);
            serial = serial != 0 ? serial : rig.TryLoad(1);
            (void)rig.Place(1, serial, 100);
            return serial;
        };
        ServerLevel* level = open();
        uint32 serial = load();
        exchange();
        CHECK((rig.HasConverged() && rig.StateOf(serial) == NetClientLevelState::Bound));

        // 끊었다 다시 켜고, 명단에 없는 것도 켠다.
        rig.server.replication.StopReplication(rig.IdOf(1, 0), rig.server.context);
        exchange();
        for (const uint32 entity : {0u, 100u}) {
            if (rig.AddLate(*level, entity).IsNull()) {
                CHECK(!rig.AddLate(*level, entity).IsNull());
            }
        }

        exchange();
        CHECK(rig.HasConverged());
        CHECK(rig.client.host.IsBound(rig.Placed(serial, 0)));

        // 두 쪽이 내렸다 다시 올린다.
        rig.Shut(1);
        exchange();
        CHECK(rig.StateOf(serial) == NetClientLevelState::Closed);
        level = open();
        exchange();
        CHECK(rig.client.replication.Levels().TakeReload() == serial);
        rig.Unload(serial);
        serial = load();
        exchange();
        CHECK((rig.HasConverged() && rig.StateOf(serial) == NetClientLevelState::Bound));
        rig.Unload(serial);
        rig.Shut(1);
        exchange();
        CHECK(rig.server.replication.AwaitingReuse() == 0);
        CHECK(rig.client.replication.Levels().Count() == 0);
        failed = failing.Attempts() >= attempts;
    }

    CHECK((attempts > 50 && logs.errors == 0));
}

} // namespace rocks::net::test::net_level_random_tests_file
