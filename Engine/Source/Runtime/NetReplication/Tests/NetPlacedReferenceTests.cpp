#include "../Private/NetPlacedNames.h"
#include "../Private/NetStateWire.h"
#include "../Private/NetTokenTable.h"
#include "NetReplicationTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Containers/InlineArray.h>
#include <Core/Text/StringBuilder.h>
#include <NetBase/NetMemory.h>
#include <Object/PropertyPath.h>
#include <TestSupport/NFailAllocator.h>

// 복제하지 않지만 레벨에 저장된 객체를 가리키는 참조의 시험이다(Docs/Design/GameNetworking 6.58절).
// World와 레벨을 잇는 것은 NetGame의 시험이 본다. 모든 시험이 판 번호의 검사를 켜고 돈다.
namespace rocks::net::test {
namespace net_placed_reference_tests_file {

using namespace reflection_fixture;

constexpr usize WholePacket = 1200;
constexpr uint32 Layout = 0x5EED;

constexpr NetPlacedName NameOf(uint64 entity, uint32 index = 0, uint32 layout = Layout) noexcept {
    return NetPlacedName{.entity = Guid{0xACE, entity}, .index = index, .layout = layout};
}

// 한쪽의 레벨에 저장된 객체들이다.
class TestPlaces final : public NetPlacedDirectory {
public:
    Result<NetPlacedName> Describe(ObjectHandle object) noexcept override {
        ++asked;
        if (error != ErrorCode::None) {
            return Result<NetPlacedName>::Failure(error);
        }

        if (flooding) {
            return Result<NetPlacedName>::Success(NameOf(FloodStart + asked));
        }

        for (const Place& place : places_) {
            if (place.object == object) {
                return Result<NetPlacedName>::Success(place.name);
            }
        }

        return Result<NetPlacedName>::Success(NetPlacedName{});
    }

    Result<NetPlacedLookup> Find(const NetPlacedName& name) noexcept override {
        ++asked;
        if (error != ErrorCode::None) {
            return Result<NetPlacedLookup>::Failure(error);
        }

        NetPlacedLookup found;
        for (const Place& place : places_) {
            if (place.name.entity == name.entity && place.name.index == name.index) {
                found.layoutDiffers = place.name.layout != name.layout;
                found.object = found.layoutDiffers ? ObjectHandle{} : place.object;
            }
        }

        return Result<NetPlacedLookup>::Success(found);
    }

    bool IsEnded(ObjectHandle object) const noexcept override {
        return !ended.IsNull() && object == ended;
    }

    Guid LevelKeyOf(ObjectHandle) const noexcept override {
        return levelKey;
    }

    uint64 Revision() const noexcept override {
        return revision;
    }

    // 이 이름의 객체가 이제 이것이다. null이면 없앤다.
    void Set(const NetPlacedName& name, ObjectHandle object) noexcept {
        ++revision;
        SetSilently(name, object);
    }

    // 판 번호를 올리는 것을 잊은 자리를 흉내 낸다.
    void SetSilently(const NetPlacedName& name, ObjectHandle object) noexcept {
        for (Place& place : places_) {
            if (place.name.entity == name.entity && place.name.index == name.index) {
                place = Place{.name = name, .object = object};
                return;
            }
        }

        places_.PushBack(Place{.name = name, .object = object});
    }

    Guid levelKey{};    // 모든 객체가 저장된 레벨이다
    ObjectHandle ended; // 이쪽에서 없어지는 중이다
    uint64 revision = 1;
    ErrorCode error = ErrorCode::None;
    // 물을 때마다 다른 이름이다. 이름표를 채운다.
    static constexpr uint64 FloodStart = uint64{1} << 32;
    bool flooding = false;
    uint32 asked = 0;

private:
    struct Place {
        NetPlacedName name{};
        ObjectHandle object{};
    };

    InlineArray<Place, 512> places_;
};

// 가리키는 객체 하나를 복제하는 두 쪽이다. 문(door)은 두 쪽에 따로 있고 복제하지 않는다.
struct PlacedRig {
    explicit PlacedRig(ReplicationTypes& types, NetServerReplicationDesc desc = {}) noexcept
        : server(types, With(desc)),
          client(types, {.maxObjects = 1024, .placed = &here, .verifyPlaced = true}) {
        connection = server.replication.AddConnection(0).Value();
        from = server.Make<ReplicatedReferences>();
        auto registered = server.replication.Register({.root = from.Handle()}, server.context);
        CHECK(registered);
        id = registered ? registered.Value() : NetObjectId{};
        door = server.Make<ReplicatedWriter>();
        lever = server.Make<ReplicatedWriter>();
        doorHere = MakeHere();
        leverHere = MakeHere();
        there.Set(NameOf(1), door.Handle());
        there.Set(NameOf(1, 2), lever.Handle());
    }

    NetServerReplicationDesc With(NetServerReplicationDesc desc) noexcept {
        desc.placed = &there;
        return desc;
    }

    RootRef<ReplicatedWriter> MakeHere() noexcept {
        auto made = client.registry.NewObject<ReplicatedWriter>(
            client.host.access, TypeIdOf<ReplicatedWriter>(), {}, {});
        CHECK(made);
        return made ? Move(made.Value()) : RootRef<ReplicatedWriter>();
    }

    // 이쪽이 그 레벨을 올렸다.
    void OpenHere() noexcept {
        here.Set(NameOf(1), doorHere.Handle());
        here.Set(NameOf(1, 2), leverHere.Handle());
    }

    void Point(ObjectHandle to) noexcept {
        server.Get(from).target = WeakObjectRef<Object>(to);
        server.Mark(from.Handle(), "target");
    }

    void Exchange() noexcept {
        server.Pass();
        const auto missed = server.replication.VerifyDirty(1, server.context);
        CHECK((missed && missed.Value() == 0));
        (void)Deliver(server, client, connection, WholePacket);
        (void)client.replication.ApplyPending(client.context, 0);
        CHECK(client.stats.Total(StatReplMissedDirty) == 0);
    }

    ObjectHandle Target() noexcept {
        const ReplicatedReferences* copy = client.Get<ReplicatedReferences>(id);
        CHECK(copy != nullptr);
        return copy != nullptr ? copy->target.Handle() : ObjectHandle{};
    }

    bool PointsNowhere() noexcept {
        return Target().IsNull();
    }

