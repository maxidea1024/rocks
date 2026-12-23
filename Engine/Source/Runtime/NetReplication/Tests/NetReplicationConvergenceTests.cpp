#include "NetReplicationTestSupport.h"

#include <Core/Diagnostics/Log.h>

// 수렴 불변식이다(Docs/Design/GameNetworking 11.4절): 임의의 변경과 임의의 망 조건 뒤에 변경을
// 멈추고 충분히 주고받으면, 받는 쪽의 상태가 권한 쪽의 그 연결 몫과 같다.
namespace rocks::net::test {
namespace net_replication_convergence_tests_file {

using namespace reflection_fixture;

constexpr usize MaxObjects = 24;
constexpr usize MaxFlying = 48;
constexpr uint32 ConnectionCount = 2;

struct Entry {
    RootRef<ReplicatedModel> model;
    RootRef<ReplicatedInventory> inventory;
    RootRef<ReplicatedWriter> part;
    NetObjectId id{};
    bool ownerOnly = false;
};

struct Flying {
    TestPacket packet;
    uint32 arrivesAt = 0;
    uint32 resolvesAt = 0;
    bool used = false;
    bool lost = false;
    bool ackLost = false;
    bool handled = false;
    bool received = false;
};

struct Link {
    explicit Link(ReplicationTypes& types, bool guards) noexcept
        : client(types, {.recordGuards = guards}) {
    }

    ClientSide client;
    uint32 connection = 0;
    uint64 nextNumber = 1;
    uint64 lastReceived = 0;
    Flying flying[MaxFlying];
};

class Simulation {
public:
    Simulation(ReplicationTypes& types, uint64 seed) noexcept
        : types_(types), random_(seed), guards_(seed % 2 == 0),
          server_(types, {.maxObjects = 40, .recordGuards = guards_}) {
        for (UniquePtr<Link>& link : links_) {
            auto made = UniquePtr<Link>::TryMake(types.allocator, types, guards_);
            REQUIRE(made);
            link = Move(made.Value());
            auto connection = server_.replication.AddConnection();
            REQUIRE(connection);
            link->connection = connection.Value();
        }
    }

    void Run(uint32 steps) noexcept {
        for (uint32 step = 0; step < steps; ++step) {
            for (uint32 change = random_.NextUInt32Below(6); change != 0; --change) {
                Mutate();
            }

            Step(true);
        }
    }

    // 변경을 멈추고 망을 고친 뒤 진행한다.
    bool Settle() noexcept {
        for (uint32 step = 0; step < 400; ++step) {
            Step(false);
        }

        NetObjectId ids[MaxObjects];
        bool ownerOnly[MaxObjects];
        usize count = 0;
        for (const Entry& entry : entries_) {
            if (!entry.id.IsNull()) {
                ownerOnly[count] = entry.ownerOnly;
                ids[count++] = entry.id;
            }
        }

        bool settled =
            server_.replication.AwaitingReuse() == 0 && server_.stats.Total(StatReplOversize) == 0;
        for (UniquePtr<Link>& link : links_) {
            settled = settled && server_.replication.IsSettled(link->connection) &&
                      HasConverged(server_, link->client, link->connection,
                                   Span<const NetObjectId>(ids, count),
                                   Span<const bool>(ownerOnly, count)) &&
                      link->client.stats.Total(StatReplCreateReplaced) == 0;
        }

        return settled;
    }

private:
    uint32 AnyConnection() noexcept {
        const uint32 pick = random_.NextUInt32Below(ConnectionCount + 1);
        return pick == ConnectionCount ? 0 : links_[pick]->connection;
    }

    void Spawn(Entry& entry) noexcept {
        NetObjectDesc desc;
        desc.owner = AnyConnection();
        desc.required = random_.NextUInt32Below(4) == 0;
        desc.filter =
            random_.NextUInt32Below(3) == 0 ? NetObjectFilter::OwnerOnly : NetObjectFilter::Always;
        entry.ownerOnly = desc.filter == NetObjectFilter::OwnerOnly;
        ObjectHandle subobjects[1];
        if (random_.NextUInt32Below(2) == 0) {
            entry.model = server_.Make<ReplicatedModel>();
            desc.root = entry.model.Handle();
        } else {
            entry.inventory = server_.Make<ReplicatedInventory>();
            entry.part = server_.Make<ReplicatedWriter>();
            desc.root = entry.inventory.Handle();
            subobjects[0] = entry.part.Handle();
            desc.subobjects = subobjects;
        }

        auto id = server_.replication.Register(desc, server_.context);
        if (id) {
            entry.id = id.Value();
        } else {
            CHECK(id.Error() == ErrorCode::CapacityExceeded); // 파괴를 기다리는 자리가 많다
            Drop(entry);
        }
    }

    void Drop(Entry& entry) noexcept {
        server_.replication.Unregister(entry.id);
        entry.id = NetObjectId{};
        entry.model.Reset();
        entry.inventory.Reset();
        entry.part.Reset();
        CHECK(server_.registry.Collect(server_.access));
    }

    void Mutate() noexcept {
        Entry& entry = entries_[random_.NextUInt32Below(MaxObjects)];
        if (entry.id.IsNull()) {
            Spawn(entry);
            return;
        }

        const uint32 pick = random_.NextUInt32Below(12);
        const auto value = static_cast<int32>(random_.NextUInt32Below(200));
        if (pick == 0) {
            Drop(entry);
        } else if (pick == 1) {
            CHECK(server_.replication.SetOwner(entry.id, AnyConnection()));
        } else if (!entry.model.Handle().IsNull()) {
            ChangeModel(entry, pick, value);
        } else {
            ChangeInventory(entry, pick, value);
        }
    }

