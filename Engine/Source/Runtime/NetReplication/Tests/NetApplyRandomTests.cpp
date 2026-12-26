#include "NetApplyTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <NetBase/NetMemory.h>
#include <Object/NetApplyContext.h>

// 통지만 듣고 만든 사본이 묶음이 끝날 때마다 객체와 같은지를 임의의 변경, 손실, 메모리 부족, 고정,
// 이쪽 코드의 쓰기 아래에서 본다(Docs/Design/GameNetworking 6.19·6.26절). 통지가 하나라도 빠지거나
// 자리가 틀리면 사본이 어긋난 채로 남는다.
namespace rocks::net::test {
namespace net_apply_random_tests_file {

using namespace reflection_fixture;

constexpr usize MaxObjects = 6;
constexpr int32 KeyCount = 8;
constexpr uint32 PartLabels = 1'000;
// 번호를 곧 다시 쓰게 적게 둔다.
constexpr uint32 MaxSlots = 12;

struct Mirror {
    explicit Mirror(Allocator& allocator) noexcept
        : items(allocator), counts(allocator), ranks(allocator) {
    }

    ObjectHandle object{};
    bool finished = false;
    bool ended = false;
    // 구독자가 만든 것이다. 끝낸 때의 값에서 시작한다.
    int32 power = 0;
    int32 charge = 0;
    // OnReplicated 함수가 만든 것이다. 클래스의 처음 값에서 시작한다.
    Array<int32> items;
    OrderedMap<int32, int32> counts;
    int32 damage = 0;
    ObjectHandle leader{};
    ObjectHandle pair[2]{};
    // 구독자와 원소별 변경으로 만든 것이다.
    OrderedSet<int32> ranks;
};

struct Seen {
    uint32 notices = 0;
    uint32 checks = 0;
    uint32 waiting = 0; // 다 쓰지 못한 것이 있어 그 객체를 견주지 않았다
    uint32 shortages = 0;
    uint32 lost = 0;
    uint32 failedStarts = 0;
    uint32 restored = 0;
    uint32 wholes = 0;
    uint32 ended = 0;
    uint32 detached = 0;
    uint32 unfinished = 0;
    uint32 elements = 0;
};

struct SimulationOptions {
    // 쓰기 경고, 적용 기록, 참조 훑기를 모두 켠다.
    bool diagnostics = false;
    // 거짓이면 복제의 메모리는 모자라지 않는다. 진단도 그 메모리를 쓰므로 몇 번째 할당이 실패할지가
    // 켰을 때와 껐을 때 다르다.
    bool shortNetwork = true;
    // 통지의 순서와 그때의 값을 여기에 적는다.
    String* record = nullptr;
};

class Simulation {
public:
    Simulation(ReplicationTypes& types, uint64 seed, Seen& seen,
               const SimulationOptions& options = {}) noexcept
        : types_(types), random_(seed), seen_(seen), options_(options),
          rig_(types, &objects_, {.maxObjects = MaxSlots},
               {.warnClientWrites = options.diagnostics}),
          mirrors_(types.allocator) {
        rig_.client.replication.SetApplyLog(options.diagnostics);
        rig_.shortage = &objects_;
        rig_.partLabels = PartLabels;
        rig_.onEvent = ApplyRig::Hook::CreateLambda(
            [this](const ApplyEvent& event) noexcept { OnEvent(event); });
    }

    void Run(uint32 steps) noexcept {
        for (uint32 step = 0; step < steps && healthy_; ++step) {
            Change();
            TestPacket packet;
            rig_.Write(packet);
            if (options_.diagnostics) {
                nowNs_ += 1'000'000'000;
                rig_.server.replication.ReportMissingTargets(nowNs_);
            }

            Prepare();
            if (Chance(20)) {
                ++seen_.lost;
                Resolve(rig_.server, rig_.connection, packet, false);
            } else {
                const ErrorCode error = rig_.Read(packet);
                Expect(error == ErrorCode::None || error == ErrorCode::OutOfMemory,
                       "A good frame was rejected");
                seen_.shortages += error == ErrorCode::OutOfMemory;
                Compare();
            }

            (void)rig_.client.replication.ApplyPending(rig_.client.context, 0);
            Compare();
            Relax();
            WriteLocally();
            Record();
        }
    }

