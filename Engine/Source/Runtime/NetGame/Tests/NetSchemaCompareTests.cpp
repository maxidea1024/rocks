#include "../Private/NetReplicatedTypes.h"
#include "../Private/NetSchemaCompare.h"
#include "../Private/NetSchemaDigest.h"
#include "NetGameTestSupport.h"
#include "NetHostTextTestSupport.h"
#include "NetWorldReplicationTestSupport.h"

#include <Base/Compiler.h>
#include <NetReplication/NetSchemaTable.h>
#include <NetReplication/NetTypeSchema.h>
#include <ReflectionTestFixtures/NetInputFixture.generated.h>
#include <ReflectionTestFixtures/ReplicatedFixture.generated.h>
#include <WorldTestFixtures/ReplicaDefaultsFixture.generated.h>
#include <WorldTestFixtures/RpcActorFixture.generated.h>

// 타입이 달라 거절된 접속에서 어느 타입의 무엇이 다른지 찾는 시험이다(Docs/Design/GameNetworking
// 6.69·6.70절). 메시지와 흐름은 NetSchemaExchangeTests가 본다.
namespace rocks::net::test::net_schema_compare_tests_file {

using namespace net_game;
using world_fixture::ReplicaDefaultsActor;
using world_fixture::RpcActor;

namespace {

// 클라이언트에만 등록하는 클래스다.
class ClientGhostActor final : public Actor {
    ROCKS_NATIVE_TYPE(ClientGhostActor, Actor, 0x73c5e20f9ab1468dull, 0x94d8f1023e6b7ca5ull)

public:
    explicit ClientGhostActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

// 두 쪽이 견줄 목록이다. 시험이 고친 뒤 상대의 것으로 읽는다.
Array<NetSchemaListType> ListOf(const NetSchemaDigest& digest) noexcept {
    Array<NetSchemaListType> types{NetAllocator()};
    CHECK(ListSchemaTypes(digest, types));
    CHECK(types.Size() == digest.Types().Size());
    return types;
}

usize PlaceOf(const Array<NetSchemaListType>& types, TypeId type) noexcept {
    for (usize index = 0; index < types.Size(); ++index) {
        if (types[index].id == type.high) {
            return index;
        }
    }

    CHECK(false);
    return 0;
}

// 메시지로 보내 받은 목록이다.
struct Received {
    explicit Received(Span<const NetSchemaListType> types) noexcept {
        uint8 buffer[NetMaxSessionMessageBytes];
        const uint32 parts = NetSchemaListPartCount(types.Size());
        for (uint32 part = 0; part < parts; ++part) {
            auto written = TryWriteSchemaListPart(types, part, Span<uint8>(buffer));
            REQUIRE(written);
            auto added = list.TryAdd(Span<const uint8>(buffer, written.Value()));
            REQUIRE(added);
            CHECK(added.Value() == (part + 1 == parts));
        }
    }

    NetSchemaList list;
};

// 복제를 연 서버 하나와 그 타입의 해시다.
struct Side {
    Side() noexcept {
        REQUIRE(digest.TryBuild(server.world->Objects(), Types()));
        REQUIRE(digest.Types().Size() > 8);
    }

    const NetSchemaTable& Types() const noexcept {
        return server.replication->Types().Table();
    }

    // 이것이 서버일 때의 답이다.
    void Compare(Span<const NetSchemaListType> theirs, NetSchemaDiff& diff,
                 bool withFields = true) noexcept {
        const Received received(theirs);
        CHECK(CompareSchemas(digest, withFields ? &Types() : nullptr, server.types, received.list,
                             diff));
    }

    ServerWorld server;
    NetSchemaDigest digest;
};

struct Text {
    // 서버 쪽의 글이다.
    Text(const NetSchemaDiff& diff, Side& side) noexcept : text(NetAllocator()) {
        CHECK(DescribeSchemaDiff(diff, side.server.types, nullptr, nullptr, text));
    }