    TestPlaces there;
    TestPlaces here;
    ServerSide server;
    ClientSide client;
    uint32 connection = 0;
    RootRef<ReplicatedReferences> from;
    NetObjectId id{};
    RootRef<ReplicatedWriter> door;
    RootRef<ReplicatedWriter> lever;
    RootRef<ReplicatedWriter> doorHere;
    RootRef<ReplicatedWriter> leverHere;
};

TEST(NetPlacedReference_NamesHaveSteadyNumbers) {
    NetPlacedNames names;
    CHECK((names.Count() == 0 && names.Find(NameOf(1)) == 0));
    const uint32 first = names.FindOrAdd(NameOf(1)).Value();
    CHECK((first == 1 && names.FindOrAdd(NameOf(1, 1)).Value() == 2));
    CHECK((names.FindOrAdd(NameOf(1, 1, Layout + 1)).Value() == 3 && names.Count() == 3));
    CHECK((names.FindOrAdd(NameOf(1)).Value() == first && names.At(first).name == NameOf(1)));

    // 처음 본 것은 바뀐 것이 아니다. 그 뒤로는 앞의 객체를 적는다.
    const ObjectHandle one{1, 2, 3};
    const ObjectHandle two{1, 5, 3};
    REQUIRE(names.See(first, one));
    REQUIRE(names.See(first, one));
    CHECK(names.Changes().IsEmpty());
    REQUIRE(names.See(first, two));
    REQUIRE(names.See(first, ObjectHandle{}));
    REQUIRE(names.Changes().Size() == 2);
    CHECK((names.Changes()[0].number == first && names.Changes()[0].previous == one));
    CHECK(names.Changes()[1].previous == two);
    names.Clear();
    CHECK((names.Count() == 0 && names.Changes().IsEmpty() && names.Find(NameOf(1)) == 0));
}

TEST(NetPlacedReference_NamesHaveALimit) {
    NetPlacedNames names;
    for (uint32 number = 1; number <= NetPlacedNames::MaxNames; ++number) {
        REQUIRE(names.FindOrAdd(NameOf(number)).Value() == number);
    }

    CHECK(names.IsFull());
    CHECK(names.FindOrAdd(NameOf(uint64{NetPlacedNames::MaxNames} + 1)).Value() == 0);
    CHECK(names.FindOrAdd(NameOf(NetPlacedNames::MaxNames)).Value() == NetPlacedNames::MaxNames);
}

TEST(NetPlacedReference_NamesSurviveAllocationFailures) {
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    ScopedNetAllocatorOverride scope(failing);
    bool failed = true;
    for (uint32 attempt = 1; failed; ++attempt) {
        NetPlacedNames names;
        failing.FailOnAttempt(attempt);
        for (uint32 entity = 1; entity <= 20; ++entity) {
            const uint32 before = names.Count();
            const auto number = names.FindOrAdd(NameOf(entity));
            CHECK((number || number.Error() == ErrorCode::OutOfMemory));
            CHECK(names.Count() == before + (number ? 1 : 0));
        }

        failed = failing.Attempts() >= attempt;
        failing.DisableFailure();
        for (uint32 entity = 1; entity <= 20; ++entity) {
            const auto number = names.FindOrAdd(NameOf(entity));
            REQUIRE(number);
            CHECK(names.At(number.Value()).name == NameOf(entity));
        }

        CHECK(names.Count() == 20);
    }
}

// 토큰 하나를 쓰고 읽는다.
struct TokenPeer {
    Result<NetToken> Read(Span<const uint8> bytes, NetTokenKind kind) noexcept {
        NetBitReader reader(bytes);
        auto read = ReadToken(reader, kind, nullptr, tokens);
        failed = reader.HasFailed();
        return read;
    }

