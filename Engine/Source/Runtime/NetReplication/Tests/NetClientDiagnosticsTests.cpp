#include "NetApplyTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Object/NetDirtySink.h>
#include <Object/PropertyPath.h>

// 받는 쪽의 쓰기 경고와 적용 기록의 시험이다(Docs/Design/GameNetworking 6.45·6.46절).
namespace rocks::net::test {
namespace net_client_diagnostics_tests_file {

using namespace reflection_fixture;

// 서버와, 이쪽 코드의 쓰기를 알리는 클라이언트 하나다.
struct Guarded {
    Guarded() noexcept : server(types), client(types, {.warnClientWrites = true}) {
        auto added = server.replication.AddConnection(0);
        REQUIRE(added);
        connection = added.Value();
    }

    NetObjectId Add(const NetObjectDesc& desc) noexcept {
        auto id = server.replication.Register(desc, server.context);
        CHECK(id);
        return id ? id.Value() : NetObjectId{};
    }

    void Send() noexcept {
        server.Pass();
        (void)Deliver(server, client, connection);
    }

    // 지금까지 센 쓰기다.
    uint32 Writes() noexcept {
        CHECK(client.replication.ApplyPending(client.context, 0) == 0);
        return static_cast<uint32>(client.stats.Total(StatReplClientWrites));
    }

    // 지난번 뒤에 센 것이 있는지다.
    bool Counted() noexcept {
        const uint32 before = counted;
        counted = Writes();
        return counted != before;
    }

    uint32 Watched() const noexcept {
        return client.registry.Stats().netWatchedObjects;
    }

    // 리플렉션으로 클라이언트의 정수 필드를 쓴다.
    Result<void> WriteInt(ObjectHandle object, StringView field, int64 number) noexcept {
        auto type = client.registry.AcquireType(client.host.access, object);
        CHECK(type);
        PropertyPathBuffer path;
        CHECK(ParsePropertyPath(type.Value(), field, path));
        FieldValue value(types.allocator);
        value.kind = ValueKind::Int32;
        value.signedInteger = number;
        return PathWrite(client.registry, client.host.access, object, path.View(), value);
    }

    ReplicationTypes types;
    String text{types.allocator};
    LogCounter logs{types.allocator, &text};
    ServerSide server;
    ClientSide client;
    uint32 connection = 0;
    uint32 counted = 0;
};

// 다른 쪽이 Registry를 이미 보고 있는 것이다.
class OtherSink final : public NetDirtySink {
public:
    void OnNetFieldDirty(ObjectHandle, uint32) noexcept override {
        ++marks;
    }

    void OnNetObjectReclaimed(ObjectHandle) noexcept override {
    }

    void OnNetTypeReplaced(ObjectHandle) noexcept override {
    }

