#include <Core/Move.h>
#include <Core/Text/String.h>
#include <NetSession/NetAuthProvider.h>
#include <NetSession/NetSchemaExchange.h>
#include <NetSession/NetSessionMessages.h>
#include <NetSession/NetSessionStats.h>
#include <NetTestFixtures/NetSessionBed.h>
#include <NetTransport/NetTransportStats.h>
#include <TestSupport/Test.h>

// 타입이 달라 거절된 접속에서 어느 것이 다른지 묻고 답하는 메시지와 흐름의 시험이다
// (Docs/Design/GameNetworking 6.69·6.70절).
namespace rocks::net::test::net_schema_exchange_tests_file {
namespace {

constexpr uint32 TicksPerSecond = 60;

// ID가 step씩 커지는 count개다.
Array<NetSchemaListType> MakeTypes(usize count, uint64 step = 3) noexcept {
    Array<NetSchemaListType> types{NetAllocator()};
    CHECK(types.TryReserve(count));
    for (usize index = 0; index < count; ++index) {
        CHECK(types.TryPushBack(NetSchemaListType{(index + 1) * step, static_cast<uint32>(index)}));
    }

    return types;
}

// 목록의 메시지 하나다.
struct Part {
    Part(Span<const NetSchemaListType> types, uint32 part) noexcept {
        auto written = TryWriteSchemaListPart(types, part, Span<uint8>(bytes));
        CHECK(written);
        size = written ? written.Value() : 0;
    }

    Span<const uint8> View() const noexcept {
        return Span<const uint8>(bytes, size);
    }

    uint8 bytes[NetMaxSessionMessageBytes + 1] = {};
    usize size = 0;
};

ErrorCode ErrorOf(NetSchemaList& list, Span<const uint8> message) noexcept {
    auto added = list.TryAdd(message);
    return added ? ErrorCode::None : added.Error();
}

// 답을 써서 다시 읽은 것이다.
struct Answer {
    explicit Answer(const NetSchemaDiff& diff) noexcept {
        CHECK(TryWriteSchemaDiff(diff, message));
        CHECK(message.Size() <= NetMaxSchemaDiffBytes);
        CHECK(TryReadSchemaDiff(message.View(), read));
    }

    Array<uint8> message{NetAllocator()};
    NetSchemaDiff read;
};

NetSchemaDiff MakeDiff() noexcept {
    NetSchemaDiff diff;
    diff.clientOnly = 1;
    diff.serverOnly = 2;
    diff.changed = 2;
    CHECK(diff.fields.TryPushBack(NetSchemaDiffField{"health", 0x11223344}));
    CHECK(diff.fields.TryPushBack(NetSchemaDiffField{"armor", 7}));
    CHECK(diff.fields.TryPushBack(NetSchemaDiffField{"RequestFire", 8}));
    CHECK(diff.fields.TryPushBack(NetSchemaDiffField{"Burst", 9}));
    const NetSchemaDiffType types[] = {
        {.difference = NetSchemaDifference::ServerOnly, .id = 0x0102030405060708, .name = "Door"},
        {.difference = NetSchemaDifference::ClientOnly, .id = 9, .name = ""},
        {.id = 10,
         .name = "Player",
         .hasFields = true,
         .firstField = 0,
         .fieldCount = 2,
         .rpcCount = 1},
        // 필드를 싣지 않은 것과 필드가 없는 것은 다르다. 이것은 RPC만 있다.
        {.id = 11,
         .name = "Barrel",
         .hasFields = true,
         .firstField = 3,
         .fieldCount = 0,
         .rpcCount = 1}};
    CHECK(diff.types.TryAppend(Span<const NetSchemaDiffType>(types)));
    return diff;
}

struct AskingServer final : public NetSessionServerHandler {
    Result<void> DescribeSchemaDiff(NetSessionPlayer& player, const NetSchemaList& theirs,
                                    NetSchemaDiff& diff) noexcept override {
        ++asked;
        CHECK(player.State() == NetPlayerState::WaitingSchemaList);
        typeCount = theirs.TypeCount();
        listed = theirs.Types().Size();
        if (error != ErrorCode::None) {
            return Result<void>::Failure(error);
        }

        diff = MakeDiff();
        return Result<void>::Success();
    }