    uint32 ClientWrites() const noexcept {
        return static_cast<uint32>(rig_.client.stats.Total(StatReplClientWrites));
    }

    // 변경과 방해를 멈추면 모든 객체가 견줄 수 있게 되고 사본과 같다.
    bool Settle() noexcept {
        pin_ = EncodePin();
        // 이쪽 코드가 고친 필드는 서버의 값이 바뀔 때에야 서버의 것이 된다.
        for (const Entry& entry : entries_) {
            if (entry.used) {
                CHECK(rig_.Server(entry.id).SetCharge(++lastCharge_));
            }
        }

        rig_.Settle();
        Expect(rig_.client.replication.ApplyPending(rig_.client.context, 0) == 0,
               "Objects still wait");
        const uint32 waiting = seen_.waiting;
        Compare();
        Expect(seen_.waiting == waiting, "Fields still wait");
        for (const Entry& entry : entries_) {
            const ApplyRig::Listener* copy =
                entry.used ? rig_.client.Get<ReplicatedListener>(entry.id) : nullptr;
            const Mirror* mirror =
                copy != nullptr ? Find(rig_.client.replication.Find(entry.id)) : nullptr;
            if (mirror == nullptr || mirror->ended) {
                continue; // 이쪽 코드가 없앴다
            }

            const ApplyRig::Listener& object = rig_.Server(entry.id);
            Expect(copy->power == object.power && copy->charge == object.charge &&
                       copy->items.Size() == object.items.Size() &&
                       copy->counts.Count() == object.counts.Count() &&
                       copy->ranks.Count() == object.ranks.Count() &&
                       copy->hit.damage == object.hit.damage,
                   "The copy differs from the server");
        }

        Record();
        return healthy_;
    }

    // 기다리는 것이 남은 채로 비운다. 고정도 풀지 않는다.
    bool ClearInTheMiddle() noexcept {
        Run(12);
        for (Entry& entry : entries_) {
            const ObjectHandle copy = rig_.client.replication.Find(entry.id);
            auto pin = rig_.client.registry.PinForEncode(rig_.client.host.access, copy);
            if (entry.used && pin) {
                pin_ = Move(pin.Value());
                CHECK(rig_.Server(entry.id).SetCharge(++lastCharge_));
                rig_.server.replication.StopReplication(entry.id, rig_.server.context);
                entry.used = false;
                break;
            }
        }

        for (uint32 round = 0; round < 3; ++round) {
            CHECK(rig_.Exchange() == ErrorCode::None);
        }

        rig_.client.replication.Clear(rig_.client.context);
        Expect(rig_.client.replication.ObjectCount() == 0 &&
                   rig_.client.replication.Store().Count() == 0,
               "Clear left something");
        Record();
        return healthy_;
    }

private:
    struct Entry {
        NetObjectId id{};
        bool used = false;
    };

    // 자취와, 받는 쪽 객체마다의 값이다.
    void Record() noexcept {
        if (options_.record != nullptr) {
            CHECK(options_.record->TryAppend(rig_.trace.View()));
            for (const Entry& entry : entries_) {
                const ApplyRig::Listener* copy =
                    entry.used ? rig_.client.Get<ReplicatedListener>(entry.id) : nullptr;
                if (copy == nullptr) {
                    continue;
                }

                char line[128];
                FixedStringBuilder values{Span<char>(line)};
                values.AppendFormat("\n{}: {} {} {} {} {} {} {}", entry.id.Index(), copy->power,
                                    copy->charge, copy->items.Size(), copy->counts.Count(),
                                    copy->ranks.Count(), copy->hit.damage,
                                    rig_.LabelOf(copy->leader.Handle()));
                CHECK((values.Status() && options_.record->TryAppend(values.View())));
            }

            CHECK(options_.record->TryAppend("\n"));
        }

        rig_.trace.Clear();
    }