    uint32 marks = 0;
};

uint32 LinesIn(StringView text) noexcept {
    uint32 count = 0;
    for (const char letter : text) {
        count += letter == '\n' ? 1 : 0;
    }

    return count;
}

// 이 글들이 이 순서로 있는지다. 사이에 다른 것이 있어도 된다.
template <usize Count>
bool GoesInOrder(StringView text, const StringView (&parts)[Count]) noexcept {
    usize from = 0;
    for (const StringView part : parts) {
        const StringView rest = text.SliceBytes(from, text.ByteCount() - from);
        const usize at = rest.Find(part, StringComparison::CaseSensitive);
        if (at == StringView::NotFound) {
            Log::Error(LogCategory{"NetTest"}, "Missing or too early: {Part}", part);
            return false;
        }

        from += at + part.ByteCount();
    }

    return true;
}

TEST(NetClientWrites_AreReportedWhereTheyHappen) {
    Guarded net;
    auto root = net.server.Make<ReplicatedWriter>();
    ReplicatedWriter& writer = net.server.Get(root);
    REQUIRE(writer.SetSpeed(4) && writer.SetGold(4) && writer.PutRank(4) && writer.AddMark(4));
    const NetObjectId id = net.Add({.root = root.Handle()});
    net.Send();
    ReplicatedWriter* copy = net.client.Get<ReplicatedWriter>(id);
    REQUIRE((copy != nullptr && net.Watched() == 1));

    // 처음 받은 값과 바뀌어 온 값은 이쪽이 쓴 것이 아니다.
    REQUIRE(writer.SetSpeed(5) && writer.SetGold(5) && writer.PutRank(5) && writer.AddMark(5));
    net.Send();
    CHECK((copy->speed == 5 && copy->marks.Size() == 2));
    CHECK((!net.Counted() && net.logs.warnings == 0));

    // 쓴 그 자리에서 알린다.
    REQUIRE(copy->SetSpeed(9));
    CHECK(net.logs.warnings == 1);
    CHECK(net.text.Contains("This client wrote speed of a ", StringComparison::CaseSensitive));
    CHECK(
        net.text.Contains("(#1.0), which the server replicates", StringComparison::CaseSensitive));
    CHECK(net.Counted());

    // 같은 필드는 한 번만 적고 계속 센다.
    REQUIRE(copy->SetSpeed(10));
    CHECK((net.Counted() && net.logs.warnings == 1));

    // 통지가 있는 setter, ROCKS_NET_DIRTY, 리플렉션이다.
    REQUIRE(copy->SetGold(10));
    CHECK((net.Counted() && net.logs.warnings == 2));
    REQUIRE(copy->PutRank(10));
    CHECK((net.Counted() && net.logs.warnings == 3));
    REQUIRE(copy->AddMark(10));
    CHECK((net.Counted() && net.logs.warnings == 4));
    REQUIRE(net.WriteInt(copy->Handle(), "hit.damage", 30));
    CHECK((net.Counted() && net.logs.warnings == 5));
    REQUIRE(net.WriteInt(copy->Handle(), "speed", 31));
    CHECK((net.Counted() && net.logs.warnings == 5));

    // 복제하지 않는 필드는 이쪽의 것이다.
    REQUIRE(copy->SetLocal(3) && copy->TouchWatched());
    CHECK(!net.Counted());

    // 같은 타입의 다른 객체도 적지 않지만 센다. 서버의 값이 바뀌면 다시 맞는다.
    auto other = net.server.Make<ReplicatedWriter>();
    const NetObjectId second = net.Add({.root = other.Handle()});
    REQUIRE(writer.SetSpeed(6));
    net.Send();
    CHECK((copy->speed == 6 && !net.Counted() && net.Watched() == 2));
    REQUIRE(net.client.Get<ReplicatedWriter>(second)->SetSpeed(3));
    CHECK((net.Counted() && net.logs.warnings == 5 && net.logs.errors == 0));
}

TEST(NetClientWrites_ContainersAndReferencesAreReported) {
    Guarded net;
    auto bag = net.server.Make<ReplicatedInventory>();
    auto tied = net.server.Make<ReplicatedLinks>();
    auto target = net.server.Make<ReplicatedWriter>();
    ReplicatedInventory& sent = net.server.Get(bag);
    ReplicatedLinks& links = net.server.Get(tied);
    const NetObjectId bagId = net.Add({.root = bag.Handle()});
    const NetObjectId tiedId = net.Add({.root = tied.Handle()});
    const NetObjectId targetId = net.Add({.root = target.Handle()});
    net.Send();

    // 컨테이너는 감시를 켤 때 자기 필드에 묶인다. 받은 것을 넣는 동안의 표시는 세지 않는다.
    for (int32 round = 1; round <= 3; ++round) {
        REQUIRE(sent.order.TryPushBack(round));
        REQUIRE(sent.tags.Add(round));
        auto held = net.server.registry.Resolve<ReplicatedLinks>(net.server.access, tied.Handle());
        REQUIRE(held);
        REQUIRE(
            net.server.registry.SetReference(net.server.access, tied.Handle(), links.target,
                                             round % 2 == 0 ? ObjectHandle{} : target.Handle()));
        REQUIRE(net.server.registry.AddReference(net.server.access, tied.Handle(), links.members,
                                                 target.Handle()));
        REQUIRE(net.server.registry.SetMapReference(net.server.access, tied.Handle(), links.named,
                                                    round, target.Handle()));
        net.Send();
        CHECK(!net.Counted());
    }

    ReplicatedInventory* copy = net.client.Get<ReplicatedInventory>(bagId);
    ReplicatedLinks* tie = net.client.Get<ReplicatedLinks>(tiedId);
    REQUIRE((copy != nullptr && tie != nullptr && copy->order.Size() == 3));
    REQUIRE((tie->members.Size() == 3 && net.logs.warnings == 0));
    REQUIRE(copy->order.TryPushBack(9));
    CHECK((net.Counted() && net.logs.warnings == 1));
    REQUIRE(copy->tags.Erase(1));
    CHECK((net.Counted() && net.logs.warnings == 2));

    ObjectRegistry& registry = net.client.registry;
    const ObjectAccessContext& access = net.client.host.access;
    const ObjectHandle object = tie->Handle();
    auto held = registry.Resolve<ReplicatedLinks>(access, object);
    REQUIRE(held);
    REQUIRE(registry.SetReference(access, object, tie->target, ObjectHandle{}));
    CHECK((net.Counted() && net.logs.warnings == 3));
    REQUIRE(
        registry.AddReference(access, object, tie->members, net.client.replication.Find(targetId)));
    CHECK((net.Counted() && net.logs.warnings == 4));
    REQUIRE(
        registry.SetReference(access, object, tie->hidden, net.client.replication.Find(targetId)));
    CHECK(!net.Counted());
}

// 레벨에 저장된 참조를 World가 채우는 것은 게임의 쓰기가 아니다.
TEST(NetClientWrites_SavedReferencesAreNotReported) {
    Guarded net;
    auto root = net.server.Make<ReplicatedWriter>();
    auto bag = net.server.Make<ReplicatedInventory>();
    const NetObjectId id = net.Add({.root = root.Handle()});
    const NetObjectId bagId = net.Add({.root = bag.Handle()});
    net.Send();
    ReplicatedWriter* copy = net.client.Get<ReplicatedWriter>(id);
    REQUIRE(copy != nullptr);
    const auto fill = [&](ObjectHandle object, const TypeSchema& type, StringView name) noexcept {
        for (const FieldSchema& field : type.fields) {
            if (StringView(field.name.Data(), field.name.Size()) == name) {
                net.client.host.savedField = field.id;
            }
        }

        net.client.host.savedObject = object;
    };
    fill(copy->Handle(), TypeOf<ReplicatedWriter>(), "speed");
    REQUIRE(copy->SetGold(9)); // 채우는 사이에 게임이 다른 필드를 썼다
    CHECK((net.Counted() && net.logs.warnings == 1));
    REQUIRE(copy->SetSpeed(9));
    CHECK((!net.Counted() && net.logs.warnings == 1));
    REQUIRE(copy->SetSpeed(10)); // 그 통지를 받은 게임이 다시 썼다
    CHECK((net.Counted() && net.logs.warnings == 2));

    // 받은 값을 쓰는 동안에 온 표시도 물어 간다. 남으면 게임의 다음 쓰기를 가린다.
    ReplicatedInventory* held = net.client.Get<ReplicatedInventory>(bagId);
    REQUIRE(held != nullptr);
    fill(held->Handle(), TypeOf<ReplicatedInventory>(), "order");
    REQUIRE(net.server.Get(bag).order.TryPushBack(20));
    net.Send();
    CHECK((!net.Counted() && held->order.Size() == 1));
    CHECK(net.client.host.savedObject.IsNull());
    REQUIRE(held->order.TryPushBack(21));
    CHECK(net.Counted());
}

// 연결을 채울지는 그 자리를 서버에서 받은 적이 있는지로 정한다(6.58절).
TEST(NetClientReceived_PathsFindTheirFields) {
    Guarded net;
    auto model = net.server.Make<ReplicatedModel>();
    auto place = net.server.Make<ReplicatedPlace>();
    auto references = net.server.Make<ReplicatedReferences>();
    const NetObjectId modelId = net.Add({.root = model.Handle()});
    const NetObjectId placeId = net.Add({.root = place.Handle()});
    const NetObjectId referencesId = net.Add({.root = references.Handle()});
    net.Send();
    const NetClientReplication& replication = net.client.replication;
    const auto has = [&](NetObjectId id, StringView text) noexcept {
        const ObjectHandle object = replication.Find(id);
        auto type = net.client.registry.AcquireType(net.client.host.access, object);
        CHECK(type);
        PropertyPathBuffer path;
        CHECK(ParsePropertyPath(type.Value(), text, path));
        return replication.HasReceived(id, object, path.View().steps);
    };

    // 원소와 struct의 멤버는 그것을 담은 필드의 것이다. 나눈 필드는 멤버마다 필드가 있다.
    for (const StringView path : {"health", "slots[1]", "lastHit", "lastHit.damage",
                                  "splitHit.damage", "splitHit.point", "partner"}) {
        CHECK(has(modelId, path));
    }

    for (const StringView path : {"target", "spot", "spot.parents", "spot.count"}) {
        CHECK(has(placeId, path));
    }

    CHECK((has(referencesId, "members") && has(referencesId, "named")));

    // 복제하지 않는 필드와 멤버, 이 연결이 받지 않는 필드(ammo는 소유자의 것이다)다.
    CHECK((!has(modelId, "local") && !has(modelId, "ammo")));
#if ROCKS_WITH_EDITOR_DATA
    CHECK((!has(modelId, "lastHit.note") && !has(modelId, "splitHit.note")));
#endif

    // 원소의 단계는 자리나 키를 함께 갖는다. 아직 없는 원소의 자리도 같은 필드다.
    const ObjectHandle copy = replication.Find(referencesId);
    auto type = net.client.registry.AcquireType(net.client.host.access, copy);
    REQUIRE(type);
    PropertyPathBuffer named;
    REQUIRE(ParsePropertyPath(type.Value(), "named", named));
    PathStep step = named.View().steps[0];
    step.selector = PathSelector::Key;
    CHECK(replication.HasReceived(referencesId, copy, Span<const PathStep>(&step, 1)));

    // 없는 멤버, 잘못 들어간 경로, 빈 경로, 다른 객체다.
    const PathStep beyond[] = {named.View().steps[0], PathStep{.fieldId = Guid{1, 2}}};
    CHECK(!replication.HasReceived(referencesId, copy, Span<const PathStep>(beyond)));
    CHECK(!replication.HasReceived(referencesId, copy, {}));
    CHECK(!replication.HasReceived(referencesId, replication.Find(modelId), named.View().steps));
    CHECK(!replication.HasReceived(NetObjectId{}, copy, named.View().steps));
}

// 예측하는 필드는 조종하는 쪽이 쓴다.
TEST(NetClientWrites_PredictedFieldsBelongToTheClient) {
    Guarded net;
    auto root = net.server.Make<ReplicatedModel>();
    const NetObjectId id = net.Add({.root = root.Handle()});
    net.Send();
    ReplicatedModel* copy = net.client.Get<ReplicatedModel>(id);
    REQUIRE(copy != nullptr);
    const auto mark = [&](StringView field) noexcept {
        REQUIRE(net.client.registry.MarkNetDirty(net.client.host.access, copy->Handle(),
                                                 net.server.FieldId(root.Handle(), field)));
    };
    copy->velocity = Vec3d(3.0, 0.0, 0.0);
    mark("velocity");
    CHECK((!net.Counted() && net.logs.warnings == 0));
    copy->health = 12;
    mark("health");
    CHECK((net.Counted() && net.logs.warnings == 1));
}

// 없애거나 놓은 객체는 이쪽의 것이다. 켠 것이 남으면 감시를 떼지 못한다.
TEST(NetClientWrites_StopWhenTheObjectLeaves) {
    enum class Way : uint8 {
        Destroyed,
        OutOfScope,
        Released,
        PartRemoved,
        LostHere,
        Cleared,
    };
    for (const Way way : {Way::Destroyed, Way::OutOfScope, Way::Released, Way::PartRemoved,
                          Way::LostHere, Way::Cleared}) {
        Guarded net;
        auto root = net.server.Make<ReplicatedWriter>();
        auto base = net.server.Make<ReplicatedWriter>();
        auto added = net.server.Make<ReplicatedWriter>();
        const NetBasePart parts[] = {{.object = base.Handle()}};
        const NetObjectId id = net.Add({.root = root.Handle(),
                                        .subobjects = parts,
                                        .filter = NetObjectFilter::OwnerOnly,
                                        .owner = net.connection});
        REQUIRE(net.server.replication.AddSubobject(id, added.Handle(), net.server.context));
        net.Send();
        ReplicatedWriter* copy = net.client.Get<ReplicatedWriter>(id);
        ReplicatedWriter* part = net.client.Get<ReplicatedWriter>(id, 2);
        REQUIRE((copy != nullptr && part != nullptr && net.Watched() == 3));
        const ObjectHandle object = copy->Handle();
        const ObjectHandle partObject = part->Handle();
        switch (way) {
        case Way::Destroyed:
            net.server.replication.Unregister(id);
            break;
        case Way::OutOfScope:
            REQUIRE(net.server.replication.SetOwner(id, 0));
            break;
        case Way::Released:
            net.server.replication.StopReplication(id, net.server.context);
            break;
        case Way::PartRemoved:
            REQUIRE(net.server.replication.RemoveSubobject(added.Handle()));
            break;
        case Way::LostHere:
            net.client.host.Lose(object);
            CHECK(net.Watched() == 0); // Registry가 회수하며 껐다
            REQUIRE(net.server.Get(root).SetSpeed(8));
            break;
        case Way::Cleared:
            net.client.replication.Clear(net.client.context);
            break;
        }

        if (way != Way::Cleared) {
            for (uint32 round = 0; round < 3; ++round) {
                net.Send();
            }
        }

        const bool partOnly = way == Way::PartRemoved;
        CHECK(net.Watched() == (partOnly ? 2u : 0u));
        CHECK(net.client.registry.IsNetDirtyWatched(object) == partOnly);
        CHECK(!net.client.registry.IsNetDirtyWatched(partObject));
        CHECK(net.client.host.IsDetached(object) == (way == Way::Released));
        if (way == Way::Released) {
            REQUIRE(copy->SetSpeed(70) && part->SetSpeed(70));
        }

        CHECK((net.Writes() == 0 && net.logs.warnings == 0));
        // 같은 번호나 슬롯에 새로 온 것은 다시 본다.
        if (way == Way::Destroyed) {
            auto next = net.server.Make<ReplicatedWriter>();
            const NetObjectId again = net.Add({.root = next.Handle()});
            net.Send();
            REQUIRE(net.client.Get<ReplicatedWriter>(again)->SetSpeed(1));
            CHECK((net.Writes() == 1 && net.logs.warnings == 1));
        }
    }
}

// 시작하지 못한 것은 보지 않는다. 시작하는 동안 덮은 첫 값은 다른 경고가 다룬다.
TEST(NetClientWrites_CountOnlyAfterTheStart) {
    ReplicationTypes types;
    LogCounter logs(types.allocator);
    ApplyRig rig(types, nullptr, {}, {.warnClientWrites = true});
    const auto writes = [&rig]() noexcept { return rig.client.stats.Total(StatReplClientWrites); };
    const auto watched = [&rig]() noexcept {
        return rig.client.registry.Stats().netWatchedObjects;
    };
    const NetObjectId id = rig.Add();
    REQUIRE(rig.Server(id).SetPower(3));
    rig.onEvent = ApplyRig::Hook::CreateLambda([&rig](const ApplyEvent& event) noexcept {
        if (event.Is("spawn", 1) || event.Is("finish", 1)) {
            REQUIRE(rig.Client(1)->SetPower(8));
        }
    });
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK((rig.Client(1)->power == 3 && writes() == 0 && watched() == 1));

    // 통지를 받은 코드가 쓰는 것은 이쪽 코드의 쓰기다.
    const uint32 before = logs.warnings;
    rig.onEvent = ApplyRig::Hook::CreateLambda([&rig](const ApplyEvent& event) noexcept {
        if (event.Is("On.power", 1)) {
            REQUIRE(rig.Client(1)->SetCharge(5));
        }
    });
    REQUIRE(rig.Server(id).SetPower(4));
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK((writes() == 1 && logs.warnings == before + 1));

    // 시작하지 못한 부분과 객체다.
    rig.onEvent = ApplyRig::Hook();
    rig.client.host.finishSubobjectError = ErrorCode::InvalidArgument;
    (void)rig.AddPart(id);
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(watched() == 1);
    rig.client.host.finishError = ErrorCode::InvalidArgument;
    (void)rig.Add(2);
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK((watched() == 1 && writes() == 1));

    // 시작하지 못한 기본 부분은 빼고 본다.
    rig.client.host.finishError = ErrorCode::None;
    rig.client.host.lost.Set(1);
    (void)rig.Add(2);
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(watched() == 3);
}

// Registry를 보는 것은 하나뿐이다. 서버가 쓰는 것을 밀어내지 않는다.
TEST(NetClientWrites_LeaveAnExistingWatcherAlone) {
    Guarded net;
    ObjectRegistry& registry = net.client.registry;
    const ObjectAccessContext& access = net.client.host.access;
    const auto open = [&]() noexcept {
        auto made = UniquePtr<NetClientReplication>::TryMake(
            net.types.allocator, registry, access, net.client.host, net.types.table,
            NetClientReplicationDesc{.warnClientWrites = true});
        CHECK(made);
        return Move(made.Value());
    };

    // net.client가 이미 보고 있다.
    CHECK(registry.HasNetDirtySink());
    {
        const auto late = open();
        CHECK(net.logs.warnings == 1);
        CHECK(net.text.Contains("something else already watches", StringComparison::CaseSensitive));
    }

    CHECK(registry.HasNetDirtySink());

    // 볼 객체가 없는 동안 다른 것이 걸리면 감시가 떨어진다. 받기는 그대로다.
    OtherSink other;
    REQUIRE(registry.SetNetDirtySink(access, &other));
    auto root = net.server.Make<ReplicatedWriter>();
    const NetObjectId id = net.Add({.root = root.Handle()});
    REQUIRE(net.server.Get(root).SetSpeed(2));
    net.Send();
    ReplicatedWriter* copy = net.client.Get<ReplicatedWriter>(id);
    REQUIRE((copy != nullptr && copy->speed == 2 && net.Watched() == 0));
    REQUIRE(copy->SetSpeed(3));
    CHECK((net.Writes() == 0 && other.marks == 0));
    net.server.replication.Unregister(id);
    net.Send();
    REQUIRE(registry.SetNetDirtySink(access, nullptr));

    // 비켜 주면 다시 걸 수 있고, 없어지며 뗀다.
    {
        const auto next = open();
        CHECK((registry.HasNetDirtySink() && net.logs.warnings == 1));
    }

    CHECK(!registry.HasNetDirtySink());
}

// 핫 리로드로 타입이 바뀌어도 필드를 지금 타입에서 찾는다.
TEST(NetClientWrites_FollowReplacedTypes) {
    Guarded net;
    auto root = net.server.Make<ReplicatedWriterChild>();
    const NetObjectId id = net.Add({.root = root.Handle()});
    net.Send();
    ReplicatedWriterChild* copy = net.client.Get<ReplicatedWriterChild>(id);
    REQUIRE(copy != nullptr);
    REQUIRE(net.types.types.RegisterRevision(net.types.childToken,
                                             GeneratedType<ReplicatedWriterChild>::Schema(),
                                             GeneratedType<ReplicatedWriterChild>::Ops()));
    auto next = net.types.types.Acquire(TypeIdOf<ReplicatedWriterChild>());
    REQUIRE(next);
    REQUIRE(
        net.client.registry.ReplaceRevision(net.client.host.access, copy->Handle(), next.Value()));
    copy->AddBonus(3);
    CHECK((net.Counted() && net.logs.warnings == 1));
    CHECK(net.text.Contains("This client wrote bonus of a ", StringComparison::CaseSensitive));
}

// NetApply_OneFrameGoesInOrder와 같은 frame을 기록의 줄로 본다.
TEST(NetApplyLog_FollowsTheOrderOfTheFrame) {
    ReplicationTypes types;
    String text(types.allocator);
    LogCounter logs(types.allocator, &text);
    ApplyRig rig(types);
    const NetObjectId gone = rig.Add();
    const NetObjectId kept = rig.Add();
    CHECK((rig.Exchange() == ErrorCode::None && text.IsEmpty())); // 켜지 않았다

    rig.client.replication.SetApplyLog(true);
    rig.server.replication.Unregister(gone);
    const NetObjectId made = rig.Add();
    REQUIRE(rig.Server(kept).SetPower(5));
    REQUIRE(rig.Server(kept).SetCharge(7));
    rig.Server(kept).leader = WeakObjectRef<Object>(rig.ServerHandle(made));
    rig.server.Mark(rig.ServerHandle(kept), "leader");
    REQUIRE(rig.server.replication.SetOwner(kept, rig.connection));
    REQUIRE(rig.Server(made).SetPower(3));
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK((gone.Index() == 1 && kept.Index() == 2 && made.Index() == 3));
    const StringView steps[] = {"apply 2: removed #1.0 (destroyed)\n",
                                "apply 2: created #3.0 ",
                                "apply 2: wrote #2.0 part 0: power, charge, leader\n",
                                "apply 2: role #2.0: Observing, owned\n",
                                "apply 2: finished #3.0\n",
                                "apply 2: told #3.0 part 0: power\n",
                                "apply 2: told #2.0 part 0: power\n",
                                "apply 2: told #2.0 part 0: charge\n",
                                "apply 2: told #2.0 part 0: leader\n",
                                "apply 2: told #2.0: role\n"};
    CHECK(GoesInOrder(text.View(), steps));
    const StringView fresh[] = {"apply 2: created #3.0 ",
                                "apply 2: wrote #3.0 part 0: ", "apply 2: role #2.0"};
    CHECK(GoesInOrder(text.View(), fresh));
    CHECK((LinesIn(text.View()) == 11 && logs.warnings == 0 && logs.errors == 0));

    // 할 일이 없는 묶음은 줄이 없다.
    text.Clear();
    CHECK(rig.client.replication.ApplyPending(rig.client.context, 0) == 0);
    CHECK((rig.Exchange() == ErrorCode::None && text.IsEmpty()));

    // 끄면 남기지 않는다.
    rig.client.replication.SetApplyLog(false);
    REQUIRE(rig.Server(kept).SetPower(6));
    CHECK((rig.Exchange() == ErrorCode::None && text.IsEmpty()));
}

// 부분을 만들고 끝내고 없애는 것, 놓는 것, 비우는 것이다.
TEST(NetApplyLog_NamesPartsAndEndings) {
    ReplicationTypes types;
    String text(types.allocator);
    LogCounter logs(types.allocator, &text);
    ApplyRig rig(types);
    rig.client.replication.SetApplyLog(true);
    const NetObjectId id = rig.Add();
    const NetObjectId last = rig.Add();
    ApplyRig::Listener& part = rig.AddPart(id);
    REQUIRE(part.SetPower(2));
    CHECK(rig.Exchange() == ErrorCode::None);
    const StringView started[] = {
        "apply 1: created #1.0 part 1 ", "apply 1: wrote #1.0 part 1: ", "apply 1: finished #1.0\n",
        "apply 1: finished #1.0 part 1\n", "apply 1: told #1.0 part 1: power\n"};
    CHECK(GoesInOrder(text.View(), started));

    text.Clear();
    REQUIRE(rig.server.replication.RemoveSubobject(part.Handle()));
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(GoesInOrder(text.View(), {"apply 2: removed #1.0 part 1\n"}));

    // 마지막 값을 알린 뒤에 놓는다.
    text.Clear();
    REQUIRE(rig.Server(id).SetCharge(3));
    rig.server.replication.StopReplication(id, rig.server.context);
    for (uint32 round = 0; round < 3; ++round) {
        CHECK(rig.Exchange() == ErrorCode::None);
    }

    CHECK(GoesInOrder(text.View(), {": wrote #1.0 part 0: charge\n", ": told #1.0 part 0: charge\n",
                                    ": released #1.0\n"}));
    text.Clear();
    rig.client.replication.Clear(rig.client.context);
    CHECK(text.View() == "apply pending: removed #2.0 (reset)\n");
    CHECK((last.Index() == 2 && logs.warnings == 0 && logs.errors == 0));
}

// 기다리는 객체가 수신 단계마다 줄을 남기지 않는다. 한 일만 남는다.
TEST(NetApplyLog_WaitingIsQuiet) {
    ReplicationTypes types;
    String text(types.allocator);
    LogCounter logs(types.allocator, &text);
    ApplyRig rig(types);
    const auto apply = [&rig]() noexcept {
        return rig.client.replication.ApplyPending(rig.client.context, 0);
    };
    rig.client.replication.SetApplyLog(true);
    const NetObjectId id = rig.Add();
    (void)rig.AddPart(id);
    rig.client.host.subobjectError = ErrorCode::OutOfMemory;
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(GoesInOrder(text.View(), {"apply 1: created #1.0 "}));
    CHECK(!text.Contains("finished", StringComparison::CaseSensitive));
    text.Clear();
    for (uint32 round = 0; round < 3; ++round) {
        CHECK((apply() == 1 && text.IsEmpty()));
    }

    rig.client.host.subobjectError = ErrorCode::None;
    CHECK(apply() == 0);
    CHECK(GoesInOrder(text.View(),
                      {"apply pending: created #1.0 part 1 ", "apply pending: finished #1.0\n",
                       "apply pending: finished #1.0 part 1\n"}));

    // 저장하는 동안에는 쓰지 못한다. 받은 때 한 번 적고, 다 쓴 때 적는다.
    text.Clear();
    auto pin = rig.client.registry.PinForEncode(rig.client.host.access, rig.ClientHandle(1));
    REQUIRE(pin);
    REQUIRE(rig.Server(id).SetCharge(6));
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(text.View() == "apply 2: still has to write #1.0 part 0: charge\n");
    text.Clear();
    for (uint32 round = 0; round < 3; ++round) {
        CHECK((apply() == 1 && text.IsEmpty()));
    }

    pin.Value().Reset();
    CHECK(apply() == 0);
    CHECK(text.View() == "apply pending: wrote #1.0 part 0: charge\n"
                         "apply pending: told #1.0 part 0: charge\n");
    CHECK((logs.warnings == 0 && logs.errors == 0));
}

// 시작하지 못한 객체는 포기한 것으로 남는다.
TEST(NetApplyLog_TellsWhatWasGivenUp) {
    ReplicationTypes types;
    String text(types.allocator);
    LogCounter logs(types.allocator, &text);
    ApplyRig rig(types);
    rig.client.replication.SetApplyLog(true);
    (void)rig.Add();
    rig.client.host.finishError = ErrorCode::InvalidArgument;
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(GoesInOrder(text.View(), {"apply 1: created #1.0 ", "apply 1: gave up #1.0\n"}));
    CHECK((!text.Contains("finished", StringComparison::CaseSensitive) && logs.errors == 1));
}

// 이쪽 코드가 없앤 객체에 온 새 부분은 붙일 곳이 없다. 말없이 버리지 않는다.
TEST(NetApplyLog_TellsWhenAPartHasNoObject) {
    ReplicationTypes types;
    String text(types.allocator);
    LogCounter logs(types.allocator, &text);
    ApplyRig rig(types);
    const NetObjectId id = rig.Add();
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.client.host.Lose(rig.ClientHandle(1));
    (void)rig.AddPart(id);
    rig.client.replication.SetApplyLog(true);
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(GoesInOrder(text.View(), {"apply 2: gave up #1.0 part 1\n"}));
    CHECK(!text.Contains("created", StringComparison::CaseSensitive));
    text.Clear();
    CHECK(rig.client.replication.ApplyPending(rig.client.context, 0) == 0);
    CHECK(text.IsEmpty());
}

} // namespace net_client_diagnostics_tests_file
} // namespace rocks::net::test