    // 접속한 쪽의 글이다.
    Text(const NetSchemaDiff& diff, Side& side, const NetSchemaDigest& client,
         const NetSchemaTable* table) noexcept
        : text(NetAllocator()) {
        CHECK(DescribeSchemaDiff(diff, side.server.types, &client, table, text));
    }

    bool Is(StringView wanted) const noexcept {
        return text.View() == wanted;
    }

    StringBuilder<4096> text;
};

// ReplicaDefaultsActor 하나만 다르다고 한 서버의 답이다.
struct ActorDiff {
    ActorDiff() noexcept {
        Array<NetSchemaListType> theirs = ListOf(side.digest);
        theirs[PlaceOf(theirs, ObjectTypeIdOf<ReplicaDefaultsActor>())].hash ^= 1;
        side.Compare(theirs.View(), diff);
        REQUIRE(diff.types.Size() == 1);
        REQUIRE((diff.types[0].hasFields && diff.types[0].firstField == 0));
        REQUIRE((diff.types[0].fieldCount >= 2 && diff.fields.Size() == diff.types[0].fieldCount));
        while (level < diff.fields.Size() && !(diff.fields[level].name == StringView("level"))) {
            ++level;
        }

        REQUIRE(level < diff.fields.Size());
    }

    // 필드에 대해 접속한 쪽이 적는 글이다.
    bool Says(StringView wanted) noexcept {
        StringBuilder<512> whole(NetAllocator());
        whole.AppendFormat("different: ReplicaDefaultsActor\nReplicaDefaultsActor: {}\n", wanted);
        const Text text(diff, side, side.digest, &side.Types());
        return text.Is(whole.View());
    }

    Side side;
    NetSchemaDiff diff;
    // level 필드의 자리다.
    usize level = 0;
};

// RpcActor 하나만 다르다고 한 서버의 답이다. 자기 필드는 없고 RPC가 아홉이다.
struct RpcDiff {
    RpcDiff() noexcept {
        Array<NetSchemaListType> theirs = ListOf(side.digest);
        theirs[PlaceOf(theirs, ObjectTypeIdOf<RpcActor>())].hash ^= 1;
        side.Compare(theirs.View(), diff);
        REQUIRE((diff.types.Size() == 1 && diff.types[0].hasFields));
        REQUIRE((diff.types[0].rpcCount == 9 && diff.RpcsOf(diff.types[0]).Size() == 9));
        REQUIRE(diff.fields.Size() == usize{diff.types[0].fieldCount} + 9);
    }

    // 서버의 RPC 하나다.
    NetSchemaDiffField& Rpc(StringView name) noexcept {
        for (NetSchemaDiffField& field : diff.fields) {
            if (field.name == name) {
                return field;
            }
        }

        CHECK(false);
        return diff.fields[0];
    }

    bool Says(StringView wanted) noexcept {
        StringBuilder<512> whole(NetAllocator());
        whole.AppendFormat("different: RpcActor\nRpcActor: {}\n", wanted);
        return Text(diff, side, side.digest, &side.Types()).Is(whole.View());
    }

    Side side;
    NetSchemaDiff diff;
};

// 거절한 뒤 어느 것이 다른지 답하는 서버다.
struct ExplainingServer final : public NetSessionServerHandler {
    Result<void> DescribeSchemaDiff(NetSessionPlayer&, const NetSchemaList& theirs,
                                    NetSchemaDiff& diff) noexcept override {
        ++asked;
        listed = theirs.Types().Size();
        diff.serverOnly = 1;
        return diff.types.TryPushBack(NetSchemaDiffType{
            .difference = NetSchemaDifference::ServerOnly, .id = 1, .name = "Ghost"});
    }

    uint32 asked = 0;
    usize listed = 0;
};

// 타입을 조금 다르게 빌드한 클라이언트다.
struct OtherClient final : public NetSessionClientHandler {
    bool ListSchemaTypes(Array<NetSchemaListType>& target) noexcept override {
        CHECK(target.TryAppend(types->View()));
        return true;
    }

