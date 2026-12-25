#include "NetReplicationTestSupport.h"

#include <TestSupport/NFailAllocator.h>
#include <Base/InitializerList.h>
#include <NetBase/NetMemory.h>
#include <Object/FieldNotifications.h>

// 강한 참조와 Registry 컨테이너가 연결을 지나는 시험이다(Docs/Design/GameNetworking 6.17절). 상태와
// wire는 약한 참조와 같으므로(NetReferenceTests) 여기서는 받는 쪽이 객체에 쓰는 길을 본다.
namespace rocks::net::test {
namespace net_strong_reference_tests_file {

using namespace reflection_fixture;

constexpr usize WriterCount = 4;
constexpr usize WholePacket = 1200;

struct Rig {
    explicit Rig(Allocator* objects = nullptr) noexcept
        : server(types), client(types, {}, objects) {
        auto added = server.replication.AddConnection(0);
        REQUIRE(added);
        connection = added.Value();
        root = server.Make<ReplicatedLinks>();
        for (RootRef<ReplicatedWriter>& writer : writers) {
            writer = server.Make<ReplicatedWriter>();
        }
    }

    NetObjectId Register(ObjectHandle object,
                         NetObjectFilter filter = NetObjectFilter::Always) noexcept {
        auto registered =
            server.replication.Register({.root = object, .filter = filter}, server.context);
        CHECK(registered);
        return registered ? registered.Value() : NetObjectId{};
    }

    void RegisterAll(NetObjectFilter filter = NetObjectFilter::Always) noexcept {
        for (usize index = 0; index < WriterCount; ++index) {
            ids[index] = Register(writers[index].Handle(), filter);
        }

        id = Register(root.Handle());
    }

    ObjectHandle Writer(usize index) const noexcept {
        return writers[index].Handle();
    }

    ReplicatedLinks& Links() noexcept {
        return server.Get(root);
    }

    // Registry의 컨테이너를 바꾸는 동안 쥔다.
    Borrow<ReplicatedLinks> Hold() noexcept {
        auto held = server.registry.Resolve<ReplicatedLinks>(server.access, root.Handle());
        CHECK(held);
        return Move(held.Value());
    }

    ReplicatedLinks* Copy() noexcept {
        return client.Get<ReplicatedLinks>(id);
    }

    void Set(ObjectRef<ReplicatedWriter>& field, ObjectHandle to) noexcept {
        CHECK(server.registry.SetReference(server.access, root.Handle(), field, to));
    }

    template <usize N>
    void SetMembers(const ObjectHandle (&to)[N]) noexcept {
        SetMembers(Span<const ObjectHandle>(to));
    }

    void SetMembers(Span<const ObjectHandle> to) noexcept {
        const auto held = Hold();
        CHECK(server.registry.AssignReferences(server.access, root.Handle(), Links().members, to));
    }

    void SetNamed(int32 key, ObjectHandle to) noexcept {
        const auto held = Hold();
        CHECK(
            server.registry.SetMapReference(server.access, root.Handle(), Links().named, key, to));
    }

    void EraseNamed(int32 key) noexcept {
        const auto held = Hold();
        CHECK(server.registry.EraseMapReference(server.access, root.Handle(), Links().named, key));
    }

    void RemoveFirstSlot() noexcept {
        const auto held = Hold();
        CHECK(server.registry.RemoveElementAt(server.access, root.Handle(), Links().slots, 0));
    }

    void AddSlot(ObjectHandle to, int32 count) noexcept {
        const auto held = Hold();
        ReplicatedLinks& links = Links();
        CHECK(server.registry.AddElement(server.access, root.Handle(), links.slots));
        const usize last = links.slots.Size() - 1;
        CHECK(server.registry.SetElementReference(server.access, root.Handle(), links.slots, last,
                                                  links.slots[last].item, to));
        links.slots[last].count = count;
        server.Mark(root.Handle(), "slots");
    }