    ErrorCode error = ErrorCode::None;
    uint32 asked = 0;
    uint32 typeCount = 0;
    usize listed = 0;
};

struct RefusedClient final : public NetSessionClientHandler {
    bool ListSchemaTypes(Array<NetSchemaListType>& target) noexcept override {
        ++asked;
        if (types == nullptr) {
            return false;
        }

        CHECK(target.TryAppend(types->View()));
        return true;
    }

    void OnSchemaDiff(const NetSchemaDiff& diff) noexcept override {
        ++answers;
        CHECK(closed == 0);
        CHECK(diff.serverOnly == 2 && diff.types.Size() == 4);
        CHECK(diff.types[0].name == StringView("Door"));
    }

    void OnSessionClosed(const NetSessionEnd& end) noexcept override {
        ++closed;
        reason = end.reason;
        byServer = end.byServer;
        beforeJoin = end.beforeJoin;
        hasDetail = !end.detail.IsEmpty();
    }

    // null이면 목록을 보내지 않는다.
    const Array<NetSchemaListType>* types = nullptr;
    uint32 asked = 0;
    uint32 answers = 0;
    uint32 closed = 0;
    NetCloseReason reason = NetCloseReason::None;
    bool byServer = false;
    bool beforeJoin = false;
    bool hasDetail = false;
};

// 결과를 시험이 준다.
struct LaterAuth final : public NetAuthProvider {
    void BeginVerify(uint64 number, Span<const uint8>, const NetAuthContext&,
                     NetAuthSink& target) noexcept override {
        request = number;
        sink = &target;
    }

    void CancelVerify(uint64) noexcept override {
    }

    NetAuthSink* sink = nullptr;
    uint64 request = 0;
};

// 타입이 다른 접속자 최대 셋과 서버다.
struct Refusal {
    Refusal() noexcept {
        desc.server.auth = &auth;
        desc.server.worldName = "Arena";
        desc.server.tickRate = TicksPerSecond;
        desc.server.describeMismatch = true;
        desc.server.contentHash.bytes[0] = 1;
        desc.server.schemaHash.bytes[0] = 1;
        desc.seed = rocks::test::CurrentSeed();
    }

    void Start() noexcept {
        REQUIRE(bed.TryInitialize(Move(desc), server));
    }

    NetSessionClient& Join(uint32 index) noexcept {
        NetSessionClientDesc client;
        client.request.playerName = "Kim";
        client.request.contentHash.bytes[0] = 1;
        auto joined = bed.TryJoin(Move(client), clients[index]);
        CHECK(joined);
        return *joined.Value();
    }

    bool RunUntilClosed(uint32 index, uint32 ticks) noexcept {
        return bed.RunUntil([&]() noexcept { return clients[index].closed == 1; }, ticks);
    }

    // 어떻게 끝났든 플레이어가 보는 까닭은 서버가 거절한 것이다.
    void CheckReason(uint32 index) noexcept {
        const RefusedClient& client = clients[index];
        CHECK(client.closed == 1 && client.reason == NetCloseReason::SchemaMismatch);
        CHECK(client.byServer && client.beforeJoin && client.hasDetail);
    }

    uint32 WaitingCount() noexcept {
        uint32 count = 0;
        bed.Server().ForEachPlayer([&](NetSessionPlayer& player) noexcept {
            count += player.State() == NetPlayerState::WaitingSchemaList &&
                     player.Connection().State() == NetConnectionState::Open;
        });
        return count;
    }

    uint32 PlayerCount() noexcept {
        uint32 count = 0;
        bed.Server().ForEachPlayer([&](NetSessionPlayer&) noexcept { ++count; });
        return count;
    }

    uint64 HostTotal(const NetStat& stat) noexcept {
        return bed.Server().Endpoint().Stats().Host().Total(stat);
    }