    void OnSchemaDiff(const NetSchemaDiff& diff) noexcept override {
        ++answers;
        serverOnly = diff.serverOnly;
        clientOnly = diff.clientOnly;
        changed = diff.changed;
        REQUIRE(diff.types.Size() == 2);
        // 한쪽에만 있는 것이 앞이다.
        CHECK(missing.TryAssign(diff.types[0].name));
        CHECK(other.TryAssign(diff.types[1].name));
        hasFields = diff.types[1].hasFields && diff.types[1].fieldCount != 0;
    }

    const Array<NetSchemaListType>* types = nullptr;
    uint32 answers = 0;
    uint32 serverOnly = 0;
    uint32 clientOnly = 0;
    uint32 changed = 0;
    String missing{NetAllocator()};
    String other{NetAllocator()};
    bool hasFields = false;
};

} // namespace

TEST(NetSchemaCompare_NamesTypesThatOneSideLacks) {
    Side side;
    const Array<NetSchemaListType> own = ListOf(side.digest);
    // 서버의 타입 하나가 없고 서버가 모르는 것이 앞과 뒤에 있는 상대다.
    Array<NetSchemaListType> theirs{NetAllocator()};
    CHECK(theirs.TryPushBack(NetSchemaListType{1, 5}));
    CHECK(theirs.TryAppend(own));
    CHECK(theirs.TryRemoveAt(1 + PlaceOf(own, ObjectTypeIdOf<ReplicaDefaultsActor>())));
    CHECK(theirs.TryPushBack(NetSchemaListType{~uint64{0}, 5}));
    NetSchemaDiff diff;
    side.Compare(theirs.View(), diff);
    CHECK((diff.serverOnly == 1 && diff.clientOnly == 2 && diff.changed == 0));
    CHECK(diff.types.Size() == 3 && diff.fields.IsEmpty());
    CHECK(Text(diff, side)
              .Is("only the server has: ReplicaDefaultsActor\n"
                  "only the client has: 0000000000000001, ffffffffffffffff\n"));
}

// 서버가 이름을 모르는 타입은 접속한 쪽이 제 이름으로 적는다.
TEST(NetSchemaCompare_TheClientNamesItsOwnTypes) {
    Side side;
    side.server.typeSet.Hold(RegisterNativeClass<ClientGhostActor>(side.server.types));
    NetSchemaDigest client;
    REQUIRE(client.TryBuild(side.server.world->Objects()));
    NetSchemaDiff diff;
    side.Compare(ListOf(client).View(), diff);
    CHECK((diff.serverOnly == 0 && diff.clientOnly == 1 && diff.changed == 0));
    CHECK(Text(diff, side).Is("only the client has: 73c5e20f9ab1468d\n"));
    CHECK(Text(diff, side, client, nullptr).Is("only the client has: ClientGhostActor\n"));
}

TEST(NetSchemaCompare_SameFieldsPointAtDefaults) {
    ActorDiff actor;
    CHECK((actor.diff.changed == 1 && actor.diff.serverOnly == 0 && actor.diff.clientOnly == 0));
    CHECK(
        actor.Says("the fields and RPCs are the same, so its default values or declared subobjects "
                   "differ"));
    // 필드를 읽을 표가 어느 쪽에든 없으면 이름만 적는다.
    const StringView named = "different: ReplicaDefaultsActor\n";
    CHECK(Text(actor.diff, actor.side).Is(named));
    CHECK(Text(actor.diff, actor.side, actor.side.digest, nullptr).Is(named));
    Array<NetSchemaListType> theirs = ListOf(actor.side.digest);
    theirs[PlaceOf(theirs, ObjectTypeIdOf<ReplicaDefaultsActor>())].hash ^= 1;
    NetSchemaDiff bare;
    actor.side.Compare(theirs.View(), bare, false);
    CHECK(bare.changed == 1 && !bare.types[0].hasFields && bare.fields.IsEmpty());
    CHECK(Text(bare, actor.side, actor.side.digest, &actor.side.Types()).Is(named));
}

// 입력 struct의 멤버도 견준다. 눌림 표시만 다른 것은 그 멤버가 다른 것이다.
TEST(NetSchemaCompare_NamesInputMembersThatDiffer) {
    using reflection_fixture::InputMove;
    ServerWorld server;
    server.typeSet.Hold(
        GeneratedType<reflection_fixture::ReplicatedStance>::Register(server.types));
    server.typeSet.Hold(GeneratedType<InputMove>::Register(server.types));
    NetReplicatedTypes types;
    REQUIRE(types.TryBuild(server.types));
    NetSchemaDigest digest;
    REQUIRE(digest.TryBuild(server.world->Objects(), types.Table()));
    Array<NetSchemaListType> theirs = ListOf(digest);
    theirs[PlaceOf(theirs, TypeIdOf<InputMove>())].hash ^= 1;
    const Received received(theirs.View());
    NetSchemaDiff diff;
    REQUIRE(CompareSchemas(digest, &types.Table(), server.types, received.list, diff));
    REQUIRE((diff.types.Size() == 1 && diff.types[0].hasFields && diff.types[0].rpcCount == 0));

    const auto input = types.Table().FindInput(TypeIdOf<InputMove>());
    REQUIRE((input && diff.fields.Size() == input->Schema().Fields().Size()));
    for (usize field = 0; field < diff.fields.Size(); ++field) {
        if (diff.fields[field].name == StringView("jump")) {
            CHECK(!(diff.fields[field].hash == input->Schema().FieldHash(field)));
            diff.fields[field].hash = input->Schema().FieldHash(field); // 서버에는 표시가 없다
        }
    }

    StringBuilder<512> text(NetAllocator());
    REQUIRE(DescribeSchemaDiff(diff, server.types, &digest, &types.Table(), text));
    CHECK(text.View() == StringView("different: InputMove\nInputMove: 'jump' differs\n"));
}

// 답에는 서버의 필드가 있다. 이쪽 필드는 표에서 읽는다.
TEST(NetSchemaCompare_NamesFieldsThatDiffer) {
    {
        ActorDiff actor;
        actor.diff.fields[actor.level].hash ^= 1;
        CHECK(actor.Says("'level' differs"));
        actor.diff.fields[actor.level].name = "armor";
        CHECK(actor.Says("only the server has 'armor'; only the client has 'level'"));
    }

    {
        // 이름만 바뀐 필드는 같은 것이다.
        ActorDiff actor;
        actor.diff.fields[actor.level].name = "rank";
        CHECK(actor.Says(
            "the fields and RPCs are the same, so its default values or declared subobjects "
            "differ"));
    }

    {
        ActorDiff actor;
        const NetSchemaDiffField moved = actor.diff.fields[0];
        actor.diff.fields[0] = actor.diff.fields[1];
        actor.diff.fields[1] = moved;
        CHECK(actor.Says("the fields and RPCs are the same but in another order"));
    }

    {
        // 앞의 필드 하나가 서버에 없다. 뒤의 것이 모두 다르다고 하지 않는다.
        ActorDiff actor;
        StringBuilder<256> wanted(NetAllocator());
        wanted.AppendFormat("only the client has '{}'", actor.diff.fields[0].name);
        CHECK(actor.diff.fields.TryRemoveAt(0));
        --actor.diff.types[0].fieldCount;
        CHECK(actor.Says(wanted.View()));
    }
}

TEST(NetSchemaCompare_NamesRpcsThatDiffer) {
    {
        RpcDiff actor;
        CHECK(actor.Says("the fields and RPCs are the same, so its default values or declared "
                         "subobjects differ"));
        actor.Rpc("Use").hash ^= 1;
        CHECK(actor.Says("rpc 'Use' differs"));
        actor.Rpc("Use").name = "Take";
        CHECK(actor.Says("only the server has rpc 'Take'; only the client has rpc 'Use'"));
        // 필드의 차이는 앞에 적는다.
        REQUIRE(actor.diff.types[0].fieldCount != 0);
        StringBuilder<256> both(NetAllocator());
        both.AppendFormat("'{}' differs; only the server has rpc 'Take'; only the client has rpc "
                          "'Use'",
                          actor.diff.fields[0].name);
        actor.diff.fields[0].hash ^= 1;
        CHECK(actor.Says(both.View()));
    }

    {
        RpcDiff actor;
        const usize first = actor.diff.types[0].fieldCount;
        const NetSchemaDiffField moved = actor.diff.fields[first];
        actor.diff.fields[first] = actor.diff.fields[first + 1];
        actor.diff.fields[first + 1] = moved;
        CHECK(actor.Says("the fields and RPCs are the same but in another order"));
    }
}

// 한 struct를 나눠 복제하는 필드가 둘이면 멤버의 이름과 해시가 같다. 수가 다른 것을 차례가 다른
// 것으로 적지 않는다.
TEST(NetSchemaCompare_CountsFieldsThatLookTheSame) {
    {
        ActorDiff actor;
        const NetSchemaDiffField again = actor.diff.fields[actor.level];
        CHECK(actor.diff.fields.TryPushBack(again));
        ++actor.diff.types[0].fieldCount;
        CHECK(actor.Says("only the server has 'level'"));
    }

    {
        // 다른 필드 하나가 없고 level이 둘이다. 같은 이름의 것이 이미 짝을 찾았다.
        ActorDiff actor;
        const usize other = actor.level == 0 ? 1 : 0;
        StringBuilder<256> wanted(NetAllocator());
        wanted.AppendFormat("only the server has 'level'; only the client has '{}'",
                            actor.diff.fields[other].name);
        actor.diff.fields[other] = actor.diff.fields[actor.level];
        CHECK(actor.Says(wanted.View()));
    }
}

TEST(NetSchemaCompare_NamesTypesTheServerCannotName) {
    ActorDiff actor;
    actor.diff.types[0].name = {};
    CHECK(
        actor.Says("the fields and RPCs are the same, so its default values or declared subobjects "
                   "differ"));
}

TEST(NetSchemaCompare_LongAnswersEndWithACount) {
    ActorDiff actor;
    const uint32 own = actor.diff.types[0].fieldCount;
    actor.diff.fields.Clear();
    constexpr uint32 Extra = 40;
    for (uint32 field = 0; field < Extra; ++field) {
        CHECK(actor.diff.fields.TryPushBack(NetSchemaDiffField{"extra", field}));
    }

    actor.diff.types[0].fieldCount = Extra;
    StringBuilder<64> rest(NetAllocator());
    rest.AppendFormat("'extra' and {} more\n", Extra + own - 16);
    CHECK(Text(actor.diff, actor.side, actor.side.digest, &actor.side.Types())
              .text.View()
              .EndsWith(rest.View()));

    // 답에 들지 못한 타입은 수로만 온다.
    NetSchemaDiff cut;
    cut.serverOnly = 5;
    cut.clientOnly = 3;
    CHECK(cut.types.TryPushBack(
        NetSchemaDiffType{.difference = NetSchemaDifference::ServerOnly, .id = 1, .name = "Door"}));
    CHECK(Text(cut, actor.side)
              .Is("only the server has: Door and 4 more\nonly the client has: 3 more\n"));
    // 한 줄은 이름 24개까지다. 답에 다 들어 있어도 나머지는 수로 적는다.
    NetSchemaDiff many;
    many.serverOnly = 30;
    for (uint64 id = 0; id < many.serverOnly; ++id) {
        CHECK(many.types.TryPushBack(NetSchemaDiffType{
            .difference = NetSchemaDifference::ServerOnly, .id = id, .name = "Door"}));
    }

    const Text line(many, actor.side);
    CHECK(line.text.View().EndsWith("Door, Door and 6 more\n"));
    CHECK(line.text.View().ByteCount() == StringView("only the server has: ").ByteCount() + 24 * 4 +
                                              23 * 2 + StringView(" and 6 more\n").ByteCount());

    // 답이 필드를 붙인 타입을 수없이 실어도 여덟만 견준다.
    NetSchemaDiff repeated;
    repeated.changed = 20;
    for (uint32 index = 0; index < repeated.changed; ++index) {
        NetSchemaDiffType type = actor.diff.types[0];
        type.firstField = 0;
        type.fieldCount = 0;
        CHECK(repeated.types.TryPushBack(type));
    }

    const Text detailed(repeated, actor.side, actor.side.digest, &actor.side.Types());
    uint32 lines = 0;
    ForEachLine(detailed.text.View(), [&](StringView) noexcept { ++lines; });
    CHECK(lines == 1 + 8);

    // 목록이 같은데 해시가 다르다.
    CHECK(Has(Text(NetSchemaDiff{}, actor.side).text.View(), "no type differs in the lists"));
}

TEST(NetSchemaCompare_PutsMissingTypesBeforeOtherOnes) {
    Side side;
    Array<NetSchemaListType> theirs = ListOf(side.digest);
    for (NetSchemaListType& type : theirs) {
        type.hash ^= 1;
    }

    CHECK(theirs.TryRemoveAt(theirs.Size() - 1));
    NetSchemaDiff diff;
    side.Compare(theirs.View(), diff);
    REQUIRE((diff.serverOnly == 1 && diff.changed == theirs.Size()));
    REQUIRE(diff.types.Size() == theirs.Size() + 1);
    CHECK(diff.types[0].difference == NetSchemaDifference::ServerOnly);
    for (usize index = 1; index < diff.types.Size(); ++index) {
        const NetSchemaDiffType& type = diff.types[index];
        CHECK(type.difference == NetSchemaDifference::Changed && !type.name.IsEmpty());
        CHECK(type.id == theirs[index - 1].id);
        // 필드는 앞의 여덟에만 붙는다.
        CHECK(type.hasFields == (index <= 8));
        if (type.hasFields) {
            const NetSchema& schema = side.Types().At(static_cast<uint32>(index - 1))->Schema();
            CHECK(diff.FieldsOf(type).Size() == schema.Fields().Size());
        }
    }
}

// 상대의 목록이 잘렸으면 그 뒤의 타입이 없는 것인지 보내지 못한 것인지 모른다.
TEST(NetSchemaCompare_CutListsClaimNothingAfterTheirEnd) {
    Side side;
    Array<NetSchemaListType> theirs{NetAllocator()};
    for (uint64 id = 1; id <= NetMaxSchemaListTypes; ++id) {
        CHECK(theirs.TryPushBack(NetSchemaListType{id, 0}));
    }

    NetSchemaDiff whole;
    side.Compare(theirs.View(), whole);
    CHECK((whole.clientOnly == NetMaxSchemaListTypes &&
           whole.serverOnly == side.digest.Types().Size()));
    CHECK(theirs.TryPushBack(NetSchemaListType{NetMaxSchemaListTypes + 1, 0}));
    NetSchemaDiff cut;
    side.Compare(theirs.View(), cut);
    CHECK((cut.clientOnly == NetMaxSchemaListTypes && cut.serverOnly == 0 && cut.changed == 0));
}

TEST(NetSchemaCompare_FailsWithoutMemory) {
    Side side;
    Array<NetSchemaListType> theirs = ListOf(side.digest);
    CHECK(theirs.TryRemoveAt(0));
    theirs[0].hash ^= 1;
    const Received received(theirs.View());
    uint64 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        NetSchemaDiff diff;
        Array<NetSchemaListType> own{NetAllocator()};
        side.server.failing.FailOnAttempt(attempt);
        auto done = ListSchemaTypes(side.digest, own);
        if (done) {
            done =
                CompareSchemas(side.digest, &side.Types(), side.server.types, received.list, diff);
        }

        const bool reached = side.server.failing.Attempts() >= attempt;
        side.server.failing.DisableFailure();
        if (!reached) {
            REQUIRE(done);
            CHECK((diff.serverOnly == 1 && diff.changed == 1 && diff.types.Size() == 2));
            break;
        }

        CHECK(done.Error() == ErrorCode::OutOfMemory);
        ++failures;
    }