    // 모든 모양에 대상을 하나 이상 넣는다.
    void Fill() noexcept {
        ReplicatedLinks& links = Links();
        Set(links.target, Writer(0));
        SetMembers({Writer(1), ObjectHandle{}, Writer(2), Writer(1)});
        SetNamed(7, Writer(3));
        SetNamed(-2, Writer(0));
        AddSlot(Writer(2), 5);
        AddSlot(ObjectHandle{}, 6);
        AddSlot(Writer(3), 7);
        Set(links.pair[1], Writer(1));
        Set(links.spare.item, Writer(2));
        links.spare.count = 9;
        server.Mark(root.Handle(), "spare");
    }

    usize Exchange() noexcept {
        server.Pass();
        return Deliver(server, client, connection, WholePacket);
    }

    // 이쪽의 대상에 해당하는 받는 쪽의 객체다. 없으면 null이다.
    ObjectHandle Expected(ObjectHandle mine) noexcept {
        return client.replication.Find(server.replication.FindReference(mine));
    }

    bool IsSame() noexcept {
        const ReplicatedLinks& links = Links();
        const ReplicatedLinks* copy = Copy();
        if (copy == nullptr || copy->members.Size() != links.members.Size() ||
            copy->named.Count() != links.named.Count() ||
            copy->slots.Size() != links.slots.Size()) {
            return false;
        }

        const auto same = [&](ObjectHandle mine, ObjectHandle theirs) noexcept {
            return Expected(mine) == theirs;
        };
        bool all = same(links.target.Handle(), copy->target.Handle()) &&
                   same(links.pair[0].Handle(), copy->pair[0].Handle()) &&
                   same(links.pair[1].Handle(), copy->pair[1].Handle()) &&
                   same(links.spare.item.Handle(), copy->spare.item.Handle()) &&
                   links.spare.count == copy->spare.count;
        for (usize index = 0; index < links.members.Size(); ++index) {
            all = all && same(links.members[index], copy->members[index]);
        }

        for (const auto& entry : links.named.View()) {
            const ObjectHandle* theirs = copy->named.Find(entry.key);
            all = all && theirs != nullptr && same(entry.value, *theirs);
        }

        for (usize index = 0; index < links.slots.Size(); ++index) {
            all = all && same(links.slots[index].item.Handle(), copy->slots[index].item.Handle()) &&
                  links.slots[index].count == copy->slots[index].count;
        }

        return all;
    }

