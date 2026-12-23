#include "NetReplicationTestSupport.h"

#include <Core/Diagnostics/Log.h>

// 수렴 불변식이다(Docs/Design/GameNetworking 11.4절): 임의의 변경과 임의의 망 조건 뒤에 변경을
// 멈추고 충분히 주고받으면, 받는 쪽의 상태가 권한 쪽의 그 연결 몫과 같다. 값뿐 아니라 소유, 조종,
// 그룹, 필드 문, subobject의 구성, 멈춤, 복제 끝내기, 서로 가리키는 참조와 이름도 함께 바꾼다.
namespace rocks::net::test {
namespace net_replication_convergence_tests_file {

using namespace reflection_fixture;

constexpr usize MaxObjects = 24;
constexpr usize MaxFlying = 48;
constexpr uint32 ConnectionCount = 2;
constexpr usize GroupCount = 3;
constexpr usize MaxExtras = 3;
constexpr usize NameCount = 40;
constexpr int32 NamedKeys = 12;

struct Entry {
    RootRef<ReplicatedModel> model;
    RootRef<ReplicatedInventory> inventory;
    RootRef<ReplicatedReferences> references;
    RootRef<ReplicatedLinks> links;
    RootRef<ReplicatedWriter> part;
    // 실행 중에 더한 것이다.
    RootRef<ReplicatedWriter> extras[MaxExtras];
    NetObjectId id{};
    TestScope scope{};
    bool partRemoved = false;

    ObjectHandle Root() const noexcept {
        return !model.Handle().IsNull()       ? model.Handle()
               : !inventory.Handle().IsNull() ? inventory.Handle()
               : !links.Handle().IsNull()     ? links.Handle()
                                              : references.Handle();
    }
};

struct FlyingMessage {
    uint32 arrivesAt = 0;
    uint64 number = 0; // 마지막 조각이 실린 패킷이다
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
    explicit Link(ReplicationTypes& types, bool guards, bool checksum) noexcept
        : client(types, {.recordGuards = guards, .checksum = checksum}), messages(types.allocator),
          flyingMessages(types.allocator) {
    }