    bool Chance(uint32 percent) noexcept {
        return random_.NextUInt32Below(100) < percent;
    }

    void Expect(bool condition, StringView otherwise) noexcept {
        if (!condition) {
            Log::Error(LogCategory{"NetTest"}, "{Problem}. {Trace}", otherwise, rig_.trace.View());
            healthy_ = false;
        }
    }

    void Fail(StringView reason, ObjectHandle object) noexcept {
        Log::Error(LogCategory{"NetTest"}, "Mirror of {Label} is wrong: {Reason}. {Trace}",
                   rig_.LabelOf(object), reason, rig_.trace.View());
        healthy_ = false;
    }

    ObjectHandle AnyObject() noexcept {
        const Entry& entry = entries_[random_.NextUInt32Below(MaxObjects)];
        return entry.used ? rig_.ServerHandle(entry.id) : ObjectHandle{};
    }

    // 지금 복제하는 이쪽 객체다. 없으면 null이다.
    ObjectHandle AnyCopy() noexcept {
        return rig_.client.replication.Find(entries_[random_.NextUInt32Below(MaxObjects)].id);
    }

    void Mutate(ApplyRig::Listener& object) noexcept {
        const ObjectHandle handle = object.Handle();
        for (uint32 count = random_.NextUInt32Below(5); count != 0; --count) {
            const auto value = static_cast<int32>(random_.NextUInt32Below(4));
            const auto key = static_cast<int32>(random_.NextUInt32Below(KeyCount));
            switch (random_.NextUInt32Below(11)) {
            case 0:
                CHECK(object.SetPower(value));
                break;
            case 1:
                CHECK(object.SetCharge(value));
                break;
            case 2:
                if (object.items.Size() < 12) {
                    CHECK(object.items.TryInsert(
                        value,
                        random_.NextUInt32Below(static_cast<uint32>(object.items.Size()) + 1)));
                }

                break;
            case 3:
                if (!object.items.IsEmpty()) {
                    CHECK(object.items.TryRemoveAt(
                        random_.NextUInt32Below(static_cast<uint32>(object.items.Size()))));
                }

                break;
            case 4:
                if (!object.items.IsEmpty()) {
                    CHECK(object.items.TrySet(
                        random_.NextUInt32Below(static_cast<uint32>(object.items.Size())), value));
                }

                break;
            case 5:
                CHECK(object.counts.InsertOrAssign(key, value));
                break;
            case 6:
                (void)object.counts.Erase(key);
                break;
            case 7:
                if (!object.ranks.Erase(key)) {
                    CHECK(object.ranks.Add(key));
                }

                break;
            case 8:
                object.hit.damage = value;
                object.hit.point = Vec3(static_cast<float>(key), 0.0f, 0.0f);
                rig_.server.Mark(handle, "hit");
                break;
            case 9:
                object.leader = WeakObjectRef<Object>(AnyObject());
                rig_.server.Mark(handle, "leader");
                break;
            default: {
                auto held = rig_.server.registry.Resolve<Object>(rig_.server.access, handle);
                CHECK(held);
                const ObjectHandle target =
                    Chance(30) ? ObjectHandle{} : writers_[random_.NextUInt32Below(2)].Handle();
                CHECK(rig_.server.registry.SetReference(
                    rig_.server.access, handle, object.pair[random_.NextUInt32Below(2)], target));
                break;
            }
            }
        }
    }