    ReplicationTypes types;
    ServerSide server;
    ClientSide client;
    uint32 connection = 0;
    RootRef<ReplicatedLinks> root;
    RootRef<ReplicatedWriter> writers[WriterCount];
    NetObjectId ids[WriterCount];
    NetObjectId id{};
};

TEST(NetStrongReference_EveryShapeFollows) {
    Rig rig;
    rig.Fill();
    rig.RegisterAll();
    (void)rig.Exchange();
    REQUIRE(rig.Copy() != nullptr);
    CHECK(rig.IsSame());
    ReplicatedLinks& copy = *rig.Copy();
    CHECK((!copy.target.Handle().IsNull() && !copy.pair[1].Handle().IsNull()));
    CHECK((copy.members.Size() == 4 && copy.members[1].IsNull() && !copy.members[3].IsNull()));

    // 줄고, 순서가 바뀌고, 키가 바뀐다. StructRefArray의 남는 원소는 자리를 지킨다.
    const ReplicatedSlot* const first = &copy.slots[0];
    ReplicatedLinks& links = rig.Links();
    rig.Set(links.target, ObjectHandle{});
    rig.SetMembers({rig.Writer(2), rig.Writer(1)});
    rig.EraseNamed(7);
    rig.SetNamed(-2, rig.Writer(1));
    rig.SetNamed(3, rig.Writer(2));
    rig.RemoveFirstSlot();
    rig.RemoveFirstSlot();
    rig.Set(links.pair[0], rig.Writer(3));
    rig.Set(links.pair[1], ObjectHandle{});
    rig.Set(links.spare.item, rig.Writer(0));
    (void)rig.Exchange();
    CHECK(rig.IsSame());
    CHECK((copy.slots.Size() == 1 && &copy.slots[0] == first && copy.slots[0].count == 7));
    CHECK(copy.named.Find(7) == nullptr);

    // 모두 비운다.
    rig.SetMembers(Span<const ObjectHandle>());
    for (const int32 key : {-2, 3}) {
        rig.EraseNamed(key);
    }

    rig.RemoveFirstSlot();
    (void)rig.Exchange();
    CHECK(rig.IsSame());
    CHECK((copy.members.IsEmpty() && copy.named.Count() == 0 && copy.slots.IsEmpty()));
    CHECK(rig.client.stats.Total(StatReplApplyRejected) == 0);
}

TEST(NetStrongReference_TargetsMayComeLaterAndLeave) {
    Rig rig;
    rig.Fill();
    rig.RegisterAll(NetObjectFilter::OwnerOnly);
    (void)rig.Exchange();
    REQUIRE(rig.Copy() != nullptr);
    // 대상이 없어도 원소의 수와 다른 값은 온다.
    CHECK((rig.IsSame() && rig.Copy()->members.Size() == 4 && rig.Copy()->slots[2].count == 7));
    CHECK(rig.client.replication.UnresolvedReferences() != 0);
    for (uint32 round = 0; round < 2; ++round) {
        for (const NetObjectId writer : rig.ids) {
            REQUIRE(rig.server.replication.SetOwner(writer, rig.connection));
            (void)rig.Exchange();
            CHECK(rig.IsSame());
        }

        CHECK(rig.client.replication.UnresolvedReferences() == 0);
        CHECK(!rig.Copy()->target.Handle().IsNull());
        const uint64 live = rig.client.registry.Stats().liveObjects;
        for (const NetObjectId writer : rig.ids) {
            REQUIRE(rig.server.replication.SetOwner(writer, 0));
            (void)rig.Exchange();
            CHECK(rig.IsSame());
        }

        // 강한 참조가 남아 있으면 없앤 대상이 회수되지 않는다.
        REQUIRE(rig.client.registry.Collect(rig.client.host.access));
        CHECK(rig.client.registry.Stats().liveObjects == live - WriterCount);
    }

    // 게임이 먼저 없앤 대상을 다시 쓰면 null이다.
    REQUIRE(rig.server.replication.SetOwner(rig.ids[0], rig.connection));
    (void)rig.Exchange();
    const ObjectHandle lost = rig.client.replication.Find(rig.ids[0]);
    REQUIRE(rig.client.registry.RequestDestroy(rig.client.host.access, lost));
    rig.client.host.Lose(lost);
    for (const ObjectHandle to : {ObjectHandle{}, rig.Writer(0)}) {
        rig.Set(rig.Links().target, to);
        (void)rig.Exchange();
        CHECK(rig.Copy()->target.Handle().IsNull());
    }

    CHECK(rig.client.stats.Total(StatReplApplyRejected) == 0);
}

// 받은 참조만으로 대상이 살아 있다. handle을 그냥 덮어썼다면 회수된다.
TEST(NetStrongReference_WrittenReferencesKeepTargetsAlive) {
    Rig rig;
    rig.Fill();
    rig.RegisterAll();
    (void)rig.Exchange();
    REQUIRE(rig.Copy() != nullptr);
    ObjectRegistry& registry = rig.client.registry;
    const ObjectAccessContext& access = rig.client.host.access;
    REQUIRE(registry.Collect(access));
    for (const NetObjectId writer : rig.ids) {
        rig.client.host.Lose(rig.client.replication.Find(writer)); // 뿌리만 놓는다
    }

    REQUIRE(registry.Collect(access));
    CHECK(rig.IsSame());
    for (const NetObjectId writer : rig.ids) {
        CHECK(registry.Resolve<ReplicatedWriter>(access, rig.client.replication.Find(writer)));
    }
}

// 스키마가 기대하는 타입이 아닌 대상은 없는 것으로 친다. 다른 원소는 그대로 온다.
TEST(NetStrongReference_WrongTypesBecomeNull) {
    Rig rig;
    rig.RegisterAll();
    auto model = rig.server.Make<ReplicatedModel>();
    (void)rig.Register(model.Handle());
    rig.SetMembers({rig.Writer(0), rig.Writer(1), rig.Writer(2)});
    ReplicatedLinks& links = rig.Links();
    (void)rig.Exchange();
    CHECK(rig.IsSame());
    // 검사하는 쓰기로는 만들 수 없는 값이다. 변조한 상대를 흉내 낸다.
    const ObjectHandle wrong = model.Handle();
    platform::MemoryCopy(static_cast<void*>(&links.target), &wrong, sizeof(wrong));
    platform::MemoryCopy(const_cast<ObjectHandle*>(&links.members.View()[1]), &wrong,
                         sizeof(wrong));
    rig.server.Mark(rig.root.Handle(), "target");
    rig.server.Mark(rig.root.Handle(), "members");
    (void)rig.Exchange();
    const ReplicatedLinks& copy = *rig.Copy();
    CHECK((copy.target.Handle().IsNull() && copy.members.Size() == 3 && copy.members[1].IsNull()));
    CHECK((copy.members[0] == rig.client.replication.Find(rig.ids[0]) &&
           copy.members[2] == rig.client.replication.Find(rig.ids[2])));
    CHECK(rig.client.stats.Total(StatReplApplyRejected) == 2);
    CHECK(rig.client.replication.ApplyPending(rig.client.context, 0) == 0);

    // 서버의 GC가 엉뚱한 참조를 따라가지 않게 되돌린다.
    const ObjectHandle right = rig.Writer(1);
    platform::MemoryCopy(static_cast<void*>(&links.target), &right, sizeof(right));
    platform::MemoryCopy(const_cast<ObjectHandle*>(&links.members.View()[1]), &right,
                         sizeof(right));
    rig.server.Mark(rig.root.Handle(), "target");
    rig.server.Mark(rig.root.Handle(), "members");
    (void)rig.Exchange();
    CHECK(rig.IsSame());
}

// 모르는 클래스가 키인 원소만 빠진다.
TEST(NetStrongReference_RejectedClassKeysLeaveTheRest) {
    Rig rig;
    const TypeId known[] = {TypeIdOf<ReplicatedModel>(), TypeIdOf<ReplicatedModelChild>()};
    const TypeId unknown[] = {Guid{1, 5}, TypeIdOf<ReplicatedWriter>()};
    const auto set = [&](TypeId key, usize writer) noexcept {
        const auto held = rig.Hold();
        CHECK(rig.server.registry.SetMapReference(
            rig.server.access, rig.root.Handle(), rig.Links().byKind,
            ClassRef<ReplicatedModel>(key), rig.Writer(writer)));
    };
    set(unknown[0], 0);
    set(known[0], 1);
    set(unknown[1], 2);
    set(known[1], 3);
    rig.RegisterAll();
    (void)rig.Exchange();
    const ReplicatedLinks* copy = rig.Copy();
    REQUIRE((copy != nullptr && copy->byKind.Count() == 2));
    for (usize index = 0; index < 2; ++index) {
        const ObjectHandle* found = copy->byKind.Find(ClassRef<ReplicatedModel>(known[index]));
        CHECK((found != nullptr && *found == rig.Expected(rig.Writer(index * 2 + 1))));
    }

    CHECK(rig.client.stats.Total(StatReplApplyRejected) == 2);
    CHECK(rig.client.replication.UnresolvedReferences() == 0);
    // 대상이 떠나도 남은 것은 그대로 따라간다.
    rig.server.replication.Unregister(rig.ids[1]);
    (void)rig.Exchange();
    const ObjectHandle* left = copy->byKind.Find(ClassRef<ReplicatedModel>(known[0]));
    CHECK((copy->byKind.Count() == 2 && left != nullptr && left->IsNull()));
}

// 저장하는 동안에는 참조를 쓸 수 없다. 버리지 않고 나중에 다시 쓴다.
TEST(NetStrongReference_BusyObjectsAreWrittenLater) {
    Rig rig;
    rig.RegisterAll();
    (void)rig.Exchange();
    REQUIRE(rig.Copy() != nullptr);
    rig.Fill();
    rig.server.Pass();
    {
        auto pin = rig.client.registry.PinForEncode(rig.client.host.access,
                                                    rig.client.replication.Find(rig.id));
        REQUIRE(pin);
        (void)Deliver(rig.server, rig.client, rig.connection, WholePacket);
        CHECK((rig.Copy()->target.Handle().IsNull() && rig.Copy()->members.IsEmpty()));
        CHECK(rig.client.replication.ApplyPending(rig.client.context, 0) == 1);
        CHECK(rig.client.stats.Total(StatReplApplyRetry) >= 2);
    }

    // 직접 부를 때에도 통지는 다 쓴 뒤에 간다.
    uint32 notices = 0;
    bool whole = true;
    REQUIRE(rig.client.registry.TrySubscribeAll(
        rig.client.host.access, rig.client.replication.Find(rig.id),
        FieldChangeDelegate::CreateLambda([&](ObjectHandle, Guid) noexcept {
            ++notices;
            whole = whole && rig.IsSame();
        })));
    CHECK(rig.client.replication.ApplyPending(rig.client.context, 0) == 0);
    CHECK((notices != 0 && whole && rig.IsSame()));
    CHECK(rig.client.stats.Total(StatReplApplyRejected) == 0);
}

// 저장하는 쪽이 읽고 있는 문자열을 받은 값이 놓아 버리면 안 된다. 강한 참조가 아닌 필드도 기다린다.
TEST(NetStrongReference_PinnedObjectsKeepEveryField) {
    Rig rig;
    auto model = rig.server.Make<ReplicatedModel>();
    REQUIRE(rig.server.Get(model).title.TryAssign("Before the save, a long title"));
    const NetObjectId id = rig.Register(model.Handle());
    (void)rig.Exchange();
    const ReplicatedModel* copy = rig.client.Get<ReplicatedModel>(id);
    REQUIRE(copy != nullptr);
    const ObjectHandle object = rig.client.replication.Find(id);
    REQUIRE(rig.server.Get(model).title.TryAssign("After the save, another title"));
    rig.server.Get(model).health = 7;
    rig.server.Mark(model.Handle(), "title");
    rig.server.Mark(model.Handle(), "health");
    ObjectRegistry& registry = rig.client.registry;
    const ObjectAccessContext& access = rig.client.host.access;
    const auto before = registry.MutationStamp(access, object);
    REQUIRE(before);
    {
        auto pin = registry.PinForEncode(access, object);
        REQUIRE(pin);
        const uint8* const bytes = reinterpret_cast<const uint8*>(copy->title.View().Data());
        (void)rig.Exchange();
        CHECK(copy->title.View() == StringView("Before the save, a long title"));
        CHECK(reinterpret_cast<const uint8*>(copy->title.View().Data()) == bytes);
        CHECK(copy->health == 100);
        CHECK(rig.client.replication.ApplyPending(rig.client.context, 0) == 1);
        CHECK(registry.MutationStamp(access, object).Value() == before.Value());
    }

    CHECK(rig.client.replication.ApplyPending(rig.client.context, 0) == 0);
    CHECK((copy->title.View() == StringView("After the save, another title") && copy->health == 7));
    // 저장해 둔 것이 낡았음을 이 표지로 안다.
    CHECK(registry.MutationStamp(access, object).Value() != before.Value());
    CHECK(rig.client.stats.Total(StatReplApplyDropped) == 0);
}

TEST(NetStrongReference_AllocationFailuresRecover) {
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    uint32 retried = 0;
    // 객체의 메모리와 복제의 메모리다.
    for (const bool objects : {true, false}) {
        bool failed = true;
        for (uint32 attempt = 1; failed; ++attempt) {
            SystemAllocator network;
            rocks::test::NFailAllocator failingNetwork(network);
            ScopedNetAllocatorOverride scope(failingNetwork);
            rocks::test::NFailAllocator& chosen = objects ? failing : failingNetwork;
            Rig rig(&failing);
            rig.RegisterAll();
            (void)rig.Exchange();
            REQUIRE(rig.Copy() != nullptr);
            rig.Fill();
            rig.server.Pass();
            TestPacket packet;
            WritePacket(rig.server, rig.connection, packet, WholePacket);
            REQUIRE((packet.bytes != 0 && !packet.more));
            chosen.FailOnAttempt(attempt);
            const ErrorCode error = ReadPacket(rig.client, packet.Body());
            failed = chosen.Attempts() >= attempt;
            chosen.DisableFailure();
            CHECK((error == ErrorCode::None || error == ErrorCode::OutOfMemory));
            Resolve(rig.server, rig.connection, packet, error == ErrorCode::None);
            const double waiting = rig.client.stats.Total(StatReplApplyRetry);
            retried += waiting > 0.0 ? 1 : 0;
            CHECK(rig.client.replication.ApplyPending(rig.client.context, 0) == 0);
            (void)Deliver(rig.server, rig.client, rig.connection, WholePacket);
            CHECK(rig.IsSame());
            CHECK(rig.client.stats.Total(StatReplApplyRejected) == 0);
            CHECK(rig.client.replication.UnresolvedReferences() == 0);
        }
    }

    CHECK(retried > 5);
}

// 받은 코드는 한 frame의 값을 다 쓴 객체를 본다. 바뀌지 않은 값은 알리지 않는다.
TEST(NetStrongReference_NoticesComeAfterTheWholeFrame) {
    Rig rig;
    rig.RegisterAll();
    (void)rig.Exchange();
    ReplicatedLinks* copy = rig.Copy();
    REQUIRE(copy != nullptr);
    uint32 notices = 0;
    bool whole = true;
    auto subscribed = rig.client.registry.TrySubscribeAll(
        rig.client.host.access, rig.client.replication.Find(rig.id),
        FieldChangeDelegate::CreateLambda([&](ObjectHandle, Guid) noexcept {
            ++notices;
            whole = whole && copy->spare.count == rig.Links().spare.count && rig.IsSame();
        }));
    REQUIRE(subscribed);
    rig.Fill();
    (void)rig.Exchange();
    CHECK((notices == 2 && whole && rig.IsSame())); // members와 slots

    rig.server.replication.Resend(rig.connection, rig.id);
    CHECK(rig.Exchange() != 0);
    CHECK(notices == 2);
}

// 복제를 멈춘 객체도 마지막 값의 통지를 받은 뒤에 떨어져 나간다.
TEST(NetStrongReference_NoticesOfDetachedObjectsComeBeforeTheEnd) {
    Rig rig;
    rig.SetMembers({rig.Writer(0), rig.Writer(1)});
    rig.RegisterAll();
    (void)rig.Exchange();
    const ObjectHandle copy = rig.client.replication.Find(rig.id);
    REQUIRE(!copy.IsNull());
    uint32 notices = 0;
    bool before = true;
    auto subscribed = rig.client.registry.TrySubscribeAll(
        rig.client.host.access, copy,
        FieldChangeDelegate::CreateLambda([&](ObjectHandle, Guid) noexcept {
            ++notices;
            before = before && rig.client.replication.Find(rig.id) == copy &&
                     rig.client.host.detached == 0;
        }));
    REQUIRE(subscribed);
    // 앞 번호의 대상이 먼저 없어지고, 그것을 가리키던 객체가 같은 frame에서 떨어져 나간다.
    rig.server.replication.StopReplication(rig.id, rig.server.context);
    rig.server.replication.Unregister(rig.ids[0]);
    (void)rig.Exchange();
    CHECK((notices == 1 && before && rig.client.host.detached == 1));
    CHECK(rig.client.replication.Find(rig.id).IsNull());
}

} // namespace net_strong_reference_tests_file
} // namespace rocks::net::test