    NetReceivedTokens tokens{1};
    bool failed = false;
};

TEST(NetPlacedReference_TokensCarryTheWholeName) {
    // 하나라도 다르면 다른 토큰이다. 같은 Actor의 component 둘이 한 번호가 되면 안 된다.
    const NetPlacedName names[] = {NameOf(1), NameOf(1, 2), NameOf(1, 2, Layout + 1), NameOf(2),
                                   NameOf(3, NetPlacedName::MaxIndex, 0xFFFF'FFFF)};
    NetTokenTable table(NetMaxTokens);
    TokenPeer peer;
    uint32 expected = 0;
    for (const NetPlacedName& name : names) {
        const NetToken token = NetToken::Of(name);
        CHECK((token.kind == NetTokenKind::Placed && token.Placed() == name));
        CHECK(table.FindOrAdd(token) == ++expected);
        uint8 bytes[64]{};
        NetBitWriter writer{Span<uint8>(bytes)};
        writer.WriteBits(static_cast<uint8>(NetTokenForm::Define), NetTokenFormBits);
        writer.WriteVarUInt(expected);
        WriteTokenContent(writer, token, {});
        const auto read = peer.Read(writer.View(), NetTokenKind::Placed);
        REQUIRE((read && !peer.failed));
        CHECK(read.Value() == token);
    }

    // 정의한 번호를 다른 종류로 읽으면 위반이다. 같은 번호의 다른 내용도 그렇다.
    uint8 bytes[64]{};
    NetBitWriter known{Span<uint8>(bytes)};
    known.WriteBits(static_cast<uint8>(NetTokenForm::Known), NetTokenFormBits);
    known.WriteVarUInt(1);
    (void)peer.Read(known.View(), NetTokenKind::Asset);
    CHECK(peer.failed);
    (void)peer.Read(known.View(), NetTokenKind::Placed);
    CHECK(!peer.failed);
    uint8 other[64]{};
    NetBitWriter again{Span<uint8>(other)};
    again.WriteBits(static_cast<uint8>(NetTokenForm::Define), NetTokenFormBits);
    again.WriteVarUInt(1);
    WriteTokenContent(again, NetToken::Of(NameOf(1, 0, Layout + 1)), {});
    (void)peer.Read(again.View(), NetTokenKind::Placed);
    CHECK(peer.failed);
    CHECK(NetToken::Of(NetPlacedName{}).kind == NetTokenKind::None);
}

TEST(NetPlacedReference_ForgedNamesAreRejected) {
    struct Forgery {
        Guid entity;
        uint64 index;
        bool valid;
    };
    const Forgery forgeries[] = {{Guid{1, 1}, 0, true},
                                 {Guid{1, 1}, NetPlacedName::MaxIndex, true},
                                 {Guid{1, 1}, uint64{NetPlacedName::MaxIndex} + 1, false},
                                 {Guid{1, 1}, uint64{1} << 40, false},
                                 {Guid{}, 3, false}};
    for (const Forgery& forgery : forgeries) {
        uint8 bytes[64]{};
        NetBitWriter writer{Span<uint8>(bytes)};
        writer.WriteBits(static_cast<uint8>(NetTokenForm::Literal), NetTokenFormBits);
        writer.WriteBits(forgery.entity.high, NetMaxFieldBits);
        writer.WriteBits(forgery.entity.low, NetMaxFieldBits);
        writer.WriteVarUInt(forgery.index);
        writer.WriteBits(Layout, 32);
        TokenPeer peer;
        (void)peer.Read(writer.View(), NetTokenKind::Placed);
        CHECK(peer.failed == !forgery.valid);
        // 잘린 것은 모두 위반이다.
        for (usize size = 0; size + 1 < writer.View().Size(); ++size) {
            (void)peer.Read(writer.View().Slice(0, size), NetTokenKind::Placed);
            CHECK(peer.failed);
        }
    }
}

// 자리 번호 0은 배치 참조의 표지다. 받을 줄 모르는 곳에서는 위반이다.
TEST(NetPlacedReference_TheMarkIsIndexZero) {
    constexpr uint32 IndexBits = 10;
    uint8 bytes[16]{};
    NetBitWriter writer{Span<uint8>(bytes)};
    writer.WriteBool(true);
    writer.WriteBits(0, IndexBits);
    writer.WriteBits(0x15, 5);
    NetBitReader reader(writer.View());
    bool placed = false;
    CHECK(ReadObjectReference(reader, IndexBits, 1000, &placed).IsNull());
    CHECK((placed && !reader.HasFailed() && reader.ReadBits(5) == 0x15));
    NetBitReader strict(writer.View());
    (void)ReadObjectReference(strict, IndexBits, 1000);
    CHECK(strict.HasFailed());

    constexpr NetObjectReference Placed{.part = 7};
    constexpr NetObjectReference Numbered{.object = NetObjectId(3, 1)};
    CHECK((Placed.IsPlaced() && !Placed.IsNumbered() && !Placed.IsNull()));
    CHECK((!Numbered.IsPlaced() && Numbered.IsNumbered() && !Numbered.IsNull()));
    CHECK((NetObjectReference{}.IsNull() && !NetObjectReference{}.IsPlaced()));
}

TEST(NetPlacedReference_LevelObjectsAreFoundByTheirSavedName) {
    ReplicationTypes types;
    LogCounter logs(types.allocator);
    PlacedRig rig(types);
    rig.OpenHere();
    rig.Point(rig.door.Handle());
    rig.Exchange();
    CHECK(rig.Target() == rig.doorHere.Handle());
    CHECK(rig.client.replication.UnresolvedReferences() == 0);
    CHECK(rig.server.stats.Value(StatReplPlacedNames) == 1.0);

    // 같은 Actor의 component를 한 패킷에서 함께 가리킨다.
    ReplicatedReferences& root = rig.server.Get(rig.from);
    for (const ObjectHandle each : {rig.lever.Handle(), rig.door.Handle(), rig.lever.Handle()}) {
        REQUIRE(root.members.TryPushBack(WeakObjectRef<Object>(each)));
    }

    rig.server.Mark(rig.from.Handle(), "members");
    rig.Exchange();
    const ReplicatedReferences* copy = rig.client.Get<ReplicatedReferences>(rig.id);
    REQUIRE((copy != nullptr && copy->members.Size() == 3));
    CHECK((copy->members[0].Handle() == rig.leverHere.Handle() &&
           copy->members[1].Handle() == rig.doorHere.Handle() &&
           copy->members[2].Handle() == rig.leverHere.Handle()));
    CHECK(rig.server.stats.Value(StatReplPlacedNames) == 2.0);
    CHECK((logs.warnings == 0 && logs.errors == 0));
}

// 도착한 이름은 번호로만 간다.
TEST(NetPlacedReference_NamesAreSentOnce) {
    ReplicationTypes types;
    PlacedRig rig(types);
    rig.OpenHere();
    rig.Point(rig.door.Handle());
    rig.Exchange();
    const uint64 bytes = rig.server.stats.Total(StatReplTokenBytes);
    CHECK((bytes >= sizeof(Guid) + sizeof(uint32) && bytes < 32));
    rig.Point(ObjectHandle{});
    rig.Exchange();
    CHECK(rig.PointsNowhere());
    rig.Point(rig.door.Handle());
    rig.Exchange();
    CHECK(rig.Target() == rig.doorHere.Handle());
    CHECK(rig.server.stats.Total(StatReplTokenBytes) == bytes);
}

// 토큰 표에 자리가 없으면 내용을 매번 싣는다.
TEST(NetPlacedReference_NamesAreSentWholeWithoutTokens) {
    ReplicationTypes types;
    PlacedRig rig(types, {.maxTokens = 0});
    rig.OpenHere();
    for (uint32 round = 0; round < 3; ++round) {
        rig.Point(rig.door.Handle());
        rig.Exchange();
        CHECK(rig.Target() == rig.doorHere.Handle());
        rig.Point(rig.lever.Handle());
        rig.Exchange();
        CHECK(rig.Target() == rig.leverHere.Handle());
    }

    CHECK(rig.server.stats.Total(StatReplTokensFull) == 6);
}

// 정의를 담은 패킷을 잃거나, 뒤의 패킷이 먼저 오거나, 되돌린 레코드에 정의가 있던 때다.
TEST(NetPlacedReference_LostDefinitionsAreSentAgain) {
    ReplicationTypes types;
    PlacedRig rig(types);
    rig.OpenHere();
    rig.Exchange();
    rig.Point(rig.door.Handle());
    rig.server.Pass();
    TestPacket lost;
    WritePacket(rig.server, rig.connection, lost, WholePacket);
    REQUIRE(lost.bytes != 0);
    rig.Point(rig.lever.Handle());
    rig.server.Pass();
    TestPacket next;
    WritePacket(rig.server, rig.connection, next, WholePacket);
    CHECK(ReadPacket(rig.client, next.Body()) == ErrorCode::None);
    CHECK(rig.Target() == rig.leverHere.Handle());
    Resolve(rig.server, rig.connection, lost, false);
    Resolve(rig.server, rig.connection, next, true);
    rig.Point(rig.door.Handle());
    rig.Exchange();
    CHECK(rig.Target() == rig.doorHere.Handle());

    // 작은 패킷에 다 들어가지 않으면 레코드와 함께 정의도 되돌린다.
    for (usize capacity = 40; capacity < 200; capacity += 3) {
        PlacedRig small(types);
        small.OpenHere();
        small.Point(small.door.Handle());
        small.server.Pass();
        (void)Deliver(small.server, small.client, small.connection, capacity);
        (void)Deliver(small.server, small.client, small.connection, WholePacket);
        CHECK(small.Target() == small.doorHere.Handle());
    }
}

// 확인만 잃은 정의는 다시 온다. 받는 쪽에는 같은 번호의 같은 내용이다.
TEST(NetPlacedReference_RepeatedDefinitionsAreTheSame) {
    ReplicationTypes types;
    LogCounter logs(types.allocator);
    PlacedRig rig(types);
    rig.OpenHere();
    rig.Exchange();
    rig.Point(rig.door.Handle());
    rig.server.Pass();
    TestPacket arrived;
    WritePacket(rig.server, rig.connection, arrived, WholePacket);
    const uint64 once = rig.server.stats.Total(StatReplTokenBytes);
    REQUIRE((once != 0 && ReadPacket(rig.client, arrived.Body()) == ErrorCode::None));
    Resolve(rig.server, rig.connection, arrived, false);
    rig.server.Pass();
    TestPacket again;
    WritePacket(rig.server, rig.connection, again, WholePacket);
    CHECK(rig.server.stats.Total(StatReplTokenBytes) == once * 2);
    CHECK(ReadPacket(rig.client, again.Body()) == ErrorCode::None);
    Resolve(rig.server, rig.connection, again, true);
    CHECK(rig.Target() == rig.doorHere.Handle());
    rig.Point(rig.lever.Handle());
    rig.Exchange();
    rig.Point(rig.door.Handle());
    rig.Exchange();
    CHECK(rig.Target() == rig.doorHere.Handle());
    CHECK((logs.warnings == 0 && logs.errors == 0));
}

// 이름표는 서버 하나에 하나지만 무엇을 아는지는 연결마다 다르다.
TEST(NetPlacedReference_ConnectionsLearnNamesSeparately) {
    ReplicationTypes types;
    LogCounter logs(types.allocator);
    PlacedRig rig(types);
    rig.OpenHere();
    rig.Point(rig.door.Handle());
    rig.Exchange();
    const uint64 once = rig.server.stats.Total(StatReplTokenBytes);

    // 늦게 들어온 연결이다. 아는 이름이 없으므로 정의가 다시 간다.
    TestPlaces lateHere;
    ClientSide late(types, {.maxObjects = 1024, .placed = &lateHere, .verifyPlaced = true});
    auto door = late.registry.NewObject<ReplicatedWriter>(late.host.access,
                                                          TypeIdOf<ReplicatedWriter>(), {}, {});
    REQUIRE(door);
    lateHere.Set(NameOf(1), door.Value().Handle());
    const uint32 second = rig.server.replication.AddConnection(0).Value();
    TestPacket lost;
    rig.server.Pass();
    WritePacket(rig.server, second, lost, WholePacket);
    REQUIRE(lost.bytes != 0);
    CHECK(rig.server.stats.Total(StatReplTokenBytes) == once * 2);
    Resolve(rig.server, second, lost, false);

    // 한쪽이 잃은 것은 다른 쪽에 다시 가지 않는다.
    rig.Point(rig.lever.Handle());
    rig.Exchange();
    CHECK(rig.Target() == rig.leverHere.Handle());
    rig.Point(rig.door.Handle());
    rig.Exchange();
    CHECK(rig.Target() == rig.doorHere.Handle());
    const uint64 before = rig.server.stats.Total(StatReplTokenBytes);
    (void)Deliver(rig.server, late, second, WholePacket);
    CHECK(rig.server.stats.Total(StatReplTokenBytes) > before);
    const ReplicatedReferences* copy = late.Get<ReplicatedReferences>(rig.id);
    REQUIRE(copy != nullptr);
    CHECK(copy->target.Handle() == door.Value().Handle());
    const uint64 after = rig.server.stats.Total(StatReplTokenBytes);
    rig.Point(ObjectHandle{});
    rig.Exchange();
    (void)Deliver(rig.server, late, second, WholePacket);
    rig.Point(rig.door.Handle());
    rig.Exchange();
    (void)Deliver(rig.server, late, second, WholePacket);
    CHECK(rig.server.stats.Total(StatReplTokenBytes) == after);
    CHECK((logs.warnings == 0 && logs.errors == 0));
}

// 한 레코드가 이름 수백 개를 싣는다. 패킷에 들어가지 않으므로 메시지로 간다.
TEST(NetPlacedReference_OneRecordCarriesManyNames) {
    constexpr uint32 Count = 300;
    ReplicationTypes types;
    String text(types.allocator);
    LogCounter logs(types.allocator, &text);
    PlacedRig rig(types);
    Array<RootRef<ReplicatedWriter>> there(types.allocator);
    Array<RootRef<ReplicatedWriter>> here(types.allocator);
    auto& named = rig.server.Get(rig.from).named;
    for (uint32 index = 0; index < Count; ++index) {
        REQUIRE(there.TryPushBack(rig.server.Make<ReplicatedWriter>()));
        REQUIRE(here.TryPushBack(rig.MakeHere()));
        rig.there.Set(NameOf(100 + index, index % 3), there[index].Handle());
        REQUIRE(named.InsertOrAssign(static_cast<int32>(index),
                                     WeakObjectRef<Object>(there[index].Handle())));
    }

    const auto found = [&]() noexcept {
        uint32 count = 0;
        const ReplicatedReferences* copy = rig.client.Get<ReplicatedReferences>(rig.id);
        for (uint32 index = 0; copy != nullptr && index < Count; ++index) {
            const WeakObjectRef<Object>* each = copy->named.Find(static_cast<int32>(index));
            CHECK((each != nullptr &&
                   (each->Handle().IsNull() || each->Handle() == here[index].Handle())));
            count += each != nullptr && !each->Handle().IsNull() ? 1 : 0;
        }

        return count;
    };
    rig.server.Mark(rig.from.Handle(), "named");
    rig.Exchange();
    CHECK(rig.server.stats.Value(StatReplPlacedNames) == static_cast<double>(Count));
    CHECK(found() == 0);
    // 레벨이 반만 올라왔다가 모두 올라오고, 다시 반이 내려간다.
    for (uint32 index = 0; index < Count; index += 2) {
        rig.here.Set(NameOf(100 + index, index % 3), here[index].Handle());
    }

    rig.Exchange();
    CHECK(found() == Count / 2);
    for (uint32 index = 1; index < Count; index += 2) {
        rig.here.Set(NameOf(100 + index, index % 3), here[index].Handle());
    }

    rig.Exchange();
    CHECK(found() == Count);
    for (uint32 index = 0; index < Count; index += 2) {
        rig.here.Set(NameOf(100 + index, index % 3), ObjectHandle{});
    }

    rig.Exchange();
    CHECK(found() == Count / 2);
    // 레코드가 크다는 말뿐이다.
    CHECK((logs.warnings == 1 && logs.errors == 0));
    CHECK(text.Contains("A record of", StringComparison::CaseSensitive));
}

// 없어지는 중이거나 이미 파괴한 객체를 아직 가리키는 필드는 잘못이 아니다. 알리지 않고 null로 간다.
TEST(NetPlacedReference_EndedTargetsAreNotReported) {
    ReplicationTypes types;
    LogCounter logs(types.allocator);
    PlacedRig rig(types);
    rig.OpenHere();
    auto plain = rig.server.Make<ReplicatedLinksChild>();
    rig.there.ended = plain.Handle();
    rig.Point(plain.Handle());
    rig.Exchange();
    CHECK((logs.warnings == 0 && logs.errors == 0));

    rig.there.ended = {};
    REQUIRE(rig.server.registry.RequestDestroy(rig.server.access, plain.Handle()));
    rig.Point(rig.door.Handle());
    rig.Exchange();
    rig.Point(plain.Handle());
    rig.Exchange();
    CHECK((logs.warnings == 0 && logs.errors == 0));

    auto alive = rig.server.Make<ReplicatedLinksChild>();
    rig.Point(alive.Handle());
    rig.Exchange();
    CHECK((logs.warnings == 1 && logs.errors == 0));
}

// 두 쪽의 이름표 번호가 달라도 상태의 합과 글은 같다.
TEST(NetPlacedReference_SumsAndTextsNameTheObject) {
    ReplicationTypes types;
    LogCounter logs(types.allocator);
    TestPlaces there;
    TestPlaces here;
    ServerSide server(types, {.checksumInterval = 1, .placed = &there});
    auto first = server.Make<ReplicatedReferences>();
    auto second = server.Make<ReplicatedReferences>();
    auto door = server.Make<ReplicatedWriter>();
    auto lever = server.Make<ReplicatedWriter>();
    there.Set(NameOf(1), door.Handle());
    there.Set(NameOf(2, 3), lever.Handle());
    server.Get(first).target = WeakObjectRef<Object>(door.Handle());
    server.Get(second).target = WeakObjectRef<Object>(lever.Handle());
    auto one = server.replication.Register(
        {.root = first.Handle(), .filter = NetObjectFilter::OwnerOnly}, server.context);
    auto two = server.replication.Register({.root = second.Handle()}, server.context);
    REQUIRE((one && two));
    // 이 연결은 둘째 이름을 먼저 받는다.
    ClientSide client(types, {.checksum = true, .placed = &here});
    const uint32 connection = server.replication.AddConnection(0).Value();
    server.Pass();
    (void)Deliver(server, client, connection, WholePacket);
    REQUIRE(server.replication.SetOwner(one.Value(), connection));
    server.Pass();
    (void)Deliver(server, client, connection, WholePacket);
    CHECK(client.replication.ObjectCount() == 2);
    CHECK(client.replication.TakeMismatch().IsNull());
    CHECK(client.stats.Total(StatReplChecksumMismatch) == 0);
    CHECK(IsDumpReceived(server, client, connection));
    // 이쪽에 없어도 글은 같다.
    CHECK(client.replication.UnresolvedPlacedReferences() == 2);
    StringBuilder<4096> text(types.allocator);
    REQUIRE(client.replication.DescribeObject(two.Value(), {}, text));
    char expected[96];
    FixedStringBuilder line{Span<char>(expected)};
    line.AppendFormat("= placed {:016x}{:016x}:3 @", NameOf(2).entity.high, NameOf(2).entity.low);
    CHECK(text.View().Contains(line.View()));
    CHECK(text.View().Contains("not here"));
    CHECK(logs.errors == 0);
}

// 대상이 등록되면 번호로, 풀리면 다시 이름으로 간다.
TEST(NetPlacedReference_RegisteredTargetsAreNumbered) {
    ReplicationTypes types;
    PlacedRig rig(types);
    rig.OpenHere();
    rig.Point(rig.door.Handle());
    rig.Exchange();
    CHECK(rig.Target() == rig.doorHere.Handle());
    for (uint32 round = 0; round < 2; ++round) {
        const auto door =
            rig.server.replication.Register({.root = rig.door.Handle()}, rig.server.context);
        REQUIRE(door);
        rig.Exchange();
        const ObjectHandle copy = rig.client.replication.Find(door.Value());
        CHECK((!copy.IsNull() && rig.Target() == copy));
        rig.server.replication.Unregister(door.Value());
        rig.Exchange();
        CHECK(rig.Target() == rig.doorHere.Handle());
    }
}

TEST(NetPlacedReference_ClientsFollowTheirLevels) {
    ReplicationTypes types;
    PlacedRig rig(types);
    rig.Point(rig.door.Handle());
    rig.Exchange();
    CHECK((rig.PointsNowhere() && rig.client.replication.UnresolvedPlacedReferences() == 1));
    CHECK(rig.client.replication.UnresolvedReferences() == 1);
    const uint64 records = rig.server.stats.Total(StatReplRecordsSent);

    // 올리고 내리고 다시 올린다. 서버는 다시 보내지 않는다.
    for (uint32 round = 0; round < 3; ++round) {
        rig.OpenHere();
        rig.Exchange();
        CHECK(rig.Target() == rig.doorHere.Handle());
        CHECK(rig.client.replication.UnresolvedPlacedReferences() == 0);
        rig.here.Set(NameOf(1), ObjectHandle{});
        rig.Exchange();
        CHECK((rig.PointsNowhere() && rig.client.replication.UnresolvedPlacedReferences() == 1));
        rig.doorHere = rig.MakeHere(); // 다시 올린 레벨의 것은 새 객체다
    }

    CHECK(rig.server.stats.Total(StatReplRecordsSent) == records);

    // 바뀐 것이 없으면 묻지 않는다.
    PlacedRig quiet(types);
    ClientSide watching(types, {.maxObjects = 1024, .placed = &quiet.here});
    const uint32 other = quiet.server.replication.AddConnection(0).Value();
    quiet.OpenHere();
    quiet.Point(quiet.door.Handle());
    quiet.server.Pass();
    (void)Deliver(quiet.server, watching, other, WholePacket);
    (void)watching.replication.ApplyPending(watching.context, 0);
    const uint32 asked = quiet.here.asked;
    for (uint32 round = 0; round < 5; ++round) {
        (void)watching.replication.ApplyPending(watching.context, 0);
    }

    CHECK(quiet.here.asked == asked);
    quiet.server.Pass();
    const uint32 askedThere = quiet.there.asked;
    quiet.server.Pass();
    CHECK(quiet.there.asked == askedThere);
}

// 적용 단계 사이에 다른 필드가 새 객체를 먼저 보아도, 앞의 필드가 옛 답에 남지 않는다.
TEST(NetPlacedReference_EveryFieldSeesTheNewObject) {
    ReplicationTypes types;
    PlacedRig rig(types);
    rig.OpenHere();
    rig.Point(rig.door.Handle());
    rig.Exchange();
    auto second = rig.server.Make<ReplicatedReferences>();
    rig.server.Get(second).target = WeakObjectRef<Object>(rig.door.Handle());
    const auto id = rig.server.replication.Register({.root = second.Handle()}, rig.server.context);
    REQUIRE(id);
    rig.server.Pass();
    TestPacket packet;
    WritePacket(rig.server, rig.connection, packet, WholePacket);
    // 새 레코드를 쓰는 동안 이쪽의 문이 바뀐다.
    struct Swap {
        static void Run(void* user, HostCall call, NetObjectId) noexcept {
            auto& self = *static_cast<Swap*>(user);
            if (call == HostCall::Spawn) {
                self.rig->here.Set(NameOf(1), self.next);
            }
        }

        PlacedRig* rig;
        ObjectHandle next;
    };
    auto next = rig.MakeHere();
    Swap swap{&rig, next.Handle()};
    rig.client.host.onCall = &Swap::Run;
    rig.client.host.onCallUser = &swap;
    CHECK(ReadPacket(rig.client, packet.Body()) == ErrorCode::None);
    rig.client.host.onCall = nullptr;
    Resolve(rig.server, rig.connection, packet, true);
    (void)rig.client.replication.ApplyPending(rig.client.context, 0);
    CHECK(rig.Target() == next.Handle());
    const ReplicatedReferences* copy = rig.client.Get<ReplicatedReferences>(id.Value());
    CHECK((copy != nullptr && copy->target.Handle() == next.Handle()));
}

TEST(NetPlacedReference_ServersFollowTheirLevels) {
    ReplicationTypes types;
    LogCounter logs(types.allocator);
    PlacedRig rig(types);
    rig.OpenHere();
    rig.Point(rig.door.Handle());
    rig.Exchange();

    // 문이 끝나면 게임이 필드를 쓰지 않아도 null이 간다.
    rig.there.Set(NameOf(1), ObjectHandle{});
    rig.Exchange();
    CHECK(rig.PointsNowhere());
    // 같은 이름의 새 객체는 앞의 객체를 가리키던 필드와 상관없다.
    auto next = rig.server.Make<ReplicatedWriter>();
    rig.there.Set(NameOf(1), next.Handle());
    rig.Exchange();
    CHECK(rig.PointsNowhere());
    rig.Point(next.Handle());
    rig.Exchange();
    CHECK(rig.Target() == rig.doorHere.Handle());

    // 편입이 끝나기 전에 가리킨 객체는 이름을 얻은 패스에 간다.
    auto late = rig.server.Make<ReplicatedWriter>();
    rig.Point(late.Handle());
    rig.Exchange();
    CHECK(rig.PointsNowhere());
    rig.there.Set(NameOf(1, 2), late.Handle());
    rig.Exchange();
    CHECK(rig.Target() == rig.leverHere.Handle());
    CHECK(logs.errors == 0);
}

// 앞뒤 패스 사이에 등록하며 담는 값도 이름표를 지난다. 앞의 객체를 가리키던 필드를 놓치지 않는다.
TEST(NetPlacedReference_ReplacedObjectsLeaveTheirUsers) {
    ReplicationTypes types;
    PlacedRig rig(types);
    rig.OpenHere();
    rig.Point(rig.door.Handle());
    rig.Exchange();
    auto next = rig.server.Make<ReplicatedWriter>();
    auto second = rig.server.Make<ReplicatedReferences>();
    rig.there.Set(NameOf(1), next.Handle());
    rig.server.Get(second).target = WeakObjectRef<Object>(next.Handle());
    const auto id = rig.server.replication.Register({.root = second.Handle()}, rig.server.context);
    REQUIRE(id);
    rig.server.replication.StopReplication(id.Value(), rig.server.context); // 여기서 값을 담는다
    rig.Exchange();
    CHECK(rig.PointsNowhere());
}

// 거절된 필드에 남은 상태에서도 없어진 대상을 지운다.
TEST(NetPlacedReference_RejectedFieldsForgetEndedTargets) {
    ReplicationTypes types;
    PlacedRig rig(types);
    rig.OpenHere();
    ReplicatedReferences& root = rig.server.Get(rig.from);
    REQUIRE(root.members.TryPushBack(WeakObjectRef<Object>(rig.door.Handle())));
    rig.server.Mark(rig.from.Handle(), "members");
    rig.Exchange();
    const NetStateRef ref = rig.client.replication.StateOf(rig.id);
    REQUIRE(ref.IsValid());
    const ReplicatedReferences* copy = rig.client.Get<ReplicatedReferences>(rig.id);
    REQUIRE((copy != nullptr && copy->members.Size() == 1));
    CHECK(copy->members[0].Handle() == rig.doorHere.Handle());

    // 상한을 넘겨 거절되게 한다. 앞의 상태가 남는다.
    for (uint32 more = 0; more < 5000; ++more) {
        REQUIRE(root.members.TryPushBack(WeakObjectRef<Object>(rig.door.Handle())));
    }

    rig.server.Mark(rig.from.Handle(), "members");
    rig.server.Pass();
    (void)Deliver(rig.server, rig.client, rig.connection, WholePacket);
    CHECK(rig.server.stats.Total(StatQuantizeRejected) != 0);
    CHECK((copy->members.Size() == 1 && copy->members[0].Handle() == rig.doorHere.Handle()));
    rig.there.Set(NameOf(1), ObjectHandle{});
    rig.server.Pass();
    (void)Deliver(rig.server, rig.client, rig.connection, WholePacket);
    CHECK((copy->members.Size() == 1 && copy->members[0].Handle().IsNull()));
}

// 구성이 다르면 옆의 것을 조용히 가리키지 않는다. 항목마다 한 번 알린다.
TEST(NetPlacedReference_OtherLayoutsAreRefused) {
    ReplicationTypes types;
    LogCounter logs(types.allocator);
    PlacedRig rig(types);
    rig.here.Set(NameOf(1), rig.doorHere.Handle());
    rig.here.Set(NameOf(1, 2, Layout + 1), rig.leverHere.Handle());
    for (uint32 round = 0; round < 3; ++round) {
        rig.Point(rig.lever.Handle());
        rig.Exchange();
        CHECK(rig.PointsNowhere());
        rig.Point(rig.door.Handle());
        rig.Exchange();
        CHECK(rig.Target() == rig.doorHere.Handle());
    }

    CHECK(logs.errors == 1);
    CHECK(rig.client.stats.Total(StatReplApplyRejected) >= 3);

    // 맞는 레벨을 올리면 찾는다.
    rig.Point(rig.lever.Handle());
    rig.Exchange();
    rig.OpenHere();
    rig.Exchange();
    CHECK(rig.Target() == rig.leverHere.Handle());
}

// 구성이 다른 레벨이 값보다 늦게 올라와도 알린다. 그때는 값이 다시 오지 않는다.
TEST(NetPlacedReference_LayoutsFoundLaterAreRefused) {
    ReplicationTypes types;
    LogCounter logs(types.allocator);
    PlacedRig rig(types);
    rig.Point(rig.door.Handle());
    rig.Exchange();
    CHECK((rig.PointsNowhere() && logs.errors == 0));
    const auto rejected = [&]() noexcept { return rig.client.stats.Total(StatReplApplyRejected); };
    rig.here.Set(NameOf(1, 0, Layout + 1), rig.doorHere.Handle());
    rig.Exchange();
    CHECK((rig.PointsNowhere() && logs.errors == 1 && rejected() == 1));
    rig.Exchange();
    CHECK((logs.errors == 1 && rejected() == 1));

    // 맞는 것으로 바꿨다가 내리고, 다시 다른 것을 올린다. 항목마다 한 번만 적고 세기는 매번 한다.
    rig.here.Set(NameOf(1), rig.doorHere.Handle());
    rig.Exchange();
    CHECK(rig.Target() == rig.doorHere.Handle());
    rig.here.Set(NameOf(1), ObjectHandle{});
    rig.Exchange();
    CHECK(rig.PointsNowhere());
    rig.here.Set(NameOf(1, 0, Layout + 1), rig.doorHere.Handle());
    rig.Exchange();
    CHECK((rig.PointsNowhere() && logs.errors == 1 && rejected() == 2));
}

// 원소 단위로 가는 Map에서, 대상이 이름과 번호를 오가고 레벨이 오르내린다.
TEST(NetPlacedReference_MapElementsFollowTheirTargets) {
    ReplicationTypes types;
    LogCounter logs(types.allocator);
    PlacedRig rig(types);
    auto& named = rig.server.Get(rig.from).named;
    const auto put = [&](int32 key, ObjectHandle target) noexcept {
        REQUIRE(named.InsertOrAssign(key, WeakObjectRef<Object>(target)));
        rig.server.Mark(rig.from.Handle(), "named");
    };
    const auto at = [&](int32 key) noexcept {
        const ReplicatedReferences* copy = rig.client.Get<ReplicatedReferences>(rig.id);
        CHECK(copy != nullptr);
        const WeakObjectRef<Object>* found = copy != nullptr ? copy->named.Find(key) : nullptr;
        CHECK(found != nullptr);
        return found != nullptr ? found->Handle() : ObjectHandle{};
    };
    put(1, rig.door.Handle());
    put(2, rig.lever.Handle());
    put(3, rig.door.Handle());
    rig.Exchange();
    CHECK((at(1).IsNull() && at(2).IsNull() && at(3).IsNull()));
    rig.OpenHere();
    rig.Exchange();
    CHECK((at(1) == rig.doorHere.Handle() && at(2) == rig.leverHere.Handle()));
    CHECK(at(3) == rig.doorHere.Handle());

    // 하나만 바꿔도 나머지는 그대로다.
    put(3, rig.lever.Handle());
    rig.Exchange();
    CHECK((at(1) == rig.doorHere.Handle() && at(3) == rig.leverHere.Handle()));
    const auto door =
        rig.server.replication.Register({.root = rig.door.Handle()}, rig.server.context);
    REQUIRE(door);
    rig.Exchange();
    CHECK((!at(1).IsNull() && at(1) == rig.client.replication.Find(door.Value())));
    CHECK(at(2) == rig.leverHere.Handle());
    rig.server.replication.Unregister(door.Value());
    rig.there.Set(NameOf(1, 2), ObjectHandle{});
    rig.Exchange();
    CHECK((at(1) == rig.doorHere.Handle() && at(2).IsNull() && at(3).IsNull()));
    REQUIRE(named.Erase(2));
    rig.server.Mark(rig.from.Handle(), "named");
    rig.here.Set(NameOf(1), ObjectHandle{});
    rig.Exchange();
    CHECK((at(1).IsNull() && at(3).IsNull() && logs.errors == 0));
}

// 놓을 객체의 저장된 연결을 남길지 정하는 물음이다. 바로 그 대상을 기다리는 자리만 참이다.
TEST(NetPlacedReference_WaitingFieldsNameTheirTarget) {
    ReplicationTypes types;
    PlacedRig rig(types);
    const auto waits = [&](StringView text, uint64 entity) noexcept {
        const ObjectHandle object = rig.client.replication.Find(rig.id);
        auto type = rig.client.registry.AcquireType(rig.client.host.access, object);
        CHECK(type);
        PropertyPathBuffer path;
        CHECK(ParsePropertyPath(type.Value(), text, path));
        return rig.client.replication.IsWaitingFor(rig.id, object, path.View().steps,
                                                   NameOf(entity).entity);
    };
    rig.Exchange();
    CHECK(!waits("target", 1)); // 서버의 값이 null이다
    rig.Point(rig.lever.Handle());
    REQUIRE(rig.server.Get(rig.from).members.TryPushBack(WeakObjectRef<Object>()));
    rig.server.Mark(rig.from.Handle(), "members");
    rig.Exchange();
    // component를 기다리면 그 Actor를 기다리는 것이다.
    CHECK((waits("target", 1) && !waits("target", 2) && !waits("members[0]", 1)));
    CHECK(!waits("count", 1));
    rig.OpenHere();
    rig.Exchange();
    CHECK(!waits("target", 1)); // 이미 왔다
    rig.here.Set(NameOf(1, 2), ObjectHandle{});
    rig.Exchange();
    CHECK(waits("target", 1));
    const NetObjectId other(rig.id.Index(), static_cast<uint8>(rig.id.Generation() + 1));
    CHECK(!rig.client.replication.IsWaitingFor(other, rig.client.replication.Find(rig.id), {},
                                               NameOf(1).entity));
}

// 이름표가 차면 null이고, 까닭을 한 번 알린다. 받는 쪽은 상한을 넘기는 상대를 끊는다.
TEST(NetPlacedReference_FullTablesAreReported) {
    ReplicationTypes types;
    String text(types.allocator);
    LogCounter logs(types.allocator, &text);
    PlacedRig rig(types, {.maxTokens = 0});
    rig.OpenHere();
    // 받는 쪽은 다른 이름 하나를 더 안다. 그래서 서버보다 먼저 찬다.
    ServerSide before(types, {.maxTokens = 0, .placed = &rig.there});
    auto hidden = before.Make<ReplicatedReferences>();
    auto first = before.Make<ReplicatedReferences>();
    before.Get(first).target = WeakObjectRef<Object>(rig.door.Handle());
    REQUIRE(before.replication.Register(
        {.root = hidden.Handle(), .filter = NetObjectFilter::OwnerOnly}, before.context));
    auto seeded = before.replication.Register({.root = first.Handle()}, before.context);
    REQUIRE(seeded);
    auto lone = before.Make<ReplicatedWriter>();
    rig.there.Set(NameOf(9), lone.Handle());
    before.Get(first).target = WeakObjectRef<Object>(lone.Handle());
    const uint32 beforeConnection = before.replication.AddConnection(0).Value();
    before.Pass();
    (void)Deliver(before, rig.client, beforeConnection, WholePacket);
    REQUIRE(rig.client.replication.UnresolvedPlacedReferences() == 1);

    ReplicatedReferences& from = rig.server.Get(rig.from);
    REQUIRE(from.members.TryResize(8));
    rig.there.flooding = true;
    const auto full = [&]() noexcept {
        return rig.server.stats.Total(StatReplPlacedNamesFull) != 0;
    };
    ErrorCode error = ErrorCode::None;
    uint32 passes = 0;
    while (!full() && passes < NetPlacedNames::MaxNames) {
        ++passes;
        for (usize index = 0; index < from.members.Size(); ++index) {
            from.members[index] = WeakObjectRef<Object>(rig.door.Handle());
        }

        rig.server.Mark(rig.from.Handle(), "members");
        rig.server.Pass();
        TestPacket packet;
        WritePacket(rig.server, rig.connection, packet, WholePacket);
        if (error == ErrorCode::None) {
            error = ReadPacket(rig.client, packet.Body());
        }

        Resolve(rig.server, rig.connection, packet, true);
        // 서버가 차기 전에 끊기면 상한이 어긋난 것이다.
        CHECK((error == ErrorCode::None || passes * 8 >= NetPlacedNames::MaxNames));
    }

    CHECK((full() && error == ErrorCode::CorruptData));
    CHECK((logs.warnings == 1 &&
           text.Contains("different level objects", StringComparison::CaseSensitive)));

    // 이미 든 이름은 그대로 간다. 새 이름은 null이고 다시 알리지 않는다.
    rig.there.flooding = false;
    rig.Point(rig.lever.Handle());
    rig.server.Pass();
    CHECK(logs.warnings == 1);
    if (!IsReleaseBuild) {
        // 타입이 복제되지 않는다거나 객체를 등록하라는 말로 적지 않는다.
        rig.server.replication.ReportMissingTargets(0);
        rig.server.replication.ReportMissingTargets(6'000'000'000);
        rig.server.replication.ReportMissingTargets(12'000'000'000);
        CHECK(text.Contains("too many level objects", StringComparison::CaseSensitive));
        CHECK(!text.Contains("is not replicated", StringComparison::CaseSensitive));
    }
}

// 답이 바뀌었는데 판 번호가 그대로면 두 쪽 모두 알린다.
TEST(NetPlacedReference_SilentChangesAreFound) {
    ReplicationTypes types;
    LogCounter logs(types.allocator);
    PlacedRig rig(types);
    rig.OpenHere();
    rig.Point(rig.door.Handle());
    rig.Exchange();
    rig.here.SetSilently(NameOf(1), ObjectHandle{});
    (void)rig.client.replication.ApplyPending(rig.client.context, 0);
    CHECK((logs.errors == 1 && rig.client.stats.Total(StatReplMissedDirty) == 1));
    CHECK(rig.PointsNowhere()); // 찾은 것은 고친다
    (void)rig.client.replication.ApplyPending(rig.client.context, 0);
    CHECK(logs.errors == 1);

    rig.there.SetSilently(NameOf(1), ObjectHandle{});
    rig.server.Pass();
    const uint32 before = logs.errors;
    const auto missed = rig.server.replication.VerifyDirty(1, rig.server.context);
    CHECK((missed && missed.Value() != 0 && logs.errors > before));
}

// 지금 답할 수 없으면 null로 굳지 않는다.
TEST(NetPlacedReference_UnansweredQuestionsAreAskedAgain) {
    ReplicationTypes types;
    PlacedRig rig(types);
    rig.OpenHere();
    rig.Exchange();
    for (const ErrorCode error : {ErrorCode::OutOfMemory, ErrorCode::Busy}) {
        rig.there.error = error;
        rig.Point(rig.door.Handle());
        rig.server.Pass();
        rig.server.Pass();
        rig.there.error = ErrorCode::None;
        rig.here.error = error;
        rig.server.Pass();
        (void)Deliver(rig.server, rig.client, rig.connection, WholePacket);
        (void)rig.client.replication.ApplyPending(rig.client.context, 0);
        rig.here.error = ErrorCode::None;
        rig.Exchange();
        CHECK(rig.Target() == rig.doorHere.Handle());

        // 다시 묻는 길도 같다.
        rig.here.Set(NameOf(1), ObjectHandle{});
        rig.there.Set(NameOf(5), ObjectHandle{}); // 판만 바뀐다
        rig.here.error = error;
        rig.there.error = error;
        rig.server.Pass();
        (void)rig.client.replication.ApplyPending(rig.client.context, 0);
        rig.here.error = ErrorCode::None;
        rig.there.error = ErrorCode::None;
        rig.Exchange();
        CHECK(rig.PointsNowhere());
        rig.OpenHere();
        rig.Exchange();
        CHECK(rig.Target() == rig.doorHere.Handle());
        rig.Point(ObjectHandle{});
        rig.Exchange();
    }
}

// 어느 할당이 실패해도 다시 하면 같아진다.
TEST(NetPlacedReference_AllocationFailuresRecover) {
    ReplicationTypes types;
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    ScopedNetAllocatorOverride scope(failing);
    bool failed = true;
    for (uint32 attempt = 1; failed; ++attempt) {
        failed = false;
        PlacedRig rig(types);
        const auto step = [&]() noexcept {
            failing.FailOnAttempt(attempt);
            rig.server.Pass(true);
            TestPacket packet;
            WritePacket(rig.server, rig.connection, packet, WholePacket);
            const ErrorCode error =
                packet.bytes == 0 ? ErrorCode::None : ReadPacket(rig.client, packet.Body());
            CHECK((error == ErrorCode::None || error == ErrorCode::OutOfMemory));
            (void)rig.client.replication.ApplyPending(rig.client.context, 0);
            failed = failed || failing.Attempts() >= attempt;
            failing.DisableFailure();
            Resolve(rig.server, rig.connection, packet, error == ErrorCode::None);
        };
        rig.Point(rig.door.Handle());
        step();
        rig.OpenHere();
        step();
        auto next = rig.MakeHere();
        rig.here.Set(NameOf(1), next.Handle());
        rig.Point(rig.lever.Handle());
        step();
        for (uint32 round = 0; round < 3; ++round) {
            rig.Exchange();
        }

        CHECK(rig.Target() == rig.leverHere.Handle());
        rig.Point(rig.door.Handle());
        rig.Exchange();
        CHECK(rig.Target() == next.Handle());
        rig.there.Set(NameOf(1), ObjectHandle{});
        rig.Exchange();
        CHECK(rig.PointsNowhere());
    }
}

// 받는 쪽을 비우면 이름표도 처음으로 돌아간다.
TEST(NetPlacedReference_ClearForgetsNames) {
    ReplicationTypes types;
    PlacedRig rig(types);
    rig.OpenHere();
    rig.Point(rig.lever.Handle());
    rig.Exchange();
    rig.here.Set(NameOf(1, 2), ObjectHandle{}); // 못 찾은 것이 있는 채 비운다
    rig.Exchange();
    CHECK(rig.client.replication.UnresolvedPlacedReferences() == 1);
    rig.client.replication.Clear(rig.client.context);
    CHECK(rig.client.replication.UnresolvedReferences() == 0);
    CHECK(rig.client.replication.UnresolvedPlacedReferences() == 0);
    rig.server.replication.RemoveConnection(rig.connection);
    rig.connection = rig.server.replication.AddConnection(0).Value();
    rig.Point(rig.door.Handle());
    rig.Exchange();
    CHECK(rig.Target() == rig.doorHere.Handle());
}

// 저장된 이름을 모르는 쪽이면 지금까지처럼 null이다.
TEST(NetPlacedReference_WithoutADirectoryTheyAreNull) {
    ReplicationTypes types;
    TestPlaces there;
    ServerSide server(types, {.placed = &there});
    ClientSide client(types);
    auto from = server.Make<ReplicatedReferences>();
    auto door = server.Make<ReplicatedWriter>();
    there.Set(NameOf(1), door.Handle());
    server.Get(from).target = WeakObjectRef<Object>(door.Handle());
    const auto id = server.replication.Register({.root = from.Handle()}, server.context);
    REQUIRE(id);
    const uint32 connection = server.replication.AddConnection(0).Value();
    server.Pass();
    (void)Deliver(server, client, connection, WholePacket);
    const ReplicatedReferences* copy = client.Get<ReplicatedReferences>(id.Value());
    CHECK((copy != nullptr && copy->target.Handle().IsNull()));
    CHECK((server.replication.IsPlaced(door.Handle()).Value() &&
           !server.replication.IsPlaced(from.Handle()).Value()));
}

// 번호만 받는 타입은 저장된 이름을 쓰지도 받지도 않는다. 두 쪽이 다르게 정하면 해시가 다르다.
TEST(NetPlacedReference_NumberedTypesRefuseNames) {
    ReplicationTypes types;
    NetSchemaCache schemas;
    REQUIRE(schemas.NumberObjectsOf(TypeIdOf<ReplicatedReferences>()));
    REQUIRE(schemas.NumberObjectsOf(TypeIdOf<ReplicatedReferences>()));
    auto type = types.types.Acquire(TypeIdOf<ReplicatedReferences>());
    REQUIRE(type);
    const auto numbered = schemas.Find(type.Value());
    const auto named = types.schemas.Find(type.Value());
    REQUIRE((numbered && named));
    const NetSchema& schema = numbered.Value()->Schema();
    CHECK(!(schema.Hash() == named.Value()->Schema().Hash()));
    usize target = 0;
    while (schema.Fields()[target].name != "target") {
        ++target;
    }

    PlainReferences references;
    NetValueContext context;
    context.references = &references;
    Array<uint64> cells(types.allocator);
    REQUIRE(cells.TryResize(schema.StateSize() / sizeof(uint64)));
    const Span<uint8> state(reinterpret_cast<uint8*>(cells.Data()), schema.StateSize());
    schema.InitializeState(state);
    const WeakObjectRef<Object> value(ObjectHandle{1, 2, 3});
    REQUIRE(schema.Quantize(target, &value, state, context));
    CHECK(!references.lastAllowedPlaced);
    REQUIRE(named.Value()->Schema().Quantize(target, &value, state, context));
    CHECK(references.lastAllowedPlaced);

    uint8 bytes[16]{};
    NetBitWriter writer{Span<uint8>(bytes)};
    references.WriteObject(writer, NetObjectReference{.part = 4});
    NetBitReader refused(writer.View());
    CHECK(!schema.Read(target, refused, state, NetAudience::Observer, context));
    CHECK(refused.HasFailed());
    NetBitReader accepted(writer.View());
    CHECK(named.Value()->Schema().Read(target, accepted, state, NetAudience::Observer, context));
    schema.ReleaseState(state);
}

} // namespace net_placed_reference_tests_file
} // namespace rocks::net::test