    void Change() noexcept {
        for (RootRef<ReplicatedWriter>& writer : writers_) {
            if (writer.Handle().IsNull()) {
                writer = rig_.server.Make<ReplicatedWriter>();
                CHECK(rig_.server.replication.Register({.root = writer.Handle()},
                                                       rig_.server.context));
            }
        }

        for (Entry& entry : entries_) {
            if (!entry.used) {
                const uint32 used =
                    rig_.server.replication.ObjectCount() + rig_.server.replication.AwaitingReuse();
                if (Chance(20) && used + 1 < MaxSlots) {
                    entry.id = rig_.Add();
                    entry.used = true;
                    Mutate(rig_.Server(entry.id));
                }

                continue;
            }

            if (Chance(40)) {
                Mutate(rig_.Server(entry.id));
            }

            if (Chance(4)) {
                Mutate(rig_.AddPart(entry.id));
            }

            if (Chance(5)) {
                CHECK(rig_.server.replication.SetOwner(entry.id, Chance(50) ? rig_.connection : 0));
            }

            if (Chance(3)) {
                rig_.server.replication.Resend(rig_.connection, entry.id);
            }

            if (Chance(4)) {
                entry.used = false;
                if (Chance(50)) {
                    rig_.server.replication.StopReplication(entry.id, rig_.server.context);
                } else {
                    rig_.server.replication.Unregister(entry.id);
                }
            }
        }
    }

    // 이번 수신을 방해할 것을 정한다.
    void Prepare() noexcept {
        if (Chance(25)) {
            const uint32 first = 1 + random_.NextUInt32Below(20);
            const bool lasting = Chance(50);
            if (options_.shortNetwork) {
                network_.Fail(first, lasting);
            }
        }

        if (Chance(20)) {
            objects_.Fail(1 + random_.NextUInt32Below(4), Chance(50));
        }

        RegistryHost& host = rig_.client.host;
        host.spawnError = Chance(5) ? ErrorCode::OutOfMemory : ErrorCode::None;
        host.subobjectError = Chance(10) ? ErrorCode::OutOfMemory : ErrorCode::None;
        host.finishError = Chance(3) ? ErrorCode::InvalidArgument : ErrorCode::None;
        host.finishSubobjectError = Chance(3) ? ErrorCode::InvalidArgument : ErrorCode::None;
        if (pinSteps_ != 0 && --pinSteps_ == 0) {
            pin_ = EncodePin();
        } else if (const ObjectHandle object = AnyCopy();
                   pinSteps_ == 0 && Chance(30) && !object.IsNull()) {
            auto pin = rig_.client.registry.PinForEncode(host.access, object);
            if (pin) {
                pin_ = Move(pin.Value());
                pinSteps_ = 1 + random_.NextUInt32Below(12);
            }
        }
    }

    void Relax() noexcept {
        network_.Stop();
        objects_.Stop();
        rig_.client.host.spawnError = ErrorCode::None;
        rig_.client.host.subobjectError = ErrorCode::None;
        rig_.client.host.finishError = ErrorCode::None;
        rig_.client.host.finishSubobjectError = ErrorCode::None;
    }

    // 받는 쪽 게임 코드가 스스로 쓴다.
    void WriteLocally() noexcept {
        const ObjectHandle object = AnyCopy();
        const Mirror* mirror = Find(object);
        ApplyRig::Listener* copy = rig_.FindClient(object);
        if (Chance(20) && pinSteps_ == 0 && copy != nullptr && mirror->finished) {
            CHECK(copy->SetCharge(static_cast<int32>(random_.NextUInt32Below(4))));
        }
    }

    Mirror* Find(ObjectHandle object) noexcept {
        for (const UniquePtr<Mirror>& mirror : mirrors_) {
            if (mirror->object == object) {
                return mirror.Get();
            }
        }

        return nullptr;
    }

    void OnEvent(const ApplyEvent& event) noexcept {
        RegistryHost& host = rig_.client.host;
        if (event.name == "spawn" || event.name == "part") {
            if (rig_.Client(event.label) != nullptr) {
                auto made = UniquePtr<Mirror>::TryMake(types_.allocator, types_.allocator);
                CHECK(made);
                made.Value()->object = host.lastMade;
                CHECK(mirrors_.TryPushBack(Move(made.Value())));
            }
        } else if (event.name == "finish" || event.name == "finishPart") {
            Mirror* mirror = Find(host.lastFinished);
            if (mirror == nullptr) {
                return;
            }

            auto borrow =
                rig_.client.registry.Resolve<ReplicatedListener>(host.access, mirror->object);
            CHECK(borrow);
            ApplyRig::Listener& object = *borrow.Value().Get().Value();
            mirror->finished = true;
            mirror->power = object.power;
            mirror->charge = object.charge;
            CopyRanks(*mirror, object);
            if (Chance(15)) {
                CHECK(object.SetPower(static_cast<int32>(random_.NextUInt32Below(4))));
            }
        } else if (event.name == "detach") {
            ++seen_.detached;
            const double unfinished = rig_.client.stats.Total(StatReplDetachedUnfinished);
            if (unfinished != unfinished_) {
                ++seen_.unfinished;
                unfinished_ = unfinished;
            } else if (Mirror* mirror = Find(rig_.ClientHandle(event.label));
                       mirror != nullptr && !mirror->ended) {
                Check(*mirror);
            }
        } else if (event.self != nullptr) {
            OnNotice(event);
        }
    }

