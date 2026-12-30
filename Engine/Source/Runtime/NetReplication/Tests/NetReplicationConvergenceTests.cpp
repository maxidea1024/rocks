#include "NetReplicationLastValues.h"

#include <TestSupport/NFailAllocator.h>
#include <Core/Diagnostics/Log.h>

// 수렴 불변식이다(Docs/Design/GameNetworking 11.4절): 임의의 변경과 임의의 망 조건 뒤에 변경을
// 멈추고 충분히 주고받으면, 받는 쪽의 상태가 권한 쪽의 그 연결 몫과 같다. 값뿐 아니라 소유, 조종,
// 그룹, 필드 문, subobject의 구성, 멈춤, 복제 끝내기, 서로 가리키는 참조와 이름도 함께 바꾼다.
// 놓은 객체는 끝낼 때의 값으로 남는다.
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
constexpr usize MaxPins = 3;
constexpr uint32 PrefabCount = 3;
// 초기 집합을 이만큼의 단계마다 다시 찍는다.
constexpr uint32 SyncInterval = 11;
constexpr uint32 RemovedRoots[] = {1, 4};
constexpr uint32 RemovedParts[] = {2, 9, 700};

Guid PrefabAt(uint32 number) noexcept {
    return Guid{0x5052, uint64{number} + 1};
}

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
    // 파괴를 요청했지만 등록을 아직 풀지 않았다. 더는 바꾸지 않는다.
    bool doomed = false;

    ObjectHandle Root() const noexcept {
        return !model.Handle().IsNull()       ? model.Handle()
               : !inventory.Handle().IsNull() ? inventory.Handle()
               : !links.Handle().IsNull()     ? links.Handle()
                                              : references.Handle();
    }
};

// 파괴를 요청했지만 아직 빼지 않은 부분이다.
struct DoomedPart {
    RootRef<ReplicatedWriter> part;
    uint32 until = 0;
};

// 복제를 끝낸 객체다.
struct Stopped {
    Stopped(ServerSide& server, NetObjectId id, const TestScope& scope) noexcept
        : last(server, id, scope), allies(scope.allies) {
    }

    LastValues last;
    NetGroupId allies;
    // 연결마다 있다. 끝낼 때 받고 있었으면 놓을 수 있고, 이미 받아 두었으면 반드시 놓는다.
    bool mayDetach[ConnectionCount]{};
    bool mustDetach[ConnectionCount]{};
    // 끝낼 때부터 지금까지 Allies에 들어 있다.
    bool allied[ConnectionCount]{};
    // 범위 밖에서 멈춰 있어 마지막 값이 가지 않는다.
    bool stale[ConnectionCount]{};
    // 받는 쪽이 받았지만 아직 만들지 못했다.
    bool unmade[ConnectionCount]{};
};

struct FlyingMessage {
    uint32 arrivesAt = 0;
    uint64 number = 0; // 마지막 조각이 실린 패킷이다
    bool old = false;  // 다시 시작하기 전의 것이다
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

// 저장하는 쪽이 여러 단계에 걸쳐 고정한 객체다.
struct HeldPin {
    EncodePin pin;
    uint32 until = 0;
};

class Simulation;

struct Link {
    Link(ReplicationTypes& types, Allocator& objects, bool guards, bool checksum) noexcept
        : client(types, {.recordGuards = guards, .checksum = checksum}, &objects),
          messages(types.allocator), flyingMessages(types.allocator) {
    }