    NetAuthNone auth;
    NetSessionBedDesc desc;
    AskingServer server;
    RefusedClient clients[3];
    NetSessionBed bed; // 위의 것들보다 먼저 없어진다
};

} // namespace

TEST(NetSchemaExchange_ListsOfEverySizeArrive) {
    struct Case {
        usize count;
        uint32 parts;
    };
    const Case cases[] = {{0, 1}, {1, 1}, {300, 1}, {301, 2}, {2'400, 8}, {2'401, 8}, {5'000, 8}};
    for (const Case& each : cases) {
        const Array<NetSchemaListType> types = MakeTypes(each.count);
        CHECK(NetSchemaListPartCount(each.count) == each.parts);
        NetSchemaList list;
        for (uint32 part = 0; part < each.parts; ++part) {
            auto added = list.TryAdd(Part(types.View(), part).View());
            REQUIRE(added);
            CHECK(added.Value() == (part + 1 == each.parts));
        }

        const usize sent = each.count < NetMaxSchemaListTypes ? each.count : NetMaxSchemaListTypes;
        CHECK(list.TypeCount() == each.count && list.IsCut() == (sent < each.count));
        REQUIRE(list.Types().Size() == sent);
        for (usize index = 0; index < sent; ++index) {
            CHECK(list.Types()[index] == types[index]);
        }

        // 다 온 뒤의 것과 없는 차례는 틀렸다.
        CHECK(ErrorOf(list, Part(types.View(), each.parts - 1).View()) == ErrorCode::CorruptData);
        uint8 buffer[NetMaxSessionMessageBytes];
        CHECK(TryWriteSchemaListPart(types.View(), each.parts, Span<uint8>(buffer)).Error() ==
              ErrorCode::InvalidArgument);
        list.Clear();
        CHECK(list.Types().IsEmpty() && list.TypeCount() == 0);
        CHECK(list.TryAdd(Part(types.View(), 0).View()));
    }

    uint8 small[NetSchemaListPartTypes * 12];
    CHECK(TryWriteSchemaListPart(MakeTypes(300).View(), 0, Span<uint8>(small)).Error() ==
          ErrorCode::CapacityExceeded);
}

TEST(NetSchemaExchange_BadListsAreRefused) {
    const Array<NetSchemaListType> types = MakeTypes(700);
    const Part first(types.View(), 0);
    const Part second(types.View(), 1);
    const Part third(types.View(), 2);
    {
        // 차례가 틀렸다.
        NetSchemaList list;
        CHECK(ErrorOf(list, second.View()) == ErrorCode::CorruptData);
    }

    {
        // 같은 것이 두 번 왔다. 건너뛰었다.
        NetSchemaList list;
        REQUIRE(list.TryAdd(first.View()));
        CHECK(ErrorOf(list, first.View()) == ErrorCode::CorruptData);
        CHECK(ErrorOf(list, third.View()) == ErrorCode::CorruptData);
    }

    {
        // 전체 수가 다르다. 메시지 하나로는 맞다.
        NetSchemaList list;
        REQUIRE(list.TryAdd(first.View()));
        const Array<NetSchemaListType> more = MakeTypes(701);
        CHECK(ErrorOf(list, Part(more.View(), 1).View()) == ErrorCode::CorruptData);
    }

    {
        // 메시지 사이에서 ID가 작아진다.
        NetSchemaList list;
        REQUIRE(list.TryAdd(first.View()));
        const Array<NetSchemaListType> smaller = MakeTypes(700, 1);
        CHECK(ErrorOf(list, Part(smaller.View(), 1).View()) == ErrorCode::CorruptData);
    }

    // 메시지 안에서 작아진다. 같은 것은 있을 수 있다.
    NetSchemaListType pair[] = {{5, 1}, {5, 2}};
    NetSchemaList equal;
    CHECK(equal.TryAdd(Part(Span<const NetSchemaListType>(pair), 0).View()));
    pair[1].id = 4;
    NetSchemaList shrinking;
    CHECK(ErrorOf(shrinking, Part(Span<const NetSchemaListType>(pair), 0).View()) ==
          ErrorCode::CorruptData);

    // 잘렸거나 남는다.
    Part whole(types.View(), 0);
    for (usize size = 0; size <= whole.size + 1; ++size) {
        NetSchemaList list;
        const bool good = size == whole.size;
        CHECK((ErrorOf(list, Span<const uint8>(whole.bytes, size)) == ErrorCode::None) == good);
        CHECK(good || list.Types().IsEmpty());
    }

    whole.bytes[0] = static_cast<uint8>(NetSessionMessageKind::SchemaDiff);
    NetSchemaList other;
    CHECK(ErrorOf(other, whole.View()) == ErrorCode::CorruptData);
}

TEST(NetSchemaExchange_AnswersRoundTrip) {
    const NetSchemaDiff diff = MakeDiff();
    const Answer answer(diff);
    const NetSchemaDiff& read = answer.read;
    CHECK(read.clientOnly == 1 && read.serverOnly == 2 && read.changed == 2);
    REQUIRE(read.types.Size() == diff.types.Size());
    for (usize index = 0; index < read.types.Size(); ++index) {
        const NetSchemaDiffType& from = diff.types[index];
        const NetSchemaDiffType& to = read.types[index];
        CHECK(to.difference == from.difference && to.id == from.id && to.name == from.name);
        CHECK(to.hasFields == from.hasFields && to.fieldCount == from.fieldCount);
        CHECK(to.rpcCount == from.rpcCount);
    }

    const Span<const NetSchemaDiffField> fields = read.FieldsOf(read.types[2]);
    REQUIRE(fields.Size() == 2);
    CHECK(fields[0].name == StringView("health") && fields[0].hash == 0x11223344);
    CHECK(fields[1].name == StringView("armor") && fields[1].hash == 7);
    const Span<const NetSchemaDiffField> rpcs = read.RpcsOf(read.types[2]);
    REQUIRE(rpcs.Size() == 1);
    CHECK(rpcs[0].name == StringView("RequestFire") && rpcs[0].hash == 8);
    const Span<const NetSchemaDiffField> alone = read.RpcsOf(read.types[3]);
    REQUIRE((alone.Size() == 1 && read.FieldsOf(read.types[3]).IsEmpty()));
    CHECK(alone[0].name == StringView("Burst") && alone[0].hash == 9);

    // 다른 것이 없어도 답은 있다.
    const Answer nothing{NetSchemaDiff{}};
    CHECK(nothing.read.types.IsEmpty() && nothing.read.changed == 0);
}

TEST(NetSchemaExchange_LongAnswersKeepTheNames) {
    // 이름은 글자의 중간에서 자르지 않고, 제어 문자가 든 것은 보내지 않는다.
    String name{NetAllocator()};
    REQUIRE(name.TryAppend("x"));
    while (name.ByteCount() <= NetMaxSchemaNameBytes) {
        REQUIRE(name.TryAppend("\xEB\xAC\xB8"));
    }

    const StringView cut = NetShortSchemaName(name.View());
    CHECK(cut.ByteCount() == 127 && cut.IsValidUtf8());
    CHECK(NetShortSchemaName("health") == StringView("health"));
    CHECK(NetShortSchemaName("a\nb") == StringView("?"));

    // 필드와 RPC가 많은 타입 여덟이다. 그것은 든 만큼만 가고 이름은 모두 간다.
    NetSchemaDiff wide;
    wide.changed = 8;
    for (uint32 index = 0; index < 200; ++index) {
        REQUIRE(wide.fields.TryPushBack(NetSchemaDiffField{cut.TryLeftBytes(40).Value(), index}));
    }

    for (uint32 index = 0; index < 8; ++index) {
        REQUIRE(wide.types.TryPushBack(NetSchemaDiffType{.id = index,
                                                         .name = "Wide",
                                                         .hasFields = true,
                                                         .firstField = 0,
                                                         .fieldCount = 120,
                                                         .rpcCount = 80}));
    }

    const Answer some(wide);
    REQUIRE(some.read.types.Size() == 8);
    uint32 detailed = 0;
    for (const NetSchemaDiffType& type : some.read.types) {
        CHECK(type.name == StringView("Wide") &&
              (!type.hasFields || (type.fieldCount == 120 && type.rpcCount == 80)));
        detailed += type.hasFields;
    }

    CHECK(detailed == 1);

    // 이름만으로 넘친다. 앞의 것만 가고 수는 그대로다. 필드는 그 뒤의 자리를 쓴다.
    NetSchemaDiff many;
    many.serverOnly = 1'000;
    for (uint32 index = 0; index < 1'000; ++index) {
        REQUIRE(many.types.TryPushBack(NetSchemaDiffType{
            .difference = NetSchemaDifference::ServerOnly, .id = index, .name = name.View()}));
    }

    const Answer few(many);
    CHECK(few.read.serverOnly == 1'000);
    CHECK(few.read.types.Size() == NetMaxSchemaDiffNameBytes / (12 + 127));
    CHECK(few.read.types[0].name == cut);
}

TEST(NetSchemaExchange_DamagedAnswersNeverBreakTheReader) {
    Array<uint8> message{NetAllocator()};
    NetSchemaDiff diff = MakeDiff();
    REQUIRE(TryWriteSchemaDiff(diff, message));
    for (usize size = 0; size < message.Size(); ++size) {
        NetSchemaDiff read;
        CHECK(TryReadSchemaDiff(message.View().Left(size), read).Error() == ErrorCode::CorruptData);
    }

    for (usize bit = 0; bit < message.Size() * 8; ++bit) {
        const uint8 flipped = static_cast<uint8>(1U << (bit % 8));
        message[bit / 8] = static_cast<uint8>(message[bit / 8] ^ flipped);
        NetSchemaDiff read;
        auto result = TryReadSchemaDiff(message.View(), read);
        CHECK(result || result.Error() == ErrorCode::CorruptData);
        if (result) {
            // 읽힌 것은 다시 쓸 수 있다.
            CHECK(Answer(read).message.Size() == message.Size());
        }

        message[bit / 8] = static_cast<uint8>(message[bit / 8] ^ flipped);
    }

    REQUIRE(message.TryPushBack(uint8{0}));
    NetSchemaDiff longer;
    CHECK(TryReadSchemaDiff(message.View(), longer).Error() == ErrorCode::CorruptData);

    // 실은 것이 전체 수보다 많다.
    diff.serverOnly = 0;
    REQUIRE(TryWriteSchemaDiff(diff, message));
    NetSchemaDiff read;
    CHECK(TryReadSchemaDiff(message.View(), read).Error() == ErrorCode::CorruptData);
}

// 거절당한 접속자가 목록을 보내고 답을 받은 뒤 끝난다. 정원보다 많은 타입도 여덟 메시지로 간다.
TEST(NetSchemaExchange_RefusedClientsLearnWhatDiffers) {
    const usize counts[] = {0, 5, 2'401};
    for (const usize count : counts) {
        const Array<NetSchemaListType> types = MakeTypes(count);
        Refusal refusal;
        refusal.Start();
        refusal.clients[0].types = &types;
        refusal.Join(0);
        REQUIRE(refusal.RunUntilClosed(0, 3 * TicksPerSecond));
        refusal.CheckReason(0);
        CHECK(refusal.clients[0].asked == 1 && refusal.clients[0].answers == 1);
        CHECK(refusal.server.asked == 1 && refusal.server.typeCount == count);
        CHECK(refusal.server.listed ==
              (count < NetMaxSchemaListTypes ? count : NetMaxSchemaListTypes));
        CHECK(refusal.HostTotal(NetSessionRejectedStat(NetCloseReason::SchemaMismatch)) == 1);
        refusal.bed.Run(10);
        CHECK(refusal.PlayerCount() == 0 && refusal.bed.Server().SeatCount() == 0);
    }
}

TEST(NetSchemaExchange_EitherSideMayStayQuiet) {
    const Array<NetSchemaListType> types = MakeTypes(5);
    {
        // 배포한 클라이언트처럼 목록을 주지 않는다. 기다리지 않고 끝난다.
        Refusal refusal;
        refusal.Start();
        refusal.Join(0);
        REQUIRE(refusal.RunUntilClosed(0, TicksPerSecond / 2));
        refusal.CheckReason(0);
        CHECK(refusal.clients[0].asked == 1 && refusal.server.asked == 0);
    }

    {
        // 배포한 서버처럼 묻지 않는다.
        Refusal refusal;
        refusal.desc.server.describeMismatch = false;
        refusal.Start();
        refusal.clients[0].types = &types;
        refusal.Join(0);
        REQUIRE(refusal.RunUntilClosed(0, TicksPerSecond / 2));
        CHECK(refusal.clients[0].reason == NetCloseReason::SchemaMismatch);
        CHECK(refusal.clients[0].asked == 0 && !refusal.clients[0].hasDetail);
        CHECK(refusal.server.asked == 0);
    }

    // 서버가 답을 만들지 못했다. 거절은 그대로다.
    Refusal refusal;
    refusal.Start();
    refusal.server.error = ErrorCode::OutOfMemory;
    refusal.clients[0].types = &types;
    refusal.Join(0);
    REQUIRE(refusal.RunUntilClosed(0, 3 * TicksPerSecond));
    refusal.CheckReason(0);
    CHECK(refusal.server.asked == 1 && refusal.clients[0].answers == 0);
}

// 다른 까닭의 거절은 목록을 청하지 않는다.
TEST(NetSchemaExchange_OnlyOtherTypesAreExplained) {
    const Array<NetSchemaListType> types = MakeTypes(5);
    Refusal refusal;
    refusal.desc.server.schemaHash = {};
    refusal.desc.server.contentHash.bytes[0] = 2;
    refusal.Start();
    refusal.clients[0].types = &types;
    refusal.Join(0);
    REQUIRE(refusal.RunUntilClosed(0, TicksPerSecond / 2));
    CHECK(refusal.clients[0].reason == NetCloseReason::ContentMismatch);
    CHECK(refusal.clients[0].asked == 0 && refusal.server.asked == 0);
}

// 틀린 목록은 답을 받지 못하고, 위반으로 센다.
TEST(NetSchemaExchange_BadListsEndTheConnection) {
    Array<NetSchemaListType> types = MakeTypes(5);
    types[4].id = 1;
    Refusal refusal;
    refusal.Start();
    refusal.clients[0].types = &types;
    refusal.Join(0);
    REQUIRE(refusal.RunUntilClosed(0, 3 * TicksPerSecond));
    refusal.CheckReason(0);
    CHECK(refusal.server.asked == 0 && refusal.clients[0].answers == 0);
    // 서버는 Close를 세 번 보낸 뒤에 연결을 놓으며 센다.
    refusal.bed.Run(10);
    CHECK(refusal.HostTotal(NetSessionClosedStat(NetCloseReason::ProtocolViolation)) == 1);
    CHECK(refusal.PlayerCount() == 0);
}

// 답한 뒤에 또 온 목록은 다시 견주지 않는다. 위반이다.
TEST(NetSchemaExchange_OnlyOneListIsAnswered) {
    const Array<NetSchemaListType> types = MakeTypes(5);
    Refusal refusal;
    refusal.Start();
    refusal.clients[0].types = &types;
    NetSessionClient& client = refusal.Join(0);
    REQUIRE(refusal.bed.RunUntil(
        [&]() noexcept { return client.State() == NetSessionClientState::Rejected; }, 60));
    CHECK(client.Connection()->TrySendMessage(Part(types.View(), 0).View()));
    REQUIRE(refusal.RunUntilClosed(0, TicksPerSecond));
    refusal.CheckReason(0);
    refusal.bed.Run(10);
    CHECK(refusal.server.asked == 1 && refusal.clients[0].answers <= 1);
    CHECK(refusal.HostTotal(NetSessionClosedStat(NetCloseReason::ProtocolViolation)) == 1);
    CHECK(refusal.PlayerCount() == 0);
}

// 긴 목록은 메시지마다 시한을 다시 센다. 중간에 멈춘 상대는 마지막 메시지부터 2초를 넘기지 못한다.
TEST(NetSchemaExchange_EveryMessageRestartsTheTimeout) {
    const Array<NetSchemaListType> types = MakeTypes(2'400);
    Refusal refusal;
    refusal.Start();
    refusal.clients[0].types = &types;
    NetSessionClient& client = refusal.Join(0);
    REQUIRE(refusal.bed.RunUntil([&]() noexcept { return refusal.WaitingCount() == 1; }, 60));
    refusal.bed.Run(TicksPerSecond);
    CHECK(refusal.WaitingCount() == 1);
    refusal.bed.SetStalled(client, true);
    // 기다리기 시작한 지 2초가 넘었다.
    refusal.bed.Run(TicksPerSecond + TicksPerSecond / 4);
    CHECK(refusal.WaitingCount() == 1);
    refusal.bed.Run(TicksPerSecond);
    CHECK(refusal.WaitingCount() == 0 && refusal.PlayerCount() == 0);
    CHECK(refusal.server.asked == 0);
}

// 신원을 확인하는 사이 서버의 타입이 바뀌었다. 확인을 마친 상대도 자리를 내놓고 까닭을 듣는다.
TEST(NetSchemaExchange_VerifiedClientsGiveUpTheirSeat) {
    const Array<NetSchemaListType> types = MakeTypes(5);
    LaterAuth later;
    Refusal refusal;
    refusal.desc.server.auth = &later;
    refusal.desc.server.schemaHash = {};
    refusal.Start();
    refusal.clients[0].types = &types;
    NetSessionClient& client = refusal.Join(0);
    REQUIRE(refusal.bed.RunUntil([&]() noexcept { return later.sink != nullptr; }, 60));
    NetSessionServer& server = refusal.bed.Server();
    CHECK(server.SeatCount() == 1);
    NetSessionHash grown;
    grown.bytes[0] = 1;
    server.SetSchemaHash(grown);
    later.sink->OnVerified(later.request, Result<NetAuthResult>::Success(NetAuthResult{}));
    CHECK(refusal.WaitingCount() == 1 && server.SeatCount() == 0);
    // 받아들인 접속자가 아니므로 World를 바꾸는 것을 막지 않고, 답도 그대로 받는다.
    CHECK(server.TrySetWorld("/Game/Maps/Next", ""));
    REQUIRE(refusal.RunUntilClosed(0, TicksPerSecond));
    refusal.CheckReason(0);
    CHECK(refusal.server.asked == 1 && refusal.clients[0].answers == 1);
    CHECK(client.Accepted() == nullptr);
}

// 목록을 기다리는 동안 서버가 닫힌다. 답은 없고 까닭은 거절이다.
TEST(NetSchemaExchange_ClosingServersDoNotAnswer) {
    const Array<NetSchemaListType> types = MakeTypes(2'400);
    Refusal refusal;
    refusal.Start();
    refusal.clients[0].types = &types;
    refusal.Join(0);
    REQUIRE(refusal.bed.RunUntil([&]() noexcept { return refusal.WaitingCount() == 1; }, 60));
    refusal.bed.Run(10);
    refusal.bed.Server().CloseAll(NetCloseReason::ServerShutdown, "bye");
    CHECK(refusal.WaitingCount() == 0);
    REQUIRE(refusal.RunUntilClosed(0, TicksPerSecond));
    refusal.CheckReason(0);
    refusal.bed.Run(10);
    CHECK(refusal.server.asked == 0 && refusal.clients[0].answers == 0);
    CHECK(refusal.PlayerCount() == 0);
}

// 목록을 보내겠다고 한 뒤 사라진 상대는 자리를 오래 차지하지 못한다.
TEST(NetSchemaExchange_WaitingEnds) {
    const Array<NetSchemaListType> types = MakeTypes(5);
    Refusal refusal;
    refusal.Start();
    refusal.clients[0].types = &types;
    NetSessionClient& client = refusal.Join(0);
    REQUIRE(refusal.bed.RunUntil([&]() noexcept { return refusal.WaitingCount() == 1; }, 60));
    refusal.bed.SetStalled(client, true);
    CHECK(refusal.bed.Server().SeatCount() == 0);
    refusal.bed.Run(TicksPerSecond);
    CHECK(refusal.WaitingCount() == 1);
    refusal.bed.Run(TicksPerSecond + TicksPerSecond / 2);
    CHECK(refusal.WaitingCount() == 0 && refusal.PlayerCount() == 0);
    refusal.bed.SetStalled(client, false);
    REQUIRE(refusal.RunUntilClosed(0, TicksPerSecond));
    CHECK(refusal.clients[0].reason == NetCloseReason::SchemaMismatch);
}

// 목록이 와 있는데 받기와 보내기 사이에서 멈췄다. 읽기 앞에 닫지 않고, 까닭을 듣는다.
TEST(NetSchemaExchange_ListsWaitThroughAStall) {
    const Array<NetSchemaListType> types = MakeTypes(5);
    Refusal refusal;
    refusal.Start();
    refusal.clients[0].types = &types;
    refusal.Join(0);
    REQUIRE(refusal.bed.RunUntil([&]() noexcept { return refusal.WaitingCount() == 1; }, 60));
    NetSessionServer& server = refusal.bed.Server();
    CHECK(server.Receive(refusal.bed.Tick()));
    refusal.bed.StallServer(5 * TicksPerSecond);
    CHECK(server.Send(refusal.bed.Tick()));
    CHECK(refusal.WaitingCount() == 1);
    REQUIRE(refusal.RunUntilClosed(0, TicksPerSecond));
    refusal.CheckReason(0);
    CHECK((refusal.server.asked == 1 && refusal.clients[0].answers == 1));
}

// 답을 기다리다 나가도 까닭은 거절이다.
TEST(NetSchemaExchange_LeavingWhileWaitingKeepsTheReason) {
    const Array<NetSchemaListType> types = MakeTypes(5);
    Refusal refusal;
    refusal.Start();
    refusal.clients[0].types = &types;
    NetSessionClient& client = refusal.Join(0);
    REQUIRE(refusal.bed.RunUntil(
        [&]() noexcept { return client.State() == NetSessionClientState::Rejected; }, 60));
    CHECK(client.TryReportWorldReady().Error() == ErrorCode::NotReady &&
          client.Accepted() == nullptr);
    client.Disconnect();
    REQUIRE(refusal.RunUntilClosed(0, TicksPerSecond));
    refusal.CheckReason(0);
    refusal.bed.Run(10);
    CHECK(refusal.PlayerCount() == 0);
}

// 기다리는 연결도 참가 전 한도에 든다. 넘치면 오래된 것부터 닫는다.
TEST(NetSchemaExchange_WaitingConnectionsAreLimited) {
    const Array<NetSchemaListType> types = MakeTypes(5);
    Refusal refusal;
    refusal.desc.server.limits.maxPending = 1;
    refusal.Start();
    for (uint32 index = 0; index < 3; ++index) {
        refusal.clients[index].types = &types;
        NetSessionClient& client = refusal.Join(index);
        const uint64 before =
            refusal.HostTotal(NetSessionRejectedStat(NetCloseReason::SchemaMismatch));
        REQUIRE(refusal.bed.RunUntil(
            [&]() noexcept {
                return refusal.HostTotal(NetSessionRejectedStat(NetCloseReason::SchemaMismatch)) >
                       before;
            },
            60));
        // 거절을 받은 그 자리에서 사라진다.
        refusal.bed.SetStalled(client, true);
        CHECK(refusal.WaitingCount() == 1);
    }
}

// 잃고 뒤바뀌는 망에서도 까닭은 언제나 전해지고, 답은 많아야 하나다.
TEST(NetSchemaExchange_SurvivesABadNetwork) {
    const Array<NetSchemaListType> types = MakeTypes(2'400);
    Refusal refusal;
    refusal.desc.conditions = NetSimulationPresetConditions(NetSimulationPreset::Poor);
    refusal.desc.conditions.duplicatePercent = 5.0F;
    refusal.desc.conditions.reorderPercent = 5.0F;
    refusal.Start();
    for (uint32 index = 0; index < 3; ++index) {
        refusal.clients[index].types = &types;
        refusal.Join(index);
    }

    for (uint32 index = 0; index < 3; ++index) {
        REQUIRE(refusal.RunUntilClosed(index, 40 * TicksPerSecond));
        CHECK(refusal.clients[index].reason == NetCloseReason::SchemaMismatch);
        CHECK(refusal.clients[index].answers <= 1);
    }

    CHECK(refusal.server.asked <= 3);
    CHECK(refusal.server.asked == 0 || refusal.server.listed == types.Size());
}

} // namespace rocks::net::test::net_schema_exchange_tests_file