    ClientSide client;
    uint32 connection = 0;
    uint64 nextNumber = 1;
    uint64 lastReceived = 0;
    Flying flying[MaxFlying];
    TestMessages messages;
    // messages와 나란하다.
    Array<FlyingMessage> flyingMessages;
};

class Simulation {
public:
    Simulation(ReplicationTypes& types, uint64 seed) noexcept
        : types_(types), random_(seed), guards_(seed % 2 == 0), checksum_(seed % 3 == 0),
          server_(types, {.maxObjects = 40,
                          .recordGuards = guards_,
                          .checksumInterval = checksum_ ? 2u : 0u,
                          .maxTokens = seed % 5 == 0 ? 10u : 65'535u}) {
        constexpr StringView Names[GroupCount] = {"Red", "Blue", "Watchers"};
        for (usize index = 0; index < GroupCount; ++index) {
            auto added = server_.replication.AddGroup(Names[index]);
            REQUIRE(added);
            groups_[index] = added.Value();
        }

        for (usize index = 0; index < NameCount; ++index) {
            char text[] = "Some name 00";
            text[sizeof(text) - 3] = static_cast<char>('A' + index / 10);
            text[sizeof(text) - 2] = static_cast<char>('A' + index % 10);
            auto name = types.names.TryIntern(text);
            REQUIRE(name);
            names_[index] = name.Value();
        }

        for (UniquePtr<Link>& link : links_) {
            auto made = UniquePtr<Link>::TryMake(types.allocator, types, guards_, checksum_);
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
        TestScope scopes[MaxObjects];
        usize count = 0;
        for (const Entry& entry : entries_) {
            if (!entry.id.IsNull()) {
                scopes[count] = entry.scope;
                ids[count++] = entry.id;
            }
        }

        bool settled =
            server_.replication.AwaitingReuse() == 0 && server_.stats.Total(StatReplOversize) == 0;
        for (UniquePtr<Link>& link : links_) {
            settled = settled && server_.replication.IsSettled(link->connection) &&
                      HasConverged(server_, link->client, link->connection,
                                   Span<const NetObjectId>(ids, count),
                                   Span<const TestScope>(scopes, count)) &&
                      HaveReferencesConverged(*link) &&
                      link->client.stats.Total(StatReplCreateReplaced) == 0 &&
                      link->client.stats.Total(StatReplChecksumMismatch) == 0;
            seen_.large += server_.stats.Total(StatReplLargeRecords);
            seen_.detached += link->client.host.detached;
            seen_.roles += link->client.host.roleChanges;
            seen_.subobjects += link->client.host.subobjectsMade;
        }

        return settled;
    }

    // 가리키는 객체가 이쪽에 있으면 그것이고, 없으면 null이다.
    bool HaveReferencesConverged(Link& link) noexcept {
        ClientSide& client = link.client;
        const auto same = [&](const WeakObjectRef<Object>& mine,
                              const WeakObjectRef<Object>& theirs) noexcept {
            const ObjectHandle expected =
                client.replication.Find(server_.replication.FindReference(mine.Handle()));
            ++(expected.IsNull() ? seen_.missing : seen_.resolved);
            return theirs.Handle() == expected;
        };
        bool converged = true;
        for (const Entry& entry : entries_) {
            converged = converged && HaveLinksConverged(link, entry);
        }

        for (const Entry& entry : entries_) {
            const ReplicatedReferences* copy = client.Get<ReplicatedReferences>(entry.id);
            // 멈춘 객체는 옛 값으로 남아 있다.
            if (entry.references.Handle().IsNull() || copy == nullptr ||
                server_.replication.RecordState(link.connection, entry.id) !=
                    NetRecordState::Present) {
                continue;
            }

            const ReplicatedReferences& root = server_.Get(entry.references);
            converged = converged && same(root.target, copy->target) &&
                        root.members.Size() == copy->members.Size() &&
                        root.named.Count() == copy->named.Count();
            for (usize index = 0; converged && index < root.members.Size(); ++index) {
                converged = same(root.members[index], copy->members[index]);
            }

            for (int32 key = 0; converged && key < NamedKeys; ++key) {
                const auto* mine = root.named.Find(key);
                const auto* theirs = copy->named.Find(key);
                converged = (mine == nullptr) == (theirs == nullptr) &&
                            (mine == nullptr || same(*mine, *theirs));
            }
        }

        return converged;
    }

    // 강한 참조도 같다.
    bool HaveLinksConverged(Link& link, const Entry& entry) noexcept {
        const ReplicatedLinks* copy = link.client.Get<ReplicatedLinks>(entry.id);
        if (entry.links.Handle().IsNull() || copy == nullptr ||
            server_.replication.RecordState(link.connection, entry.id) != NetRecordState::Present) {
            return true;
        }

        const auto same = [&](ObjectHandle mine, ObjectHandle theirs) noexcept {
            const ObjectHandle expected =
                link.client.replication.Find(server_.replication.FindReference(mine));
            ++(expected.IsNull() ? seen_.strongMissing : seen_.strongResolved);
            return theirs == expected;
        };
        const ReplicatedLinks& root = server_.Get(entry.links);
        const bool open = entry.scope.closed != StringView("members");
        bool converged = same(root.target.Handle(), copy->target.Handle()) &&
                         same(root.pair[1].Handle(), copy->pair[1].Handle()) &&
                         same(root.spare.item.Handle(), copy->spare.item.Handle()) &&
                         (!open || root.members.Size() == copy->members.Size()) &&
                         root.named.Count() == copy->named.Count() &&
                         root.slots.Size() == copy->slots.Size();
        for (usize index = 0; open && converged && index < root.members.Size(); ++index) {
            converged = same(root.members[index], copy->members[index]);
        }

        for (const auto& item : root.named.View()) {
            const ObjectHandle* theirs = copy->named.Find(item.key);
            converged = converged && theirs != nullptr && same(item.value, *theirs);
        }

        for (usize index = 0; converged && index < root.slots.Size(); ++index) {
            converged = same(root.slots[index].item.Handle(), copy->slots[index].item.Handle()) &&
                        root.slots[index].count == copy->slots[index].count;
        }

        return converged;
    }

    struct Seen {
        uint32 strongResolved = 0;
        uint32 strongMissing = 0;
        uint32 resolved = 0;
        uint32 missing = 0;
        double large = 0.0;
        uint32 detached = 0;
        uint32 roles = 0;
        uint32 subobjects = 0;
    };

    // 넣으려던 일이 실제로 있었는지 본다.
    const Seen& Observed() const noexcept {
        return seen_;
    }

private:
    NetGroupId AnyGroup() noexcept {
        const uint32 pick = random_.NextUInt32Below(GroupCount * 2);
        return pick < GroupCount ? groups_[pick] : NetGroupId{};
    }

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
        desc.keepWhenOutOfScope = random_.NextUInt32Below(3) == 0;
        desc.controller = AnyConnection();
        desc.group = AnyGroup();
        entry.scope = TestScope{.ownerOnly = desc.filter == NetObjectFilter::OwnerOnly,
                                .keep = desc.keepWhenOutOfScope,
                                .group = desc.group};
        entry.partRemoved = false;
        ObjectHandle subobjects[1];
        const uint32 kind = random_.NextUInt32Below(4);
        if (kind == 0) {
            entry.references = server_.Make<ReplicatedReferences>();
            desc.root = entry.references.Handle();
        } else if (kind == 1) {
            entry.model = server_.Make<ReplicatedModel>();
            desc.root = entry.model.Handle();
        } else if (kind == 2) {
            entry.links = server_.Make<ReplicatedLinks>();
            desc.root = entry.links.Handle();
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
        if (random_.NextUInt32Below(3) == 0) {
            server_.replication.StopReplication(entry.id, server_.context);
        } else {
            server_.replication.Unregister(entry.id);
        }

        entry.id = NetObjectId{};
        entry.model.Reset();
        entry.inventory.Reset();
        entry.references.Reset();
        entry.links.Reset();
        entry.part.Reset();
        for (RootRef<ReplicatedWriter>& extra : entry.extras) {
            extra.Reset();
        }

        CHECK(server_.registry.Collect(server_.access));
    }

    void Mutate() noexcept {
        if (random_.NextUInt32Below(12) == 0) {
            CHECK(server_.replication.SetGroupMember(
                groups_[random_.NextUInt32Below(GroupCount)],
                links_[random_.NextUInt32Below(ConnectionCount)]->connection,
                random_.NextUInt32Below(2) == 0));
            return;
        }

        Entry& entry = entries_[random_.NextUInt32Below(MaxObjects)];
        if (entry.id.IsNull()) {
            Spawn(entry);
            return;
        }

        const uint32 pick = random_.NextUInt32Below(18);
        const auto value = static_cast<int32>(random_.NextUInt32Below(200));
        switch (pick) {
        case 0:
            Drop(entry);
            return;
        case 1:
            CHECK(server_.replication.SetOwner(entry.id, AnyConnection()));
            return;
        case 2:
            CHECK(server_.replication.SetController(entry.id, AnyConnection()));
            return;
        case 3:
            entry.scope.group = AnyGroup();
            CHECK(server_.replication.SetObjectGroup(entry.id, entry.scope.group));
            return;
        case 4:
            ToggleField(entry);
            return;
        case 5:
            ChangeParts(entry, value);
            return;
        case 6:
            server_.replication.Resend(AnyConnection(), entry.id);
            return;
        default:
            break;
        }

        if (!entry.model.Handle().IsNull()) {
            ChangeModel(entry, pick, value);
        } else if (!entry.references.Handle().IsNull()) {
            ChangeReferences(entry, pick, value);
        } else if (!entry.links.Handle().IsNull()) {
            ChangeLinks(entry, pick, value);
        } else {
            ChangeInventory(entry, pick, value);
        }
    }

    void ToggleField(Entry& entry) noexcept {
        const ObjectHandle root = entry.Root();
        const bool closed = !entry.scope.closed.IsEmpty();
        const StringView field = closed                                ? entry.scope.closed
                                 : !entry.model.Handle().IsNull()      ? StringView("health")
                                 : !entry.references.Handle().IsNull() ? StringView("history")
                                 : !entry.links.Handle().IsNull()      ? StringView("members")
                                 : ++toggles_ % 2 == 0                 ? StringView("order")
                                                                       : StringView("tags");
        CHECK(server_.replication.SetFieldReplicated(root, server_.FieldId(root, field), closed));
        entry.scope.closed = closed ? StringView() : field;
    }

    void ChangeParts(Entry& entry, int32 value) noexcept {
        if (value % 8 == 0 && !entry.inventory.Handle().IsNull() && !entry.partRemoved) {
            CHECK(server_.replication.RemoveSubobject(entry.part.Handle()));
            entry.partRemoved = true;
            entry.part.Reset();
            return;
        }

        RootRef<ReplicatedWriter>& extra = entry.extras[static_cast<usize>(value) % MaxExtras];
        if (!extra.Handle().IsNull()) {
            CHECK(server_.replication.RemoveSubobject(extra.Handle()));
            extra.Reset();
            return;
        }

        extra = server_.Make<ReplicatedWriter>();
        CHECK(server_.Get(extra).SetSpeed(value));
        CHECK(server_.replication.AddSubobject(entry.id, extra.Handle(), server_.context));
    }

    void ChangeExtra(Entry& entry, int32 value) noexcept {
        for (RootRef<ReplicatedWriter>& extra : entry.extras) {
            if (!extra.Handle().IsNull()) {
                CHECK(server_.Get(extra).SetGold(value));
            }
        }
    }

    Name AnyName() noexcept {
        const uint32 pick = random_.NextUInt32Below(NameCount + 1);
        return pick == NameCount ? Name{} : names_[pick];
    }

    // 루트, 부분, 등록하지 않은 자리의 null 가운데 하나다.
    WeakObjectRef<Object> AnyObject() noexcept {
        const Entry& entry = entries_[random_.NextUInt32Below(MaxObjects)];
        const uint32 pick = random_.NextUInt32Below(4 + MaxExtras);
        return WeakObjectRef<Object>(pick < MaxExtras    ? entry.extras[pick].Handle()
                                     : pick == MaxExtras ? entry.part.Handle()
                                                         : entry.Root());
    }

    void ChangeReferences(Entry& entry, uint32 pick, int32 value) noexcept {
        ReplicatedReferences& root = server_.Get(entry.references);
        const auto mark = [&](StringView field) noexcept {
            server_.Mark(entry.references.Handle(), field);
        };
        switch (pick % 7) {
        case 0:
            if (root.members.Size() == 8) {
                CHECK(root.members.TryRemoveAt(static_cast<usize>(value) % 8));
            } else {
                CHECK(root.members.TryPushBack(AnyObject()));
            }

            mark("members");
            break;
        case 1:
            if (value % 3 == 0) {
                (void)root.named.Erase(value % NamedKeys);
            } else {
                CHECK(root.named.InsertOrAssign(value % NamedKeys, AnyObject()));
            }

            break;
        case 2:
            root.title = AnyName();
            mark("title");
            break;
        case 3:
            if (const Name name = AnyName(); root.tags.Contains(name)) {
                CHECK(root.tags.Erase(name));
            } else {
                CHECK(root.tags.Add(name));
            }

            mark("tags");
            break;
        case 4:
            if (root.history.Size() > 60) {
                root.history.Clear();
            } else {
                for (int32 count = value % 40 == 0 ? 120 : 1; count != 0; --count) {
                    CHECK(root.history.TryPushBack(AnyName()));
                }
            }

            break;
        case 5:
            root.icon.asset = AssetId{Guid{7, static_cast<uint64>(value % 4)}};
            root.kind = value % 5 == 0 ? ClassRef<ReplicatedModel>()
                                       : ClassRef<ReplicatedModel>(TypeIdOf<ReplicatedModel>());
            mark("icon");
            mark("kind");
            break;
        default:
            root.target = AnyObject();
            mark("target");
            break;
        }
    }

    // 강한 참조가 받는 타입은 부분뿐이다. 떼어 낸 뒤에도 이쪽 필드가 붙들고 있을 수 있다.
    ObjectHandle AnyWriter() noexcept {
        ObjectHandle found;
        for (uint32 tries = 0; tries < 8 && found.IsNull(); ++tries) {
            const Entry& entry = entries_[random_.NextUInt32Below(MaxObjects)];
            const uint32 pick = random_.NextUInt32Below(1 + MaxExtras);
            found = pick < MaxExtras ? entry.extras[pick].Handle() : entry.part.Handle();
        }

        return found;
    }

    void ChangeLinks(Entry& entry, uint32 pick, int32 value) noexcept {
        ObjectRegistry& registry = server_.registry;
        const ObjectAccessContext& access = server_.access;
        const ObjectHandle owner = entry.links.Handle();
        auto held = registry.Resolve<ReplicatedLinks>(access, owner);
        REQUIRE(held);
        ReplicatedLinks& root = server_.Get(entry.links);
        switch (pick % 6) {
        case 0:
            CHECK(root.members.Size() == 8
                      ? registry.RemoveReferenceAt(access, owner, root.members,
                                                   static_cast<usize>(value) % 8)
                      : registry.AddReference(access, owner, root.members, AnyWriter()));
            break;
        case 1:
            if (value % 3 == 0) {
                (void)registry.EraseMapReference(access, owner, root.named, value % NamedKeys);
            } else {
                CHECK(registry.SetMapReference(access, owner, root.named, value % NamedKeys,
                                               AnyWriter()));
            }

            break;
        case 2:
            if (root.slots.Size() == 5) {
                CHECK(registry.RemoveElementAt(access, owner, root.slots,
                                               static_cast<usize>(value) % 5));
            } else {
                CHECK(registry.AddElement(access, owner, root.slots));
                root.slots[root.slots.Size() - 1].count = value;
                server_.Mark(owner, "slots");
            }

            break;
        case 3:
            if (!root.slots.IsEmpty()) {
                const usize at = static_cast<usize>(value) % root.slots.Size();
                CHECK(registry.SetElementReference(access, owner, root.slots, at,
                                                   root.slots[at].item, AnyWriter()));
            }

            break;
        case 4:
            CHECK(registry.SetReference(
                access, owner, value % 2 == 0 ? root.pair[1] : root.spare.item, AnyWriter()));
            break;
        default:
            CHECK(registry.SetReference(access, owner, root.target, AnyWriter()));
            break;
        }
    }

    void ChangeModel(Entry& entry, uint32 pick, int32 value) noexcept {
        ReplicatedModel& model = server_.Get(entry.model);
        switch (pick % 8) {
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
        case 4:
            model.velocity = Vec3d(value * 0.0137, -value * 0.51, 3.0);
            server_.Mark(entry.model.Handle(), "velocity");
            break;
        case 5:
            model.alertness = static_cast<float>(value) / 200.0f;
            server_.Mark(entry.model.Handle(), "alertness");
            break;
        case 6:
            entry.scope.allies = AnyGroup();
            CHECK(server_.replication.SetFieldGroup(entry.id, "Allies", entry.scope.allies));
            break;
        default:
            model.splitHit.damage = value;
            server_.Mark(entry.model.Handle(), "splitHit");
            break;
        }
    }

    void ChangeInventory(Entry& entry, uint32 pick, int32 value) noexcept {
        ReplicatedInventory& inventory = server_.Get(entry.inventory);
        switch (pick % 7) {
        case 0:
            if (value % 10 == 0 && inventory.order.Size() < 20) {
                for (int32 entry = 0; entry < 400; ++entry) {
                    CHECK(inventory.order.TryPushBack(entry));
                }
            } else if (inventory.order.Size() < 20) {
                const usize at = static_cast<usize>(value) % (inventory.order.Size() + 1);
                CHECK(inventory.order.TryInsert(value, at));
            }

            break;
        case 1:
            if (inventory.order.Size() > 20 && value % 3 == 0) {
                inventory.order.Clear();
            } else if (!inventory.order.IsEmpty()) {
                CHECK(inventory.order.TryRemoveAt(static_cast<usize>(value) %
                                                  inventory.order.Size()));
            }

            break;
        case 2:
            if (inventory.tags.Contains(value % 40)) {
                CHECK(inventory.tags.Erase(value % 40));
            } else {
                CHECK(inventory.tags.Add(value % 40));
            }

            break;
        case 3:
            if (!entry.partRemoved) {
                CHECK(server_.Get(entry.part).SetSpeed(value));
            }

            break;
        case 4:
            if (inventory.hits.Size() < 6) {
                CHECK(inventory.hits.TryPushBack(ReplicatedHit(types_.allocator)));
            } else {
                CHECK(inventory.hits.TryRemoveAt(static_cast<usize>(value) % 6));
            }

            break;
        case 5:
            ChangeExtra(entry, value);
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
            SendMessages(*link, rough);
            Send(*link, rough);
            Receive(*link);
            ReceiveMessages(*link);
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

            // 큰 패킷이어야 어느 패킷에도 들어가지 않는 레코드를 가려낸다.
            const bool small = rough && random_.NextUInt32Below(3) != 0;
            WritePacket(server_, link.connection, free->packet, small ? 260 : NetMaxBodyBytes);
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

    void SendMessages(Link& link, bool rough) noexcept {
        const usize before = link.messages.Count();
        const usize sent =
            server_.replication.SendLargeRecords(link.connection, link.messages, server_.context);
        CHECK(link.messages.Count() == before + sent);
        for (usize message = 0; message < sent; ++message) {
            CHECK(link.flyingMessages.TryPushBack(
                FlyingMessage{.arrivesAt = now_ + (rough ? random_.NextUInt32Below(10) : 0),
                              .number = link.nextNumber++}));
        }
    }

    void ReceiveMessages(Link& link) noexcept {
        while (!link.flyingMessages.IsEmpty() && link.flyingMessages[0].arrivesAt <= now_) {
            // 앞서 보낸 패킷은 이제 늦은 것이다.
            const uint64 number = link.flyingMessages[0].number;
            link.lastReceived = number > link.lastReceived ? number : link.lastReceived;
            CHECK(link.messages.DeliverNext(server_, link.client, link.connection));
            CHECK(link.flyingMessages.TryRemoveAt(0));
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
    bool checksum_;
    NetGroupId groups_[GroupCount];
    Name names_[NameCount];
    Seen seen_;
    ServerSide server_;
    UniquePtr<Link> links_[ConnectionCount];
    Entry entries_[MaxObjects];
    uint32 now_ = 0;
    uint32 toggles_ = 0;
};

TEST(NetReplication_ConvergesAfterRandomChangesAndLoss) {
    ReplicationTypes types;
    Simulation::Seen total;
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

        const Simulation::Seen& seen = simulation.Value()->Observed();
        total.large += seen.large;
        total.detached += seen.detached;
        total.roles += seen.roles;
        total.subobjects += seen.subobjects;
        total.resolved += seen.resolved;
        total.missing += seen.missing;
        total.strongResolved += seen.strongResolved;
        total.strongMissing += seen.strongMissing;
    }

    CHECK((total.large > 100.0 && total.detached > 100));
    CHECK((total.roles > 100 && total.subobjects > 100));
    CHECK((total.resolved > 500 && total.missing > 500));
    CHECK((total.strongResolved > 500 && total.strongMissing > 500));
}

} // namespace net_replication_convergence_tests_file
} // namespace rocks::net::test