    CHECK(failures > 0);
}

// 엔진이 서버다. 배포 빌드는 까닭만 주고 타입을 말하지 않는다.
TEST(NetSchemaCompare_ServerTellsWhichTypesDiffer) {
    OtherClient other;
    Table table(NetMode::DedicatedServer);
    REQUIRE(table.Start());
    NetSchemaDigest digest;
    REQUIRE(digest.TryBuild(table.engine->Objects()));
    Array<NetSchemaListType> theirs = ListOf(digest);
    theirs[PlaceOf(theirs, ObjectTypeIdOf<ReplicaDefaultsActor>())].hash ^= 1;
    CHECK(theirs.TryRemoveAt(PlaceOf(theirs, ObjectTypeIdOf<PlayerController>())));
    other.types = &theirs;
    PeerClient& peer = table.peers[0];
    peer.state = &other;
    NetSessionClientDesc desc;
    desc.request.schemaHash = SchemaHashOf(*table.engine);
    desc.request.schemaHash.bytes[0] ^= 1;
    table.Connect(peer, Move(desc));
    REQUIRE(table.RunUntil([&]() noexcept { return peer.closed == 1; }));
    CHECK(peer.reason == NetCloseReason::SchemaMismatch && peer.accepted == 0);
    CHECK(table.state.logins == 0);
    CHECK(other.answers == (ROCKS_BUILD_RELEASE == 0 ? 1U : 0U));
    CHECK(peer.detail.IsEmpty() == (ROCKS_BUILD_RELEASE != 0));
    if (other.answers != 0) {
        CHECK((other.serverOnly == 1 && other.clientOnly == 0 && other.changed == 1));
        CHECK(other.missing.View() == StringView("PlayerController"));
        CHECK(other.other.View() == StringView("ReplicaDefaultsActor") && other.hasFields);
    }

    // 물은 접속이 자리를 남기지 않는다.
    PeerClient& same = table.Join(1);
    CHECK(table.RunUntil([&]() noexcept { return same.started == 1; }));
}

// 엔진이 접속하는 쪽이다. 답을 로그에 남기고, 끝난 까닭은 서버의 거절이다.
TEST(NetSchemaCompare_ClientLogsTheAnswerOfTheServer) {
    ExplainingServer explains;
    Table table(NetMode::Standalone);
    REQUIRE(table.Start());
    table.server.state = &explains;
    table.describesMismatch = true;
    table.Serve("Arena");
    NetSessionHash hash = table.server.session.SchemaHash();
    hash.bytes[0] ^= 1;
    table.server.session.SetSchemaHash(hash);
    GameLogCounter logs(table.allocator);
    REQUIRE(table.Host().TryConnect(table.connect));
    REQUIRE(table.RunUntilState(NetHostState::Offline));
    const NetHostEnd& end = table.Host().LastEnd();
    CHECK((end.reason == NetCloseReason::SchemaMismatch && end.byServer && end.beforeJoin));
    CHECK(!end.detail.IsEmpty());
    if (ROCKS_BUILD_RELEASE != 0) {
        CHECK(explains.asked == 0 && logs.errors == 0);
        return;
    }

    NetSchemaDigest digest;
    REQUIRE(digest.TryBuild(table.engine->Objects()));
    CHECK(explains.asked == 1 && explains.listed == digest.Types().Size());
    CHECK(logs.errors == 1 && Has(StringView(logs.last), "only the server has: Ghost"));
}

} // namespace rocks::net::test::net_schema_compare_tests_file
