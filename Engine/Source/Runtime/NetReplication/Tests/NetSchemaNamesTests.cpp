#include "NetReplicationTestSupport.h"

#include "../Private/NetStateWire.h"

#include <ReflectionTestFixtures/RpcFixture.generated.h>
#include <Base/InitializerList.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Memory/SystemAllocator.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetSchemaNames.h>
#include <TestSupport/NFailAllocator.h>

// 캡처 파일의 이름 표다(Docs/Design/GameNetworking 7.66절). 파일은 믿을 수 없다.
namespace rocks::net::test {
namespace net_schema_names_tests_file {

using namespace reflection_fixture;
using rocks::test::NFailAllocator;

struct Pair {
    uint8 unitCount = 0;
    uint8 lastUnit = 0;
};

// 양쪽이 쓴 이름이 모두 schema의 것과 같은지다.
TEST(NetSchemaNames_FilesKeepEveryName) {
    ReplicationTypes types;
    auto made = TryMakeNetCaptureNames(types.table);
    REQUIRE(made);
    NetSchemaNames names;
    REQUIRE(names.TryRead(made.Value()->Content()));
    REQUIRE((names.Count() == types.table.Count() && names.Count() > 5));
    CHECK(names.TypeAt(names.Count()) == nullptr);
    CHECK(names.TypeAt(NetStateNote::Unknown) == nullptr);
    uint32 rpcs = 0;
    uint32 readable = 0;
    for (uint32 number = 0; number < names.Count(); ++number) {
        const NetTypeSchema& type = *types.table.At(number);
        const NetNamedType& named = *names.TypeAt(number);
        CHECK(named.name == StringView(type.Schema().Name()));
        REQUIRE(named.fields.Size() == type.Schema().Fields().Size());
        for (usize field = 0; field < named.fields.Size(); ++field) {
            CHECK(named.fields[field].name == StringView(type.Schema().Fields()[field].name));
            CHECK(named.fields[field].form == type.Schema().FieldNode(field).form);
            readable += named.fields[field].isReadable ? 1 : 0;
        }

        REQUIRE(named.rpcs.Size() == type.Rpcs().Size());
        for (usize rpc = 0; rpc < named.rpcs.Size(); ++rpc) {
            CHECK(named.rpcs[rpc] == StringView(type.Rpcs()[rpc].FullName()));
            ++rpcs;
        }
    }

    CHECK((rpcs > 5 && readable > 20));
}

// 표는 타입을 쥐지 않는다. 캡처가 남아 있어도 모듈을 내릴 수 있다.
TEST(NetSchemaNames_TypesMayLeaveFirst) {
    SharedPtr<const NetCaptureNames> names;
    usize count = 0;
    {
        ReplicationTypes types;
        auto made = TryMakeNetCaptureNames(types.table);
        REQUIRE(made);
        names = Move(made.Value());
        count = types.table.Count();
        types.table = NetSchemaTable();
        types.schemas.Clear();
        CHECK(types.types.Unregister(types.childToken));
    }

    NetSchemaNames read;
    REQUIRE(read.TryRead(names->Content()));
    CHECK(read.Count() == count);
}

TEST(NetSchemaNames_DamagedTablesAreHarmless) {
    ReplicationTypes types;
    auto made = TryMakeNetCaptureNames(types.table);
    REQUIRE(made);
    const Span<const uint8> content = made.Value()->Content();
    NetSchemaNames names;
    for (usize size = 0; size < content.Size(); size += size < 600 ? 1 : 97) {
        CHECK(names.TryRead(content.Slice(0, size)).Error() == ErrorCode::CorruptData);
        CHECK(names.Count() == 0);
    }

    // 무엇으로 읽히든 값을 푸는 것이 안전하다.
    uint8 body[40];
    for (usize at = 0; at < sizeof(body); ++at) {
        body[at] = static_cast<uint8>(at * 73 + 5);
    }

    Array<uint8> changed(NetAllocator());
    REQUIRE(changed.TryAppend(content));
    SystemAllocator system;
    StringBuilder<256> text(system);
    uint32 accepted = 0;
    const usize limit = content.Size() < 4'000 ? content.Size() : 4'000;
    for (usize at = 0; at < limit; ++at) {
        for (const uint8 change : {uint8{1}, uint8{2}, uint8{4}, uint8{0x80}, uint8{0xFF}}) {
            changed[at] = static_cast<uint8>(content[at] ^ change);
            const auto read = names.TryRead(changed.View());
            CHECK((read || read.Error() == ErrorCode::CorruptData));
            accepted += read ? 1 : 0;
            for (uint32 number = 0; number < names.Count(); ++number) {
                for (const NetNamedField& field : names.TypeAt(number)->fields) {
                    for (const bool isController : {false, true}) {
                        text.Clear();
                        CHECK(DescribeNetNoteValue(
                            field, {.start = 3, .bits = 70, .isController = isController},
                            Span<const uint8>(body), text));
                        CHECK(!text.View().IsEmpty());
                    }
                }
            }
        }

        changed[at] = content[at];
    }

    CHECK(accepted > 0);
}

namespace {

// 필드 하나짜리 표다.
struct Table {
    Table(NetValueForm form, NetMathType math, ValueKind kind) noexcept {
        writer.WriteU32LE(1);
        Text("T");
        writer.WriteU32LE(1);
        Text("f");
        writer.WriteU8(static_cast<uint8>(form));
        writer.WriteU8(1);
        writer.WriteU8(static_cast<uint8>(math));
        writer.WriteU8(static_cast<uint8>(kind));
    }