    ClientSide client;
    Simulation* simulation = nullptr;
    usize index = 0;
    uint32 connection = 0;
    // 다 쓰지 못한 채 놓은 것 가운데 이미 본 수다.
    double unfinished = 0.0;
    bool applying = false; // ApplyPending 안이다
    uint64 nextNumber = 1;
    uint64 lastReceived = 0;
    Flying flying[MaxFlying];
    TestMessages messages;
    // messages와 나란하다.
    Array<FlyingMessage> flyingMessages;
    // client보다 먼저 놓는다.
    HeldPin pins[MaxPins];
};

class Simulation {
public:
    Simulation(ReplicationTypes& types, uint64 seed) noexcept
        : types_(types), random_(seed), guards_(seed % 2 == 0), checksum_(seed % 3 == 0),
          server_(types, {.maxObjects = seed % 4 == 1 ? 18u : 40u,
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

        for (usize index = 0; index < ConnectionCount; ++index) {
            auto made = UniquePtr<Link>::TryMake(types.allocator, types, failingObjects_, guards_,
                                                 checksum_);
            REQUIRE(made);
            links_[index] = Move(made.Value());
            links_[index]->simulation = this;
            links_[index]->index = index;
            Connect(*links_[index]);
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
        for (UniquePtr<Link>& link : links_) {
            link->messages.failure = ErrorCode::None;
            link->messages.room.now = NetMaxReliableMessageBytes;
            link->client.host.spawnError = ErrorCode::None;
            link->client.host.subobjectError = ErrorCode::None;
            link->client.host.loadingPrefab = Guid{};
            for (HeldPin& held : link->pins) {
                held.pin.Reset();
            }
        }

        for (Entry& entry : entries_) {
            if (entry.doomed) {
                Drop(entry);
            }
        }

        RemoveDoomedParts(true);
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

        bool settled = Holds(healthy_, "an earlier check failed") &&
                       Holds(server_.replication.AwaitingReuse() == 0, "a slot was not freed") &&
                       Holds(server_.stats.Total(StatReplOversize) == 0, "a record was too large");
        for (UniquePtr<Link>& link : links_) {
            settled =
                settled && Holds(server_.replication.IsSettled(link->connection), "not settled") &&
                Holds(IsSynced(*link), "an initial sync did not end") &&
                Holds(HasConverged(server_, link->client, link->connection,
                                   Span<const NetObjectId>(ids, count),
                                   Span<const TestScope>(scopes, count)),
                      "different values") &&
                Holds(IsDumpReceived(server_, link->client, link->connection), "different dumps") &&
                Holds(HaveReferencesConverged(*link), "different references") &&
                Holds(HaveOriginsConverged(*link), "different origins or initial values") &&
                Holds(IsHealthy(*link), "unexpected statistics");
            seen_.large += server_.stats.Total(StatReplLargeRecords);
            seen_.detached += link->client.host.detached;
            seen_.roles += link->client.host.roleChanges;
            seen_.subobjects += link->client.host.subobjectsMade;
            seen_.retries += link->client.stats.Total(StatReplApplyRetry);
            seen_.ignored += link->client.stats.Total(StatReplDestroyIgnored);
        }

        for (const UniquePtr<Stopped>& stopped : stopped_) {
            for (const bool missing : stopped->mustDetach) {
                settled = settled && Holds(!missing, "a stopped object was not kept");
            }
        }

        stopped_.Clear();
        return settled;
    }

    // 언제 찍은 초기 집합이든 끝났고, 모두 확정한 지금은 새로 찍을 것도 없다.
    bool IsSynced(Link& link) noexcept {
        NetServerReplication& server = server_.replication;
        const bool ended = server.InitialSyncOf(link.connection).remaining == 0;
        server.BeginInitialSync(link.connection);
        return ended && server.InitialSyncOf(link.connection).objects == 0;
    }

    // 출처가 같고, 처음에만 가는 필드도 마지막으로 부탁한 때의 값이다.
    bool HaveOriginsConverged(Link& link) noexcept {
        for (const Entry& entry : entries_) {
            if (entry.id.IsNull() || server_.replication.RecordState(link.connection, entry.id) !=
                                         NetRecordState::Present) {
                continue;
            }

            const auto* copy = link.client.Get<ReplicatedModel>(entry.id);
            if (!(link.client.replication.OriginOf(entry.id) ==
                  server_.replication.OriginOf(entry.id)) ||
                (!entry.model.Handle().IsNull() &&
                 (copy == nullptr || copy->team != server_.Get(entry.model).team))) {
                return false;
            }
        }

        return true;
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
        const ClassRef<ReplicatedModel> kind(TypeIdOf<ReplicatedModel>());
        const ObjectHandle* mineOfKind = root.byKind.Find(kind);
        const ObjectHandle* theirsOfKind = copy->byKind.Find(kind);
        const bool open = entry.scope.closed != StringView("members");
        bool converged = same(root.target.Handle(), copy->target.Handle()) &&
                         same(root.pair[1].Handle(), copy->pair[1].Handle()) &&
                         same(root.spare.item.Handle(), copy->spare.item.Handle()) &&
                         (!open || root.members.Size() == copy->members.Size()) &&
                         root.named.Count() == copy->named.Count() &&
                         root.slots.Size() == copy->slots.Size() &&
                         (mineOfKind == nullptr) == (theirsOfKind == nullptr) &&
                         (mineOfKind == nullptr || same(*mineOfKind, *theirsOfKind));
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
        uint32 emptyParts = 0;
        uint32 restarts = 0;
        uint32 reclaimed = 0;
        uint32 shortages = 0;
        uint32 pins = 0;
        uint32 lastValues = 0;   // 마지막 값을 비교한 횟수
        uint32 lateDetaches = 0; // 다 쓰기를 기다렸다가 놓았다
        uint32 unfinished = 0;
        uint32 staleDetaches = 0;
        uint32 oldMessages = 0;
        uint32 doomed = 0; // 파괴를 요청하고 등록은 나중에 풀었다
        double retries = 0.0;
        double ignored = 0.0; // 놓기를 기다리는 자리에 온 파괴
        double waits = 0.0;   // 에셋을 기다린 객체와 단계의 수
        uint32 dropped = 0;   // 만들지 못한 채 번호가 다시 쓰였다
        uint32 resends = 0;
        uint32 synced = 0; // 초기 집합에 들었던 객체다
    };

    // 넣으려던 일이 실제로 있었는지 본다.
    const Seen& Observed() const noexcept {
        return seen_;
    }

private:
    static bool Holds(bool condition, StringView otherwise) noexcept {
        if (!condition) {
            Log::Error(LogCategory{"NetTest"}, "Not converged: {Reason}", otherwise);
        }

        return condition;
    }

    static bool IsHealthy(const Link& link) noexcept {
        return link.client.stats.Total(StatReplCreateReplaced) == 0 &&
               link.client.stats.Total(StatReplChecksumMismatch) == 0 &&
               link.client.stats.Total(StatReplApplyRejected) == 0;
    }

    void Connect(Link& link) noexcept {
        link.client.host.onCallUser = &link;
        link.client.host.onCall = [](void* user, HostCall call, NetObjectId id) noexcept {
            auto& link = *static_cast<Link*>(user);
            if (call == HostCall::Detach) {
                link.simulation->OnDetached(link, id);
            } else if (call == HostCall::Destroy) {
                link.simulation->OnDestroyed(link, id);
            }
        };
        auto connection = server_.replication.AddConnection(link.nextNumber);
        REQUIRE(connection);
        link.connection = connection.Value();
    }

    // 놓은 객체는 끝낼 때의 값으로 남는다. 다 쓰지 못하고 놓은 것은 그렇지 않다.
    void OnDetached(Link& link, NetObjectId id) noexcept {
        NoteDrops(link);
        seen_.lateDetaches += link.applying ? 1 : 0;
        const double unfinished = link.client.stats.Total(StatReplDetachedUnfinished);
        const bool finished = unfinished == link.unfinished;
        link.unfinished = unfinished;
        for (const UniquePtr<Stopped>& stopped : stopped_) {
            if (stopped->last.Id() != id) {
                continue;
            }

            bool right = stopped->mayDetach[link.index];
            stopped->mayDetach[link.index] = false; // 두 번 놓지 않는다
            stopped->mustDetach[link.index] = false;
            if (!finished) {
                ++seen_.unfinished;
            } else if (stopped->stale[link.index]) {
                ++seen_.staleDetaches;
            } else {
                ++seen_.lastValues;
                right = right && stopped->last.AreKeptBy(server_, link.client, link.connection,
                                                         stopped->allied[link.index]);
            }

            if (!right) {
                Log::Error(LogCategory{"NetTest"},
                           "Object {Index} was not kept with its last values", id.Index());
            }

            healthy_ = healthy_ && right;
            return;
        }

        healthy_ = false; // 끝내지 않은 객체다
    }

    // 만들지 못한 채 번호가 다시 쓰이면 버린다. host에는 알리지 않으므로 여기서 찾는다.
    void NoteDrops(Link& link) noexcept {
        for (const UniquePtr<Stopped>& stopped : stopped_) {
            const NetObjectId id = stopped->last.Id();
            bool& unmade = stopped->unmade[link.index];
            if (link.client.replication.IdAt(id.Index()) == id) {
                // 이미 놓은 것도 번호가 다시 쓰일 때까지 IdAt에 남는다.
                unmade =
                    stopped->mayDetach[link.index] && link.client.replication.Find(id).IsNull();
            } else if (unmade) {
                unmade = false;
                stopped->mayDetach[link.index] = false;
                stopped->mustDetach[link.index] = false;
                link.unfinished += 1.0;
                ++seen_.dropped;
            }
        }
    }

    // 복제를 끝낸 객체는 없애지 않고 놓는다.
    void OnDestroyed(Link& link, NetObjectId id) noexcept {
        if (link.client.host.lastReason != NetDestroyReason::Destroyed) {
            return;
        }

        for (const UniquePtr<Stopped>& stopped : stopped_) {
            if (stopped->last.Id() == id) {
                Log::Error(LogCategory{"NetTest"}, "Object {Index} was destroyed instead of kept",
                           id.Index());
                healthy_ = false;
            }
        }
    }

    void Stop(const Entry& entry) noexcept {
        auto made = UniquePtr<Stopped>::TryMake(types_.allocator, server_, entry.id, entry.scope);
        REQUIRE(made);
        Stopped& stopped = *made.Value();
        for (usize index = 0; index < ConnectionCount; ++index) {
            const uint32 connection = links_[index]->connection;
            const NetRecordState state = server_.replication.RecordState(connection, entry.id);
            stopped.mustDetach[index] = state == NetRecordState::Present;
            // 파괴를 요청한 객체는 지금 값이 아니라 마지막으로 담은 값이 간다.
            stopped.stale[index] = state == NetRecordState::Paused || entry.doomed;
            stopped.mayDetach[index] = state == NetRecordState::Present ||
                                       state == NetRecordState::Paused ||
                                       state == NetRecordState::Creating;
            stopped.allied[index] =
                !entry.scope.allies.IsNull() &&
                server_.replication.Groups().IsMember(entry.scope.allies, connection);
            const NetClientReplication& client = links_[index]->client.replication;
            stopped.unmade[index] =
                client.IdAt(entry.id.Index()) == entry.id && client.Find(entry.id).IsNull();
        }

        CHECK(stopped_.TryPushBack(Move(made.Value())));
        server_.replication.StopReplication(entry.id, server_.context);
    }

    void ChangeMembership() noexcept {
        const NetGroupId group = groups_[random_.NextUInt32Below(GroupCount)];
        const usize index = random_.NextUInt32Below(ConnectionCount);
        const uint32 connection = links_[index]->connection;
        const bool member = random_.NextUInt32Below(2) == 0;
        for (const UniquePtr<Stopped>& stopped : stopped_) {
            if (stopped->allies == group &&
                server_.replication.Groups().IsMember(group, connection) != member) {
                stopped->allied[index] = false;
            }
        }

        CHECK(server_.replication.SetGroupMember(group, connection, member));
    }

    // 같은 연결에서 복제를 처음부터 다시 시작한다. 날아가던 것의 결말은 그래도 온다.
    void Restart(Link& link) noexcept {
        ++seen_.restarts;
        NoteDrops(link);
        healthy_ = healthy_ && IsHealthy(link);
        seen_.retries += link.client.stats.Total(StatReplApplyRetry);
        seen_.ignored += link.client.stats.Total(StatReplDestroyIgnored);
        server_.replication.RemoveConnection(link.connection);
        for (HeldPin& held : link.pins) {
            held.pin.Reset();
        }

        DestroyAt(&link.client);
        InitializeAt<ClientSide>(
            &link.client, types_,
            NetClientReplicationDesc{.recordGuards = guards_, .checksum = checksum_},
            &failingObjects_);
        link.unfinished = 0.0;
        for (const UniquePtr<Stopped>& stopped : stopped_) {
            stopped->mayDetach[link.index] = false;
            stopped->mustDetach[link.index] = false;
            stopped->unmade[link.index] = false;
        }

        for (Flying& flying : link.flying) {
            flying.received = flying.received || (flying.used && !flying.handled && !flying.lost);
            flying.handled = true; // 새것은 앞의 frame을 읽지 않는다
        }

        // 순서 있는 길에 이미 실린 메시지는 다시 시작해도 온다.
        for (FlyingMessage& message : link.flyingMessages) {
            message.old = true;
        }

        Connect(link);
    }

    // 등록을 풀지 않고 놓은 것이 정말 회수됐는지다. 강한 참조가 잡고 있으면 아니다.
    bool IsReclaimed(ObjectHandle object) noexcept {
        CHECK(server_.registry.Collect(server_.access));
        return !server_.registry.AcquireType(server_.access, object);
    }

    NetGroupId AnyGroup() noexcept {
        const uint32 pick = random_.NextUInt32Below(GroupCount * 2);
        return pick < GroupCount ? groups_[pick] : NetGroupId{};
    }

    // 반은 출처가 없다.
    NetObjectOrigin AnyOrigin() noexcept {
        const uint32 pick = random_.NextUInt32Below(PrefabCount * 2);
        if (pick >= PrefabCount) {
            return NetObjectOrigin{};
        }

        NetObjectOrigin origin{.prefab = PrefabAt(pick), .layout = pick * 77};
        const uint32 shape = random_.NextUInt32Below(8);
        origin.root = shape;
        if ((shape & 1) != 0) {
            origin.removed = RemovedParts;
        }

        if ((shape & 2) != 0) {
            origin.instance = Guid{0x494e, uint64{++instances_}};
            origin.removedRoots =
                shape == 6 ? Span<const uint32>(RemovedRoots) : Span<const uint32>();
        }

        return origin;
    }

    uint32 AnyConnection() noexcept {
        const uint32 pick = random_.NextUInt32Below(ConnectionCount + 1);
        return pick == ConnectionCount ? 0 : links_[pick]->connection;
    }

    void Spawn(Entry& entry) noexcept {
        NetObjectDesc desc;
        desc.owner = AnyConnection();
        desc.required = random_.NextUInt32Below(4) == 0 ? NetRequired::All : NetRequired::None;
        desc.filter =
            random_.NextUInt32Below(3) == 0 ? NetObjectFilter::OwnerOnly : NetObjectFilter::Always;
        desc.keepWhenOutOfScope = random_.NextUInt32Below(3) == 0;
        desc.controller = AnyConnection();
        desc.group = AnyGroup();
        entry.scope = TestScope{.ownerOnly = desc.filter == NetObjectFilter::OwnerOnly,
                                .keep = desc.keepWhenOutOfScope,
                                .group = desc.group};
        entry.partRemoved = false;
        entry.doomed = false;
        NetBasePart subobjects[1];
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
            desc.root = entry.inventory.Handle();
            subobjects[0].type = TypeIdOf<ReplicatedWriter>();
            // 등록하기 전에 이미 없어진 것은 빈 자리다.
            entry.partRemoved = random_.NextUInt32Below(4) == 0;
            if (entry.partRemoved) {
                ++seen_.emptyParts;
            } else {
                entry.part = server_.Make<ReplicatedWriter>();
                subobjects[0].object = entry.part.Handle();
            }

            desc.subobjects = subobjects;
        }

        desc.origin = AnyOrigin();
        auto id = server_.replication.Register(desc, server_.context);
        if (id) {
            entry.id = id.Value();
        } else {
            CHECK(id.Error() == ErrorCode::CapacityExceeded); // 파괴를 기다리는 자리가 많다
            Drop(entry);
        }
    }

    void Drop(Entry& entry) noexcept {
        const NetObjectId id = entry.id;
        const ObjectHandle root = entry.Root();
        if (!id.IsNull() && !entry.doomed && random_.NextUInt32Below(4) == 0) {
            CHECK(server_.registry.RequestDestroy(server_.access, root));
            entry.doomed = true;
            ++seen_.doomed;
            return;
        }

        const uint32 how = random_.NextUInt32Below(5);
        if (how < 2 && server_.replication.IsRegistered(id)) {
            Stop(entry);
        } else if (how < 4) {
            server_.replication.Unregister(id);
        }

        entry.id = NetObjectId{};
        entry.doomed = false;
        entry.model.Reset();
        entry.inventory.Reset();
        entry.references.Reset();
        entry.links.Reset();
        entry.part.Reset();
        for (RootRef<ReplicatedWriter>& extra : entry.extras) {
            extra.Reset();
        }

        if (!IsReclaimed(root)) {
            server_.replication.Unregister(id);
        } else if (how == 4 && !id.IsNull()) {
            ++seen_.reclaimed;
        }
    }

    void Mutate() noexcept {
        // 메시지가 날아가는 동안에 더 자주 다시 시작한다.
        if (Link& link = *links_[random_.NextUInt32Below(ConnectionCount)];
            random_.NextUInt32Below(link.flyingMessages.IsEmpty() ? 400 : 60) == 0) {
            Restart(link);
            return;
        }

        if (random_.NextUInt32Below(12) == 0) {
            ChangeMembership();
            return;
        }

        Entry& entry = entries_[random_.NextUInt32Below(MaxObjects)];
        if (entry.id.IsNull()) {
            Spawn(entry);
            return;
        }

        const uint32 pick = random_.NextUInt32Below(18);
        const auto value = static_cast<int32>(random_.NextUInt32Below(200));
        if (entry.doomed) {
            if (pick < 4) {
                Drop(entry);
            }

            return;
        }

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
        case 7:
            // 처음에만 가는 필드를 바꾸고, 가게 하는 것은 앞이거나 뒤다.
            if (!entry.model.Handle().IsNull()) {
                const bool before = value % 2 == 0;
                const ObjectHandle model = entry.model.Handle();
                CHECK((!before || server_.replication.ResendInitialFields(model)));
                server_.Get(entry.model).team = value;
                server_.Mark(model, "team");
                CHECK((before || server_.replication.ResendInitialFields(model)));
                ++seen_.resends;
            } else {
                CHECK(server_.replication.ResendInitialFields(entry.Root()));
            }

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

    // 때로는 빼지 않고 놓는다.
    void RemovePart(RootRef<ReplicatedWriter>& part) noexcept {
        const ObjectHandle object = part.Handle();
        if (random_.NextUInt32Below(4) == 0) {
            CHECK(server_.registry.RequestDestroy(server_.access, object));
            CHECK(doomedParts_.TryPushBack(
                DoomedPart{.part = Move(part), .until = now_ + random_.NextUInt32Below(4)}));
            ++seen_.doomed;
            return;
        }

        const bool forgotten = random_.NextUInt32Below(4) == 0;
        if (!forgotten) {
            CHECK(server_.replication.RemoveSubobject(object));
        }

        part.Reset();
        if (forgotten && !IsReclaimed(object)) {
            CHECK(server_.replication.RemoveSubobject(object));
        } else if (forgotten) {
            ++seen_.reclaimed;
        }
    }

    // 루트가 먼저 없어졌거나 한 번도 담지 못했으면 이미 빠져 있다.
    void RemoveDoomedParts(bool all) noexcept {
        for (usize index = 0; index < doomedParts_.Size();) {
            if (!all && doomedParts_[index].until > now_) {
                ++index;
                continue;
            }

            const auto removed =
                server_.replication.RemoveSubobject(doomedParts_[index].part.Handle());
            CHECK((removed || removed.Error() == ErrorCode::NotFound));
            CHECK(doomedParts_.TryRemoveAt(index));
        }
    }

    void ChangeParts(Entry& entry, int32 value) noexcept {
        if (value % 8 == 0 && !entry.inventory.Handle().IsNull() && !entry.partRemoved) {
            RemovePart(entry.part);
            entry.partRemoved = true;
            return;
        }

        RootRef<ReplicatedWriter>& extra = entry.extras[static_cast<usize>(value) % MaxExtras];
        if (!extra.Handle().IsNull()) {
            RemovePart(extra);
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
        const ClassRef<ReplicatedModel> kind(TypeIdOf<ReplicatedModel>());
        switch (pick % 7) {
        case 5:
            if (value % 3 == 0) {
                (void)registry.EraseMapReference(access, owner, root.byKind, kind);
            } else {
                CHECK(registry.SetMapReference(access, owner, root.byKind, kind, AnyWriter()));
            }

            break;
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
        RemoveDoomedParts(false);
        const bool scarce = rough && random_.NextUInt32Below(8) == 0;
        if (scarce) {
            failing_.FailOnAttempt(1 + random_.NextUInt32Below(40));
        }

        // 패스 없이 지나는 때도 있다.
        if (!rough || random_.NextUInt32Below(4) != 0) {
            const auto passed = server_.replication.BeginPass(++server_.tick, server_.context);
            CHECK((passed || (scarce && passed.Error() == ErrorCode::OutOfMemory)));
        }

        for (UniquePtr<Link>& link : links_) {
            if (now_ % SyncInterval == 0) {
                server_.replication.BeginInitialSync(link->connection);
                seen_.synced += server_.replication.InitialSyncOf(link->connection).objects;
            }

            // Debug에서는 묻는 동안 레코드마다의 표시와 수가 맞는지도 본다.
            (void)server_.replication.InitialSyncOf(link->connection);
            SendMessages(*link, rough);
            Send(*link, rough);
            ReceiveAll(*link, rough);
            ResolveDue(*link);
        }

        failing_.DisableFailure();
    }

    void ReceiveAll(Link& link, bool rough) noexcept {
        if (rough) {
            Disturb(link);
        }

        link.applying = true;
        (void)link.client.replication.ApplyPending(link.client.context, 0);
        link.applying = false;
        Receive(link);
        ReceiveMessages(link);
        NoteDrops(link);
        seen_.waits += link.client.stats.Value(StatReplAssetWaiting);
        failingObjects_.DisableFailure();
    }

    ErrorCode AnyShortage() noexcept {
        constexpr ErrorCode Shortages[] = {ErrorCode::Busy, ErrorCode::OutOfMemory};
        const uint32 pick = random_.NextUInt32Below(12);
        return pick < 2 ? Shortages[pick] : ErrorCode::None;
    }

    // 받는 동안 메모리가 모자라거나, 객체를 만들 수 없거나, 저장하는 중이다.
    void Disturb(Link& link) noexcept {
        if (random_.NextUInt32Below(6) == 0) {
            failing_.FailOnAttempt(1 + random_.NextUInt32Below(5));
        }

        if (random_.NextUInt32Below(6) == 0) {
            failingObjects_.FailOnAttempt(1 + random_.NextUInt32Below(12));
        }

        link.client.host.spawnError = AnyShortage();
        link.client.host.subobjectError = AnyShortage();
        // 에셋을 읽는 것은 여러 단계가 걸린다.
        if (random_.NextUInt32Below(10) == 0) {
            const uint32 pick = random_.NextUInt32Below(PrefabCount * 2);
            link.client.host.loadingPrefab = pick < PrefabCount ? PrefabAt(pick) : Guid{};
        }

        for (HeldPin& held : link.pins) {
            if (held.until > now_) {
                continue;
            }

            held.pin.Reset();
            if (random_.NextUInt32Below(12) != 0) {
                continue;
            }

            // 끝내는 중인 것은 오래 쥐어, 놓을 때나 번호를 다시 쓸 때까지 가게 한다.
            const bool stopping = !stopped_.IsEmpty() && random_.NextUInt32Below(2) == 0;
            const NetObjectId id =
                stopping ? AnyStopped() : entries_[random_.NextUInt32Below(MaxObjects)].id;
            const NetStateRef ref =
                link.client.replication.StateOf(id, random_.NextUInt32Below(stopping ? 1 : 3));
            const ObjectHandle object =
                ref.IsValid() ? link.client.replication.Store().Object(ref) : ObjectHandle{};
            if (object.IsNull()) {
                continue;
            }

            if (auto pin = link.client.registry.PinForEncode(link.client.host.access, object)) {
                held.pin = Move(pin.Value());
                held.until = now_ + 1 + random_.NextUInt32Below(stopping ? 200 : 8);
                ++seen_.pins;
            }
        }
    }

    // 나중 것이 아직 남아 있기 쉽다.
    NetObjectId AnyStopped() noexcept {
        const uint32 back = random_.NextUInt32Below(4);
        return stopped_[back < stopped_.Size() ? stopped_.Size() - 1 - back : 0]->last.Id();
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
        if (rough) {
            link.messages.failure =
                random_.NextUInt32Below(8) == 0 ? ErrorCode::OutOfMemory : ErrorCode::None;
            link.messages.room.now = random_.NextUInt32Below(4) == 0
                                         ? random_.NextUInt32Below(10'000)
                                         : NetMaxReliableMessageBytes;
        }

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
            if (link.flyingMessages[0].old) {
                ++seen_.oldMessages;
                server_.replication.OnMessageDelivered(link.connection,
                                                       link.messages.FrontSequence());
                link.messages.Pop();
                CHECK(link.flyingMessages.TryRemoveAt(0));
                continue;
            }

            if (!link.messages.DeliverNext(server_, link.client, link.connection)) {
                CHECK(link.messages.error == ErrorCode::OutOfMemory);
                ++seen_.shortages;
                return; // 상대가 다시 보낸다
            }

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
            const ErrorCode error = ReadPacket(link.client, flying.packet.Body());
            CHECK((error == ErrorCode::None || error == ErrorCode::OutOfMemory));
            flying.received = error == ErrorCode::None; // 아니면 ACK하지 않는다
            seen_.shortages += error == ErrorCode::None ? 0 : 1;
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

    SystemAllocator system_;
    rocks::test::NFailAllocator failing_{system_};
    // 받는 쪽 객체의 것이다.
    rocks::test::NFailAllocator failingObjects_{system_};
    ScopedNetAllocatorOverride memory_{failing_};
    ReplicationTypes& types_;
    RandomStream random_;
    bool guards_;
    bool checksum_;
    NetGroupId groups_[GroupCount];
    Name names_[NameCount];
    Seen seen_;
    ServerSide server_;
    Array<UniquePtr<Stopped>> stopped_{types_.allocator};
    Array<DoomedPart> doomedParts_{types_.allocator};
    UniquePtr<Link> links_[ConnectionCount];
    Entry entries_[MaxObjects];
    uint32 now_ = 0;
    uint32 toggles_ = 0;
    uint32 instances_ = 0;
    // 다시 시작한 연결도 그때까지 어긋난 적이 없다.
    bool healthy_ = true;
};

TEST(NetReplication_ConvergesAfterRandomChangesAndLoss) {
    ReplicationTypes types;
    Simulation::Seen total;
    for (uint64 seed = 1; seed <= 120; ++seed) {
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
        total.emptyParts += seen.emptyParts;
        total.resolved += seen.resolved;
        total.missing += seen.missing;
        total.strongResolved += seen.strongResolved;
        total.strongMissing += seen.strongMissing;
        total.restarts += seen.restarts;
        total.reclaimed += seen.reclaimed;
        total.shortages += seen.shortages;
        total.pins += seen.pins;
        total.lastValues += seen.lastValues;
        total.lateDetaches += seen.lateDetaches;
        total.unfinished += seen.unfinished;
        total.staleDetaches += seen.staleDetaches;
        total.oldMessages += seen.oldMessages;
        total.retries += seen.retries;
        total.ignored += seen.ignored;
        total.doomed += seen.doomed;
        total.waits += seen.waits;
        total.dropped += seen.dropped;
        total.resends += seen.resends;
        total.synced += seen.synced;
    }

    // 만들지 못한 채 버린 것(dropped)은 번호가 그만큼 빨리 돌지 않아 여기서는 거의 나지 않는다.
    // NetReplicationWaitingTests가 따로 본다.
    CHECK((total.waits > 1'000.0 && total.resends > 500));
    CHECK((total.large > 100.0 && total.detached > 100));
    CHECK(total.synced > 500);
    CHECK((total.roles > 100 && total.subobjects > 100 && total.emptyParts > 100));
    CHECK((total.resolved > 300 && total.missing > 300));
    CHECK((total.strongResolved > 500 && total.strongMissing > 500));
    CHECK((total.restarts > 50 && total.reclaimed > 100));
    CHECK((total.shortages > 100 && total.pins > 500));
    CHECK((total.lastValues > 500 && total.staleDetaches > 20 && total.lateDetaches > 5));
    CHECK((total.retries > 1'000.0 && total.oldMessages > 3));
    CHECK((total.unfinished > 1 && total.ignored > 5.0 && total.doomed > 100));
}

} // namespace net_replication_convergence_tests_file
} // namespace rocks::net::test