    void OnNotice(const ApplyEvent& event) noexcept {
        Mirror* mirror = Find(event.self->Handle());
        if (mirror == nullptr || !mirror->finished) {
            Fail("told before it started", event.self->Handle());
            return;
        }

        ++seen_.notices;
        const NetApplyContext& context = NetApplyContext::Current();
        const ApplyRig::Listener& object = *event.self;
        if (event.name == "Heard.power") {
            mirror->power = object.power;
            seen_.restored += context.kind == NetApplyKind::Initial;
        } else if (event.name == "Heard.charge") {
            if (context.previous != nullptr &&
                *static_cast<const int32*>(context.previous) != mirror->charge) {
                Fail("the previous charge", mirror->object);
            }

            mirror->charge = object.charge;
        } else if (event.name == "Heard.ranks") {
            HearRanks(*mirror, object, context);
        } else if (event.name == "On.items") {
            HearItems(*mirror, object, *event.call->items);
        } else if (event.name == "On.counts") {
            HearCounts(*mirror, object, *event.call->counts);
        } else if (event.name == "On.hit") {
            mirror->damage = object.hit.damage;
        } else if (event.name == "On.leader") {
            mirror->leader = object.leader.Handle();
        } else if (event.name == "On.pair") {
            mirror->pair[0] = object.pair[0].Handle();
            mirror->pair[1] = object.pair[1].Handle();
        }

        if (Chance(1)) {
            End(event.label < PartLabels ? event.label : event.label / PartLabels);
        }
    }

    // 통지를 받은 코드가 객체를 없앤다. 남은 통지는 오지 않으므로 그 뒤로는 견주지 않는다.
    void End(uint32 root) noexcept {
        ++seen_.ended;
        rig_.client.host.Lose(rig_.ClientHandle(root));
        for (const UniquePtr<Mirror>& mirror : mirrors_) {
            const uint32 label = rig_.LabelOf(mirror->object);
            mirror->ended = mirror->ended || label == root || label / PartLabels == root;
        }
    }

    void HearItems(Mirror& mirror, const ApplyRig::Listener& object,
                   const NetElementChanges<NetList<int32>>& changes) noexcept {
        if (changes.wholeChanged) {
            ++seen_.wholes;
            mirror.items.Clear();
            CHECK(mirror.items.TryAppend(object.items.View()));
            return;
        }

        bool same = changes.previous.Size() == mirror.items.Size();
        for (usize index = 0; same && index < mirror.items.Size(); ++index) {
            same = changes.previous[index] == mirror.items[index];
        }

        if (!same) {
            Fail("the previous items", mirror.object);
        }

        ++seen_.elements;
        for (usize index = changes.removed.Size(); index != 0; --index) {
            CHECK(mirror.items.TryRemoveAt(changes.removed[index - 1]));
        }

        for (const uint32 index : changes.added) {
            CHECK(mirror.items.TryInsert(int32{object.items[index]}, index));
        }

        for (const uint32 index : changes.changed) {
            mirror.items[index] = object.items[index];
        }
    }