    void Text(StringView text) noexcept {
        writer.WriteU32LE(static_cast<uint32>(text.ByteCount()));
        writer.WriteBytes(
            Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()));
    }

    // 값을 풀 수 있다고 읽혔는지다. 표 자체가 틀렸으면 isSound가 거짓이다.
    bool IsReadable() noexcept {
        writer.WriteU32LE(0); // RPC
        NetSchemaNames names;
        isSound = names.TryRead(bytes.View()).IsOk();
        return isSound && names.TypeAt(0)->fields[0].isReadable;
    }

    Array<uint8> bytes{NetAllocator()};
    ByteWriter writer{bytes};
    bool isSound = false;
};

} // namespace

// 읽기 함수가 전제하는 것을 어긴 마디는 풀지 않는다. 나머지 필드는 쓸 수 있게 표는 받는다.
TEST(NetSchemaNames_UnusableNodesAreNotRead) {
    const auto encoded = [](NetValueForm form, NetMathType math, ValueKind kind,
                            NetEncodingKind encoding, double precision, uint8 bits) noexcept {
        Table table(form, math, kind);
        for (uint32 side = 0; side < 2; ++side) {
            table.writer.WriteU8(static_cast<uint8>(encoding));
            if (encoding == NetEncodingKind::Step) {
                table.writer.WriteF64LE(precision);
            } else if (encoding == NetEncodingKind::Fixed) {
                table.writer.WriteF64LE(0.0);
                table.writer.WriteF64LE(1.0);
                table.writer.WriteF64LE(precision);
            } else if (encoding == NetEncodingKind::Direction ||
                       encoding == NetEncodingKind::Smallest) {
                table.writer.WriteU8(bits);
            }
        }

        const bool isReadable = table.IsReadable();
        CHECK(table.isSound);
        return isReadable;
    };
    constexpr auto Real = NetValueForm::Real;
    constexpr auto Vector = NetValueForm::Vector;
    constexpr auto Rotation = NetValueForm::Rotation;
    constexpr auto Angles = NetValueForm::Angles;
    constexpr auto None = NetMathType::None;
    constexpr auto Float = ValueKind::Float32;
    const double infinity = 1.0e308 * 10.0;
    CHECK(encoded(Real, None, Float, NetEncodingKind::Full, 0.0, 0));
    CHECK(encoded(Real, None, Float, NetEncodingKind::Step, 0.5, 0));
    CHECK(encoded(Real, None, Float, NetEncodingKind::Fixed, 0.01, 0));
    CHECK(encoded(Vector, NetMathType::Vec3, Float, NetEncodingKind::Direction, 0.0, 10));
    CHECK(encoded(Rotation, NetMathType::Quatd, Float, NetEncodingKind::Smallest, 0.0, 10));
    CHECK(encoded(Angles, NetMathType::Rotator, Float, NetEncodingKind::Short, 0.0, 0));
    CHECK(!encoded(Real, None, ValueKind::Int32, NetEncodingKind::Full, 0.0, 0));
    CHECK(!encoded(Real, NetMathType::Vec3, Float, NetEncodingKind::Full, 0.0, 0));
    CHECK(!encoded(Real, None, Float, NetEncodingKind::Short, 0.0, 0));
    CHECK(!encoded(Real, None, Float, NetEncodingKind::Scale, 0.0, 0));
    for (const double precision : {0.0, -1.0, infinity, infinity - infinity}) {
        CHECK(!encoded(Real, None, Float, NetEncodingKind::Step, precision, 0));
        CHECK(!encoded(Real, None, Float, NetEncodingKind::Fixed, precision, 0));
    }

    CHECK(!encoded(Real, None, Float, NetEncodingKind::Fixed, 1.0e-12, 0)); // 2^32단계를 넘는다
    CHECK(!encoded(Vector, None, Float, NetEncodingKind::Full, 0.0, 0));
    CHECK(!encoded(Vector, NetMathType::Quat, Float, NetEncodingKind::Full, 0.0, 0));
    CHECK(!encoded(Rotation, NetMathType::Vec3, Float, NetEncodingKind::Full, 0.0, 0));
    CHECK(!encoded(Angles, NetMathType::Quat, Float, NetEncodingKind::Full, 0.0, 0));
    for (const uint8 bits :
         {uint8{0}, uint8{NetMinComponentBits - 1}, uint8{NetMaxComponentBits + 1}, uint8{255}}) {
        CHECK(!encoded(Vector, NetMathType::Vec3, Float, NetEncodingKind::Direction, 0.0, bits));
        CHECK(!encoded(Rotation, NetMathType::Quat, Float, NetEncodingKind::Smallest, 0.0, bits));
    }

    CHECK(!Table(NetValueForm::Integer, None, Float).IsReadable());
    CHECK(Table(NetValueForm::Integer, None, ValueKind::Int16).IsReadable());
    Table ranged(NetValueForm::RangedInteger, None, Float);
    ranged.writer.WriteU64LE(0);
    ranged.writer.WriteU64LE(7);
    CHECK((!ranged.IsReadable() && ranged.isSound));
    // 값을 풀 수 없는 것에 푸는 법이 있다고 하면 표가 틀린 것이다.
    Table array(NetValueForm::List, None, Float);
    CHECK((!array.IsReadable() && !array.isSound));
}

// 열거형은 순번이 가리키는 값을 숫자로 보인다.
TEST(NetSchemaNames_EnumerationsShowTheirValues) {
    const auto made = [](Span<const int64> values, NetSchemaNames& names, Table& table) noexcept {
        table.writer.WriteU32LE(static_cast<uint32>(values.Size()));
        for (const int64 value : values) {
            table.writer.WriteU64LE(static_cast<uint64>(value));
        }

        if (values.IsEmpty()) {
            table.writer.WriteU64LE(0);
            table.writer.WriteU64LE(5);
        }

        table.writer.WriteU32LE(0); // RPC
        return names.TryRead(table.bytes.View()).IsOk();
    };
    const auto shown = [](const NetSchemaNames& names, uint32 bits, uint8 body) noexcept {
        SystemAllocator system;
        StringBuilder<64> out(system);
        CHECK(DescribeNetNoteValue(names.TypeAt(0)->fields[0], {.start = 0, .bits = bits},
                                   Span<const uint8>(&body, 1), out));
        String copy(NetAllocator());
        CHECK(copy.TryAssign(out.View()));
        return copy;
    };
    constexpr auto Enumeration = NetValueForm::Enumeration;
    const int64 stances[] = {-2, 0, 500};
    Table table(Enumeration, NetMathType::None, ValueKind::Int16);
    NetSchemaNames names;
    REQUIRE(made(stances, names, table));
    CHECK(shown(names, 2, 0).View() == StringView("-2"));
    CHECK(shown(names, 2, 2).View() == StringView("500"));
    CHECK(shown(names, 2, 3).View() == StringView("0x3")); // 없는 순번이다

    Table flags(Enumeration, NetMathType::None, ValueKind::UInt8);
    REQUIRE(made({}, names, flags));
    CHECK(shown(names, 3, 5).View() == StringView("5"));

    // 차례가 틀리거나 겹친 표, 수보다 짧은 표는 거절한다.
    const int64 unsorted[] = {1, 0};
    const int64 repeated[] = {1, 1};
    Table first(Enumeration, NetMathType::None, ValueKind::Int16);
    CHECK(!made(unsorted, names, first));
    Table second(Enumeration, NetMathType::None, ValueKind::Int16);
    CHECK(!made(repeated, names, second));
    Table cut(Enumeration, NetMathType::None, ValueKind::Int16);
    cut.writer.WriteU32LE(NumericLimits<uint32>::Max());
    CHECK((!cut.IsReadable() && !cut.isSound));
}

// struct의 멤버는 표의 차례로 읽는다. 길이를 모르는 것을 만나면 나머지는 bit로 보인다.
TEST(NetSchemaNames_MembersAreShownByName) {
    SystemAllocator system;
    const auto made = [](uint8 unitCount, uint8 lastUnit, NetSchemaNames& names,
                         Array<uint8>& bytes) noexcept {
        ByteWriter writer(bytes);
        const auto put = [&](const char* name, NetValueForm form, uint8 way) noexcept {
            writer.WriteU32LE(1);
            writer.WriteU8(static_cast<uint8>(name[0]));
            writer.WriteU8(static_cast<uint8>(form));
            writer.WriteU8(way);
            if (way == 1) {
                writer.WriteU8(0); // 수학 타입이 아니다
                writer.WriteU8(static_cast<uint8>(ValueKind::Bool));
            }
        };
        writer.WriteU32LE(1);
        writer.WriteU32LE(0); // 타입 이름
        writer.WriteU32LE(1);
        put("s", NetValueForm::Struct, 2);
        writer.WriteU8(unitCount);
        writer.WriteU32LE(3);
        writer.WriteU8(0);
        put("a", NetValueForm::Bool, 1);
        writer.WriteU8(1);
        put("r", NetValueForm::Object, 0);
        writer.WriteU8(lastUnit);
        put("b", NetValueForm::Bool, 1);
        writer.WriteU32LE(0); // RPC
        return names.TryRead(bytes.View()).IsOk();
    };
    const auto shows = [&](const NetSchemaNames& names, NetNotedAction action, uint8 body,
                           uint32 bits, StringView expected) noexcept {
        StringBuilder<64> out(system);
        CHECK(DescribeNetNoteValue(names.TypeAt(0)->fields[0], {.bits = bits, .action = action},
                                   Span<const uint8>(&body, 1), out));
        return out.View() == expected;
    };
    constexpr auto Create = NetNotedAction::Create;
    constexpr auto Update = NetNotedAction::Update;
    NetSchemaNames names;
    Array<uint8> plain(NetAllocator());
    REQUIRE(made(0, 0, names, plain));
    CHECK(shows(names, Create, 0b101, 3, "{a: true, r: null, b: true}"));
    CHECK(shows(names, Update, 0b101, 3, "{a: true, r: null, b: true}")); // mask가 없다
    CHECK(shows(names, Create, 0b10110, 5, "{a: false, r: 0xb}"));
    CHECK(shows(names, Create, 0b101, 2, "0x1")); // 쪽지보다 길다
    CHECK(shows(names, Create, 0b101, 4, "0x5")); // 쪽지보다 짧다

    Array<uint8> divided(NetAllocator());
    REQUIRE(made(3, 2, names, divided));
    uint8 body = 0;
    NetBitWriter writer{Span<uint8>(&body, 1)};
    NetFieldMask units;
    units.Set(2);
    WriteFieldMask(writer, units, 3);
    writer.WriteBool(true);
    REQUIRE(!writer.HasOverflowed());
    CHECK(shows(names, Update, body, static_cast<uint32>(writer.BitPosition()), "{b: true}"));

    // 없는 단위, 하나뿐인 단위, 넘은 단위 수는 틀린 표다.
    for (const auto& [unitCount, lastUnit] : {Pair{2, 2}, Pair{1, 0}, Pair{65, 2}}) {
        Array<uint8> wrong(NetAllocator());
        CHECK(!made(unitCount, lastUnit, names, wrong));
    }
}

// 안에 안을 거듭한 표로 읽는 쪽의 스택을 다 쓰게 할 수 없다.
TEST(NetSchemaNames_NestedMembersHaveALimit) {
    for (const uint32 depth : {16u, 17u, 100'000u}) {
        Array<uint8> bytes(NetAllocator());
        ByteWriter writer(bytes);
        writer.WriteU32LE(1);
        writer.WriteU32LE(0);
        writer.WriteU32LE(1);
        for (uint32 level = 0; level < depth; ++level) {
            writer.WriteU32LE(0);
            writer.WriteU8(static_cast<uint8>(NetValueForm::Struct));
            writer.WriteU8(2);
            writer.WriteU8(0);
            writer.WriteU32LE(1);
            writer.WriteU8(0);
        }

        writer.WriteU32LE(0);
        writer.WriteU8(static_cast<uint8>(NetValueForm::String));
        writer.WriteU8(0);
        writer.WriteU32LE(0);
        NetSchemaNames names;
        CHECK(names.TryRead(bytes.View()).IsOk() == (depth == 16));
    }
}

// 모르는 것이 든 표는 다른 판의 것이다. 아는 데까지만 읽으면 틀린 이름을 보인다.
TEST(NetSchemaNames_UnknownContentIsRefused) {
    for (const bool isLonger : {false, true}) {
        Table table(NetValueForm::Integer, NetMathType::None, ValueKind::Int16);
        table.writer.WriteU32LE(0); // RPC
        if (isLonger) {
            table.writer.WriteU8(0);
        }

        NetSchemaNames names;
        CHECK(names.TryRead(table.bytes.View()).IsOk() == !isLonger);
        CHECK(names.Count() == (isLonger ? 0U : 1U));
    }

    // 값을 풀지 않는 필드라도 형식은 아는 것이어야 한다.
    const auto last = static_cast<uint8>(NetValueForm::KeyedSet);
    for (const uint8 form : {last, static_cast<uint8>(last + 1), uint8{255}}) {
        Array<uint8> bytes(NetAllocator());
        ByteWriter writer(bytes);
        writer.WriteU32LE(1); // 타입
        writer.WriteU32LE(0); // 이름
        writer.WriteU32LE(1); // 필드
        writer.WriteU32LE(0);
        writer.WriteU8(form);
        writer.WriteU8(0);
        writer.WriteU32LE(0); // RPC
        NetSchemaNames names;
        CHECK(names.TryRead(bytes.View()).IsOk() == (form == last));
    }
}

// 작은 글이 메모리에서 몇십 배가 되므로 크기와 필드 수에 상한이 있다.
TEST(NetSchemaNames_TooLargeTablesAreRefused) {
    for (const uint32 count :
         {static_cast<uint32>(NetMaxSchemaFields), static_cast<uint32>(NetMaxSchemaFields) + 1}) {
        Array<uint8> bytes(NetAllocator());
        ByteWriter writer(bytes);
        writer.WriteU32LE(1);
        writer.WriteU32LE(0);
        writer.WriteU32LE(count);
        for (uint32 field = 0; field < count; ++field) {
            writer.WriteU32LE(0);
            writer.WriteU8(static_cast<uint8>(NetValueForm::String));
            writer.WriteU8(0);
        }

        writer.WriteU32LE(0);
        NetSchemaNames names;
        CHECK(names.TryRead(bytes.View()).IsOk() == (count == NetMaxSchemaFields));
    }

    // 나머지는 옳은 표다: 타입 하나의 이름이 길다.
    for (const usize size : {NetMaxCaptureNamesBytes, NetMaxCaptureNamesBytes + 1}) {
        constexpr usize Around = 4 * sizeof(uint32);
        Array<uint8> bytes(NetAllocator());
        ByteWriter writer(bytes);
        writer.WriteU32LE(1);
        writer.WriteU32LE(static_cast<uint32>(size - Around));
        REQUIRE(bytes.TryResize(size));
        NetSchemaNames names;
        const auto read = names.TryRead(bytes.View());
        CHECK((read.IsOk() == (size == NetMaxCaptureNamesBytes)));
        CHECK((read || read.Error() == ErrorCode::CorruptData));
    }
}

// 잘린 내용과 길이가 다른 쪽지는 값 대신 bit를 보인다.
TEST(NetSchemaNames_BitsAreShownWhenTheValueIsUnsure) {
    Table table(NetValueForm::Integer, NetMathType::None, ValueKind::UInt8);
    table.writer.WriteU32LE(0);
    NetSchemaNames names;
    REQUIRE(names.TryRead(table.bytes.View()));
    const NetNamedField& field = names.TypeAt(0)->fields[0];
    const uint8 body[12] = {0x34, 0x12, 0xFF, 1, 2, 3, 4, 5, 6, 7, 8, 9};
    const auto text = [&](uint32 start, uint32 bits) noexcept {
        SystemAllocator system;
        StringBuilder<64> out(system);
        CHECK(DescribeNetNoteValue(field, {.start = start, .bits = bits}, body, out));
        String copy(NetAllocator());
        CHECK(copy.TryAssign(out.View()));
        return copy;
    };
    const String whole = text(0, 16);
    CHECK(whole.View() == StringView("0x1234"));
    CHECK(text(4, 12).View() == StringView("0x123"));
    CHECK(text(0, 0).View() == StringView("0x0"));
    CHECK(text(0, 64).View() == StringView("0x504030201ff1234"));
    CHECK(text(0, 65).View() == StringView("0x504030201ff1234..."));
    CHECK(text(88, 16).View() == StringView("0x9...")); // 내용이 모자란다
    CHECK(text(96, 4).View() == StringView("0x0..."));
    CHECK(text(4'000'000'000, 4'000'000'000).View() == StringView("0x0..."));
}

TEST(NetSchemaNames_SurviveFailedAllocations) {
    ReplicationTypes types;
    auto made = TryMakeNetCaptureNames(types.table);
    REQUIRE(made);
    SystemAllocator system;
    NFailAllocator failing(system);
    ScopedNetAllocatorOverride memory(failing);
    for (const bool isReading : {false, true}) {
        bool hasFailed = true;
        uint32 failures = 0;
        for (uint64 attempt = 1; hasFailed; ++attempt) {
            REQUIRE(attempt < 2'000);
            NetSchemaNames names;
            failing.FailOnAttempt(attempt);
            ErrorCode error = ErrorCode::None;
            if (isReading) {
                const auto read = names.TryRead(made.Value()->Content());
                error = read ? ErrorCode::None : read.Error();
            } else {
                const auto again = TryMakeNetCaptureNames(types.table);
                error = again ? ErrorCode::None : again.Error();
            }

            hasFailed = failing.Attempts() >= attempt;
            failing.DisableFailure();
            CHECK(error == (hasFailed ? ErrorCode::OutOfMemory : ErrorCode::None));
            CHECK((!hasFailed || names.Count() == 0));
            failures += hasFailed ? 1 : 0;
        }

        CHECK(failures > 1);
    }
}

} // namespace net_schema_names_tests_file
} // namespace rocks::net::test