    void ChangeModel(Entry& entry, uint32 pick, int32 value) noexcept {
        ReplicatedModel& model = server_.Get(entry.model);
        switch (pick % 5) {
        case 0:
            model.health = value;
            server_.Mark(entry.model.Handle(), "health");
            break;
        case 1:
            model.ammo = static_cast<uint16>(value);
            server_.Mark(entry.model.Handle(), "ammo");
            break;
        case 2:
            model.aim = Vec3(static_cast<float>(value) - 99.5f, 3.0f, 1.0f)
                            .NormalizedOr(Vec3(1.0f, 0.0f, 0.0f));
            server_.Mark(entry.model.Handle(), "aim");
            break;
        case 3:
            if (model.scores.Size() == 8) {
                model.scores.Clear();
            }

            CHECK(model.scores.TryPushBack(value % 11));
            server_.Mark(entry.model.Handle(), "scores");
            break;
        default:
            model.splitHit.damage = value;
            server_.Mark(entry.model.Handle(), "splitHit");
            break;
        }
    }

    void ChangeInventory(Entry& entry, uint32 pick, int32 value) noexcept {
        ReplicatedInventory& inventory = server_.Get(entry.inventory);
        switch (pick % 6) {
        case 0:
            if (inventory.order.Size() < 20) {
                const usize at = static_cast<usize>(value) % (inventory.order.Size() + 1);
                CHECK(inventory.order.TryInsert(value, at));
            }

            break;
        case 1:
            if (!inventory.order.IsEmpty()) {
                CHECK(inventory.order.TryRemoveAt(static_cast<usize>(value) %
                                                  inventory.order.Size()));
            }

            break;
        case 2:
            if (inventory.tags.Contains(value % 16)) {
                CHECK(inventory.tags.Erase(value % 16));
            } else {
                CHECK(inventory.tags.Add(value % 16));
            }

            break;
        case 3:
            CHECK(server_.Get(entry.part).SetSpeed(value));
            break;
        case 4:
            if (inventory.hits.Size() < 6) {
                CHECK(inventory.hits.TryPushBack(ReplicatedHit(types_.allocator)));
            } else {
                CHECK(inventory.hits.TryRemoveAt(static_cast<usize>(value) % 6));
            }

            break;
        default:
            inventory.coins = value;
            server_.Mark(entry.inventory.Handle(), "coins");
            break;
        }
    }

    void Step(bool rough) noexcept {
        ++now_;
        // 패스 없이 지나는 때도 있다.
        if (!rough || random_.NextUInt32Below(4) != 0) {
            server_.Pass();
        }

        for (UniquePtr<Link>& link : links_) {
            Send(*link, rough);
            Receive(*link);
            ResolveDue(*link);
        }
    }

    void Send(Link& link, bool rough) noexcept {
        for (uint32 count = 0; count < 3; ++count) {
            Flying* free = nullptr;
            for (Flying& flying : link.flying) {
                free = flying.used ? free : &flying;
            }

            if (free == nullptr) {
                return;
            }

            WritePacket(server_, link.connection, free->packet, rough ? 260 : 600);
            if (free->packet.bytes == 0) {
                return;
            }

            const bool more = free->packet.more;
            free->used = true;
            free->handled = false;
            free->received = false;
            free->packet.number = link.nextNumber++;
            free->lost = rough && random_.NextUInt32Below(4) == 0;
            free->ackLost = rough && random_.NextUInt32Below(8) == 0;
            free->arrivesAt = now_ + (rough ? random_.NextUInt32Below(6) : 0);
            free->resolvesAt = free->arrivesAt + (rough ? random_.NextUInt32Below(6) : 0);
            if (!more) {
                return;
            }
        }
    }

    // 도착한 것을 순서가 바뀐 채로 준다. 번호가 뒤로 간 패킷은 연결이 버린다.
    void Receive(Link& link) noexcept {
        for (Flying& flying : link.flying) {
            if (!flying.used || flying.handled || flying.arrivesAt > now_) {
                continue;
            }

            flying.handled = true;
            if (flying.lost || flying.packet.number < link.lastReceived) {
                continue;
            }

            link.lastReceived = flying.packet.number;
            flying.received = true;
            CHECK(ReadPacket(link.client, flying.packet.Body()) == ErrorCode::None);
        }
    }

    void ResolveDue(Link& link) noexcept {
        for (;;) {
            Flying* next = nullptr;
            for (Flying& flying : link.flying) {
                if (flying.used && flying.handled && flying.resolvesAt <= now_ &&
                    (next == nullptr || flying.packet.number < next->packet.number)) {
                    next = &flying;
                }
            }

            if (next == nullptr) {
                return;
            }

            Resolve(server_, link.connection, next->packet, next->received && !next->ackLost);
            next->used = false;
        }
    }

    ReplicationTypes& types_;
    RandomStream random_;
    bool guards_;
    ServerSide server_;
    UniquePtr<Link> links_[ConnectionCount];
    Entry entries_[MaxObjects];
    uint32 now_ = 0;
};

TEST(NetReplication_ConvergesAfterRandomChangesAndLoss) {
    ReplicationTypes types;
    for (uint64 seed = 1; seed <= 60; ++seed) {
        auto simulation = UniquePtr<Simulation>::TryMake(types.allocator, types, seed);
        REQUIRE(simulation);
        for (uint32 round = 0; round < 3; ++round) {
            simulation.Value()->Run(120);
            if (!simulation.Value()->Settle()) {
                CHECK(false);
                Log::Error(LogCategory{"NetTest"}, "Seed {Seed} round {Round} did not converge",
                           seed, round);
                return;
            }
        }
    }
}

} // namespace net_replication_convergence_tests_file
} // namespace rocks::net::test