    void HearCounts(Mirror& mirror, const ApplyRig::Listener& object,
                    const NetElementChanges<NetMap<int32, int32>>& changes) noexcept {
        if (changes.wholeChanged) {
            mirror.counts.Clear();
            object.counts.ForEach([&](const int32& key, const int32& value) noexcept {
                CHECK(mirror.counts.InsertOrAssign(key, value));
            });
            return;
        }

        for (const uint32 index : changes.removed) {
            CHECK(mirror.counts.Erase(*changes.previous.KeyAt(index)));
        }

        for (const Span<const uint32> part : {changes.added, changes.changed}) {
            for (const uint32 index : part) {
                CHECK(mirror.counts.InsertOrAssign(*object.counts.KeyAt(index),
                                                   *object.counts.ValueAt(index)));
            }
        }
    }

    // 첫 값은 구독자에게 오지 않으므로 끝낸 때의 것부터다.
    void HearRanks(Mirror& mirror, const ApplyRig::Listener& object,
                   const NetApplyContext& context) noexcept {
        if (context.elements == nullptr || context.previous == nullptr ||
            context.elements->wholeChanged) {
            CopyRanks(mirror, object);
            return;
        }

        const auto& previous = *static_cast<const NetSet<int32>*>(context.previous);
        for (const uint32 index : context.elements->removed) {
            CHECK(mirror.ranks.Erase(*previous.KeyAt(index)));
        }

        for (const uint32 index : context.elements->added) {
            CHECK(mirror.ranks.Add(*object.ranks.KeyAt(index)));
        }
    }

    static void CopyRanks(Mirror& mirror, const ApplyRig::Listener& object) noexcept {
        mirror.ranks.Clear();
        object.ranks.ForEach([&](const int32& key) noexcept { CHECK(mirror.ranks.Add(key)); });
    }

    void Check(const Mirror& mirror) noexcept {
        auto borrow = rig_.client.registry.Resolve<ReplicatedListener>(rig_.client.host.access,
                                                                       mirror.object);
        const auto resolved =
            borrow ? borrow.Value().Get() : Result<ReplicatedListener*>::Failure(borrow.Error());
        if (!resolved) {
            return; // 없앴다
        }

        ++seen_.checks;
        const ApplyRig::Listener& object = *resolved.Value();
        if (mirror.power != object.power) {
            Fail("power", mirror.object);
        }

        if (mirror.charge != object.charge) {
            Fail("charge", mirror.object);
        }

        bool same = mirror.items.Size() == object.items.Size();
        for (usize index = 0; same && index < mirror.items.Size(); ++index) {
            same = mirror.items[index] == object.items[index];
        }

        if (!same) {
            Fail("items", mirror.object);
        }

        same = mirror.counts.Count() == object.counts.Count();
        object.counts.ForEach([&](const int32& key, const int32& value) noexcept {
            const int32* mine = mirror.counts.Find(key);
            same = same && mine != nullptr && *mine == value;
        });
        if (!same) {
            Fail("counts", mirror.object);
        }

        same = mirror.ranks.Count() == object.ranks.Count();
        object.ranks.ForEach(
            [&](const int32& key) noexcept { same = same && mirror.ranks.Contains(key); });
        if (!same) {
            Fail("ranks", mirror.object);
        }

        if (mirror.damage != object.hit.damage) {
            Fail("hit", mirror.object);
        }

        if (mirror.leader != object.leader.Handle()) {
            Fail("leader", mirror.object);
        }

        if (mirror.pair[0] != object.pair[0].Handle() ||
            mirror.pair[1] != object.pair[1].Handle()) {
            Fail("pair", mirror.object);
        }
    }

    // 복제하는 객체 가운데 다 쓴 것을 사본과 견준다.
    void Compare() noexcept {
        const NetClientReplication& replication = rig_.client.replication;
        for (const Entry& entry : entries_) {
            const usize parts = entry.used ? replication.PartCount(entry.id) : 0;
            for (usize part = 0; part < parts; ++part) {
                const NetStateRef state = replication.StateOf(entry.id, part);
                if (!state.IsValid()) {
                    continue;
                }

                const Mirror* mirror = Find(replication.Store().Object(state));
                if (mirror == nullptr || !mirror->finished || mirror->ended) {
                    continue;
                }

                if (replication.Store().IsDirty(state)) {
                    ++seen_.waiting;
                    continue;
                }

                Check(*mirror);
            }
        }

        const auto failed = static_cast<uint32>(rig_.client.stats.Total(StatReplFinishFailed));
        seen_.failedStarts += failed - failedStarts_;
        failedStarts_ = failed;
    }

    SystemAllocator system_;
    ShortAllocator network_{system_};
    ShortAllocator objects_{system_};
    ScopedNetAllocatorOverride memory_{network_};
    ReplicationTypes& types_;
    RandomStream random_;
    Seen& seen_;
    SimulationOptions options_;
    ApplyRig rig_;
    uint64 nowNs_ = 0;
    Array<UniquePtr<Mirror>> mirrors_;
    RootRef<ReplicatedWriter> writers_[2];
    Entry entries_[MaxObjects];
    EncodePin pin_;
    uint32 pinSteps_ = 0;
    int32 lastCharge_ = 100;
    double unfinished_ = 0.0;
    uint32 failedStarts_ = 0;
    bool healthy_ = true;
};

TEST(NetApply_MirrorsBuiltFromNoticesFollowTheObjects) {
    ReplicationTypes types;
    Seen seen;
    for (uint64 seed = 1; seed <= 60; ++seed) {
        auto simulation = UniquePtr<Simulation>::TryMake(types.allocator, types, seed, seen);
        REQUIRE(simulation);
        for (uint32 round = 0; round < 3; ++round) {
            simulation.Value()->Run(60);
            if (!simulation.Value()->Settle()) {
                CHECK(false);
                Log::Error(LogCategory{"NetTest"}, "Seed {Seed} round {Round} failed", seed, round);
                return;
            }
        }

        CHECK(simulation.Value()->ClearInTheMiddle());
    }

    // 넣으려던 일이 실제로 있었다.
    CHECK((seen.notices > 20'000 && seen.checks > 50'000 && seen.elements > 2'000));
    CHECK((seen.waiting > 1'000 && seen.shortages > 50 && seen.lost > 1'000));
    CHECK((seen.failedStarts > 50 && seen.restored > 200 && seen.ended > 100));
    CHECK((seen.detached > 500 && seen.unfinished > 30 && seen.wholes > 0));
}

// 진단을 모두 켜도 통지의 순서와 값이 같다.
TEST(NetApply_DiagnosticsChangeNothing) {
    ReplicationTypes types;
    Seen seen;
    uint32 writes = 0;
    uint32 warnings = 0;
    usize lines = 0;
    for (uint64 seed = 100; seed < 115; ++seed) {
        String records[2] = {String(types.allocator), String(types.allocator)};
        bool healthy = true;
        for (const bool diagnostics : {false, true}) {
            String text(types.allocator);
            LogCounter logs(types.allocator, &text);
            auto simulation = UniquePtr<Simulation>::TryMake(
                types.allocator, types, seed, seen,
                SimulationOptions{.diagnostics = diagnostics,
                                  .shortNetwork = false,
                                  .record = &records[diagnostics ? 1 : 0]});
            REQUIRE(simulation);
            for (uint32 round = 0; round < 2; ++round) {
                simulation.Value()->Run(60);
                healthy = simulation.Value()->Settle() && healthy;
            }

            healthy = simulation.Value()->ClearInTheMiddle() && healthy;
            CHECK((diagnostics || simulation.Value()->ClientWrites() == 0));
            writes += simulation.Value()->ClientWrites();
            if (diagnostics) {
                warnings += logs.warnings;
                lines += text.ByteCount();
            }
        }

        if (!healthy || records[0].View() != records[1].View()) {
            CHECK(false);
            Log::Error(LogCategory{"NetTest"}, "Seed {Seed} differs", seed);
            return;
        }

        CHECK(records[0].ByteCount() > 10'000);
    }

    // 켠 것이 실제로 일했다.
    CHECK((writes > 50 && warnings > 0 && lines > 100'000));
}

} // namespace net_apply_random_tests_file
} // namespace rocks::net::test
