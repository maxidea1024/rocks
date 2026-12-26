#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Time/DateTime.h>
#include <Core/Time/TimeSpan.h>
#include <Localization/CodeTextId.h>
#include <Localization/CodeTextRegistry.h>
#include <Localization/Loc.h>
#include <Localization/TextAllocatorOverride.h>
#include <Localization/TextHistory.h>
#include <Localization/TextWallClock.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>
#include "TextContextTestSupport.h"

// 조합 문구의 이력 byte 형식(Localization/TextHistory.h — Docs/Design/Localization 4.9절 "LZ7 구현
// 규칙") 시험이다. 리플렉션 codec과 wire Text 형태 4는 Serialization TextWireTests와
// ObjectSerialization TextGraphTests가 본다.
using namespace rocks;

namespace text_history_tests_file {

namespace {

constexpr TextId LineId{0x4849, 0x5354};
constexpr StringView JoinedSource = "{Player} joined with {Count, plural, one {# item} "
                                    "other {# items}}";

Text Localized(TextId id, uint64 revision, StringView source) noexcept {
    auto made = Text::Localized(id, revision, source);
    if (!made) {
        platform::Fatal("test text creation failed");
    }

    return Move(made.Value());
}

bool SameBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    return left.Size() == right.Size() &&
           (left.IsEmpty() || platform::MemoryEquals(left.Data(), right.Data(), left.Size()));
}

ErrorCode CheckError(Span<const uint8> bytes) noexcept {
    auto checked = CheckTextHistory(bytes);
    return checked ? ErrorCode::None : checked.Error();
}

ErrorCode ReadError(Span<const uint8> bytes) noexcept {
    auto read = ReadTextHistory(bytes);
    return read ? ErrorCode::None : read.Error();
}

// 검사와 읽기가 모두 expected로 거부하는지다.
bool Rejects(Span<const uint8> bytes, ErrorCode expected) noexcept {
    return CheckError(bytes) == expected && ReadError(bytes) == expected;
}

String Shown(const Text& text, const TextContextSnapshot& context) noexcept {
    auto resolved = ResolveText(text, context);
    if (!resolved) {
        platform::Fatal("test text could not be resolved");
    }

    return Move(resolved.Value().value);
}

// text가 이력으로 왕복하는지 본다: 읽은 값이 같은 이력이고 다시 쓴 byte가 같다.
void CheckRoundTrip(Allocator& allocator, const Text& text) noexcept {
    CHECK(IsComposedText(text));
    Array<uint8> bytes(allocator);
    REQUIRE(WriteTextHistory(text, bytes));
    CHECK(CheckError(bytes.View()) == ErrorCode::None);
    auto read = ReadTextHistory(bytes.View());
    REQUIRE(read);
    CHECK(read.Value().IsIdentical(text));
    Array<uint8> again(allocator);
    REQUIRE(WriteTextHistory(read.Value(), again));
    CHECK(SameBytes(bytes.View(), again.View()));
}

// 인자 이름 "A<index>"를 out에 쓴다.
StringView ArgumentName(FixedStringBuilder& out, usize index) noexcept {
    if (!out.TryAppendFormat("A{}", index)) {
        platform::Fatal("test argument name does not fit");
    }

    return out.View();
}

// values를 모두 인자로 쓰는 조합 문구다(pattern은 "{A0}{A1}…" Invariant).
Text Wide(Allocator& allocator, Span<const Text> values) noexcept {
    char names[MaxTextArguments][8];
    Array<TextArgument> arguments(allocator);
    String pattern(allocator);
    for (usize index = 0; index < values.Size(); ++index) {
        FixedStringBuilder name{Span<char>(names[index])};
        const StringView shown = ArgumentName(name, index);
        if (!arguments.TryPushBack(TextArgument{shown, values[index]}) || !pattern.TryAppend("{") ||
            !pattern.TryAppend(shown) || !pattern.TryAppend("}")) {
            platform::Fatal("test pattern could not be built");
        }
    }

    return Text::Format(Text::FromValue(pattern.View()), arguments.View());
}

// 정수 count개를 인자로 쓰는 조합 문구다(노드 수 = 2 + count).
Text WideIntegers(Allocator& allocator, usize count) noexcept {
    Array<Text> values(allocator);
    for (usize index = 0; index < count; ++index) {
        if (!values.TryPushBack(Text::Integer(static_cast<int64>(index)))) {
            platform::Fatal("test values could not be built");
        }
    }

    return Wide(allocator, values.View());
}

// 깊이가 depth인 이력이다(가장 안은 정수, 바깥마다 "{A}" pattern 하나).
Text Nested(uint32 depth) noexcept {
    const Text pattern = Text::FromValue("{A}");
    Text value = Text::Integer(7);
    for (uint32 level = 1; level < depth; ++level) {
        value = Text::Format(pattern, {{"A", value}});
    }

    return value;
}

// 시험이 등록부를 바꾸면 끝에 비운다(다른 시험이 빈 등록부를 본다).
struct RegistryScope {
    ~RegistryScope() noexcept {
        ClearCodeTextRegistry();
    }
};

} // namespace

// 표지와 칸의 byte는 파일·네트워크에 남는 계약이다.
TEST(TextHistory_BytesMatchGolden) {
    SystemAllocator allocator;
    const Text integer = Text::Integer(-2);
    Array<uint8> bytes(allocator);
    REQUIRE(WriteTextHistory(integer, bytes));
    const uint8 integerGolden[] = {5, 0xFE, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    CHECK(SameBytes(bytes.View(), integerGolden));

    // 코드 문구 pattern에 잎·숫자 종류를 모두 넣는다.
    const Text key = Loc("Hist.G", "{I}{L}{S}{U}{R}");
    const Text plain = Text::FromValue("ab");
    const Text line = Localized(TextId{0x0102030405060708ull, 0x1112131415161718ull}, 3, "c");
    const Text all = Text::Format(
        key, {{"I", plain}, {"L", line}, {"S", int32{-1}}, {"U", uint32{2}}, {"R", 0.5}});
    bytes.Clear();
    REQUIRE(WriteTextHistory(all, bytes));
    const uint8 golden[] = {
        4,                                                                 // Format
        3,    6,    'H',  'i',  's',  't',  '.',  'G',                     // CodeLiteral 키
        15,   0,    0,    0,                                               // 원문 길이
        '{',  'I',  '}',  '{',  'L',  '}',  '{',  'S',  '}',               // 원문
        '{',  'U',  '}',  '{',  'R',  '}',                                 //
        5,                                                                 // 인자 수
        1,    'I',  1,    2,    0,    0,    0,    'a',  'b',               // Invariant
        1,    'L',  2,    8,    7,    6,    5,    4,    3,    2,    1,     // Localized id high
        0x18, 0x17, 0x16, 0x15, 0x14, 0x13, 0x12, 0x11,                    // id low
        3,    0,    0,    0,    0,    0,    0,    0,                       // revision
        1,    0,    0,    0,    'c',                                       // 원문
        1,    'S',  6,    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,  // i64
        1,    'U',  7,    2,    0,    0,    0,    0,    0,    0,    0,     // u64
        1,    'R',  8,    0,    0,    0,    0,    0,    0,    0xE0, 0x3F}; // double
    CHECK(SameBytes(bytes.View(), golden));

    // writer 출력이 아닌 golden을 읽는다.
    auto read = ReadTextHistory(golden);
    REQUIRE(read);
    CHECK(read.Value().IsIdentical(all));
}

// 날짜·시각 인자(표지 9 UTC·10 벽시계)는 DateTime tick(i64)이다.
TEST(TextHistory_TimeArgumentsMatchGolden) {
    SystemAllocator allocator;
    auto time = DateTime::TryFromTicks(0x0102030405060708);
    REQUIRE(time);
    const Text all = Text::Format(Text::FromValue("{U}{W}"),
                                  {{"U", time.Value()}, {"W", TextWallClock{time.Value()}}});
    Array<uint8> bytes(allocator);
    REQUIRE(WriteTextHistory(all, bytes));
    const uint8 golden[] = {4, 1,   6,   0, 0, 0, '{', 'U', '}', '{', 'W', '}',
                            2, 1,   'U', 9, 8, 7, 6,   5,   4,   3,   2,   1, //
                            1, 'W', 10,  8, 7, 6, 5,   4,   3,   2,   1};
    CHECK(SameBytes(bytes.View(), golden));
    CheckRoundTrip(allocator, all);

    // 끝값도 왕복하고, UTC와 벽시계는 같은 tick이어도 다른 이력이다.
    const Text one = Text::FromValue("{T}");
    const Text first = Text::Format(one, {{"T", DateTime::MinValue()}});
    const Text last = Text::Format(one, {{"T", DateTime::MaxValue()}});
    CheckRoundTrip(allocator, first);
    CheckRoundTrip(allocator, last);
    CHECK(!first.IsIdentical(last));
    CHECK(!first.IsIdentical(Text::Format(one, {{"T", TextWallClock{DateTime::MinValue()}}})));
    CHECK(!first.IsIdentical(Text::Format(one, {{"T", int64{0}}})));

    // 범위 밖 tick은 손상이다(음수, 마지막 tick 다음).
    uint8 outside[] = {4, 1, 0, 0, 0, 0, 1, 1, 'T', 9, 0, 0, 0, 0, 0, 0, 0, 0};
    CHECK(CheckError(outside) == ErrorCode::None && ReadError(outside) == ErrorCode::None);
    outside[17] = 0x80;
    CHECK(Rejects(outside, ErrorCode::CorruptData));
    outside[9] = 10;
    CHECK(Rejects(outside, ErrorCode::CorruptData));
    const uint64 past = static_cast<uint64>(DateTime::MaxValue().Ticks()) + 1;
    for (usize index = 0; index < sizeof(past); ++index) {
        outside[10 + index] = static_cast<uint8>(past >> (index * 8));
    }

    CHECK(Rejects(outside, ErrorCode::CorruptData));
    // 잘린 tick, 뿌리·pattern 자리의 시각.
    CHECK(Rejects(Span<const uint8>(outside, 17), ErrorCode::CorruptData));
    const uint8 utcRoot[] = {9, 0, 0, 0, 0, 0, 0, 0, 0};
    const uint8 wallRoot[] = {10, 0, 0, 0, 0, 0, 0, 0, 0};
    const uint8 timePattern[] = {4, 9, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    CHECK(Rejects(utcRoot, ErrorCode::CorruptData));
    CHECK(Rejects(wallRoot, ErrorCode::CorruptData));
    CHECK(Rejects(timePattern, ErrorCode::CorruptData));
}

// 기간 인자(표지 11)는 TimeSpan tick(i64)이고 모든 값이 맞다.
TEST(TextHistory_DurationArgumentsMatchGolden) {
    SystemAllocator allocator;
    const Text one = Text::FromValue("{T}");
    const Text some = Text::Format(one, {{"T", TimeSpan::FromTicks(0x0102030405060708)}});
    Array<uint8> bytes(allocator);
    REQUIRE(WriteTextHistory(some, bytes));
    const uint8 golden[] = {4, 1, 3, 0, 0, 0, '{', 'T', '}', 1, 1, 'T', 11, 8, 7, 6, 5, 4, 3, 2, 1};
    CHECK(SameBytes(bytes.View(), golden));
    CheckRoundTrip(allocator, some);
    const Text first =
        Text::Format(one, {{"T", TimeSpan::FromTicks(NumericLimits<int64>::Lowest())}});
    const Text last = Text::Format(one, {{"T", TimeSpan::FromTicks(NumericLimits<int64>::Max())}});
    CheckRoundTrip(allocator, first);
    CheckRoundTrip(allocator, last);
    CHECK(!first.IsIdentical(last));
    CHECK(!Text::Format(one, {{"T", TimeSpan()}})
               .IsIdentical(Text::Format(one, {{"T", DateTime::MinValue()}})));

    // 잘린 tick, 뿌리·pattern 자리의 기간.
    for (usize size = 12; size < sizeof(golden); ++size) {
        CHECK(Rejects(Span<const uint8>(golden, size), ErrorCode::CorruptData));
    }

    const uint8 root[] = {11, 0, 0, 0, 0, 0, 0, 0, 0};
    const uint8 pattern[] = {4, 11, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    CHECK(Rejects(root, ErrorCode::CorruptData));
    CHECK(Rejects(pattern, ErrorCode::CorruptData));
}

// 금액 인자는 표지 12(코드 3 byte, f64)와 13(코드 3 byte, 단위 자릿수 u8, i64)이다.
TEST(TextHistory_CurrencyArgumentsMatchGolden) {
    SystemAllocator allocator;
    auto real = TextCurrency::TryFromAmount(1.5, "EUR");
    auto units = TextCurrency::TryFromMinorUnits(0x0102030405060708, 2, "USD");
    REQUIRE(real && units);
    const Text one = Text::FromValue("{P}");
    const Text amount = Text::Format(one, {{"P", real.Value()}});
    const Text exact = Text::Format(one, {{"P", units.Value()}});
    uint8 amountGolden[] = {4,  1,   3,   0,   0, 0, '{', 'P', '}', 1, 1,    'P',
                            12, 'E', 'U', 'R', 0, 0, 0,   0,   0,   0, 0xF8, 0x3F};
    uint8 exactGolden[] = {4,   1,   3,   0, 0, 0, '{', 'P', '}', 1, 1, 'P', 13,
                           'U', 'S', 'D', 2, 8, 7, 6,   5,   4,   3, 2, 1};
    Array<uint8> bytes(allocator);
    REQUIRE(WriteTextHistory(amount, bytes));
    CHECK(SameBytes(bytes.View(), amountGolden));
    bytes.Clear();
    REQUIRE(WriteTextHistory(exact, bytes));
    CHECK(SameBytes(bytes.View(), exactGolden));
    CheckRoundTrip(allocator, amount);
    CheckRoundTrip(allocator, exact);

    // 코드·자릿수·종류·값이 다르면 다른 이력이다.
    auto otherCode = TextCurrency::TryFromMinorUnits(0x0102030405060708, 2, "CAD");
    auto otherDigits = TextCurrency::TryFromMinorUnits(0x0102030405060708, 3, "USD");
    auto otherUnits = TextCurrency::TryFromMinorUnits(1, 2, "USD");
    auto otherKind = TextCurrency::TryFromAmount(1.0, "USD");
    REQUIRE(otherCode && otherDigits && otherUnits && otherKind);
    CHECK(exact.IsIdentical(Text::Format(one, {{"P", units.Value()}})));
    CHECK(!exact.IsIdentical(Text::Format(one, {{"P", otherCode.Value()}})));
    CHECK(!exact.IsIdentical(Text::Format(one, {{"P", otherDigits.Value()}})));
    CHECK(!exact.IsIdentical(Text::Format(one, {{"P", otherUnits.Value()}})));
    CHECK(!exact.IsIdentical(Text::Format(one, {{"P", otherKind.Value()}})));
    CHECK(!amount.IsIdentical(Text::Format(one, {{"P", 1.5}})));

    // 실수 비트(NaN·음의 0)도 왕복한다.
    auto nan = TextCurrency::TryFromAmount(platform::BitCast<double>(uint64{0x7FF8000000000001ull}),
                                           "USD");
    auto negativeZero = TextCurrency::TryFromAmount(-0.0, "USD");
    REQUIRE(nan && negativeZero);
    CheckRoundTrip(allocator, Text::Format(one, {{"P", nan.Value()}}));
    CheckRoundTrip(allocator, Text::Format(one, {{"P", negativeZero.Value()}}));

    // 잘린 byte, 뿌리·pattern 자리, 깨진 코드와 자릿수.
    for (usize size = 12; size < sizeof(amountGolden); ++size) {
        CHECK(Rejects(Span<const uint8>(amountGolden, size), ErrorCode::CorruptData));
    }

    for (usize size = 12; size < sizeof(exactGolden); ++size) {
        CHECK(Rejects(Span<const uint8>(exactGolden, size), ErrorCode::CorruptData));
    }

    const uint8 amountRoot[] = {12, 'E', 'U', 'R', 0, 0, 0, 0, 0, 0, 0, 0};
    const uint8 unitsRoot[] = {13, 'E', 'U', 'R', 2, 0, 0, 0, 0, 0, 0, 0, 0};
    const uint8 unitsPattern[] = {4, 13, 'E', 'U', 'R', 2, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    CHECK(Rejects(amountRoot, ErrorCode::CorruptData));
    CHECK(Rejects(unitsRoot, ErrorCode::CorruptData));
    CHECK(Rejects(unitsPattern, ErrorCode::CorruptData));
    amountGolden[14] = 'u';
    CHECK(Rejects(amountGolden, ErrorCode::CorruptData));
    exactGolden[16] = MaxTextNumberFractionDigits;
    CHECK(CheckError(exactGolden) == ErrorCode::None);
    exactGolden[16] = MaxTextNumberFractionDigits + 1;
    CHECK(Rejects(exactGolden, ErrorCode::CorruptData));
}

// 대소문자를 바꾼 문구(표지 14 대문자·15 소문자)의 내용은 원본 노드 하나다.
TEST(TextHistory_CaseMappedTextsMatchGolden) {
    SystemAllocator allocator;
    const Text upper = Text::FromValue("ab").ToUpper();
    const Text both = upper.ToLower();
    const Text inside = Text::Format(Text::FromValue("{A}"), {{"A", upper}});
    const uint8 upperGolden[] = {14, 1, 2, 0, 0, 0, 'a', 'b'};
    const uint8 bothGolden[] = {15, 14, 1, 2, 0, 0, 0, 'a', 'b'};
    const uint8 insideGolden[] = {4, 1,   3,  0, 0, 0, '{', 'A', '}', 1,
                                  1, 'A', 14, 1, 2, 0, 0,   0,   'a', 'b'};
    Array<uint8> bytes(allocator);
    REQUIRE(WriteTextHistory(upper, bytes));
    CHECK(SameBytes(bytes.View(), upperGolden));
    bytes.Clear();
    REQUIRE(WriteTextHistory(both, bytes));
    CHECK(SameBytes(bytes.View(), bothGolden));
    bytes.Clear();
    REQUIRE(WriteTextHistory(inside, bytes));
    CHECK(SameBytes(bytes.View(), insideGolden));

    // 원본 자리에 올 수 있는 다섯 종류와 중첩이 왕복한다.
    const Text line = Localized(LineId, 4, "a line");
    const Text code = Loc("HistTest.Case", "a code text");
    CheckRoundTrip(allocator, upper);
    CheckRoundTrip(allocator, both);
    CheckRoundTrip(allocator, inside);
    CheckRoundTrip(allocator, line.ToLower());
    CheckRoundTrip(allocator, code.ToUpper());
    CheckRoundTrip(allocator, inside.ToUpper());
    CheckRoundTrip(allocator, Text::Integer(5).ToUpper());

    // 뿌리에서 잘린 byte, pattern 자리, 원본 자리의 숫자·시각 인자, 없는 원본.
    for (usize size = 1; size < sizeof(bothGolden); ++size) {
        CHECK(Rejects(Span<const uint8>(bothGolden, size), ErrorCode::CorruptData));
    }

    const uint8 casePattern[] = {4, 14, 1, 1, 0, 0, 0, 'a', 0};
    CHECK(Rejects(casePattern, ErrorCode::CorruptData));
    constexpr uint8 FirstArgumentTag = 6;
    constexpr uint8 LastArgumentTag = 13;
    for (uint8 tag = FirstArgumentTag; tag <= LastArgumentTag; ++tag) {
        const uint8 argument[] = {14, tag, 0, 0, 0, 0, 0, 0, 0, 0};
        CHECK(Rejects(argument, ErrorCode::CorruptData));
    }

    // 원문이 빈 Invariant는 바꾼 문구가 되지 않으므로 그런 byte도 없다.
    const uint8 emptySource[] = {14, 1, 0, 0, 0, 0};
    CHECK(Rejects(emptySource, ErrorCode::CorruptData));

    // 메타데이터 문구는 이력에 싣지 않는다.
    auto metadata = Text::Metadata(LineId, "Health");
    REQUIRE(metadata);
    bytes.Clear();
    CHECK(WriteTextHistory(metadata.Value().ToUpper(), bytes).Error() == ErrorCode::Unsupported);
    CHECK(bytes.IsEmpty());

    // 깊이는 한 단계씩 센다.
    CheckRoundTrip(allocator, Nested(MaxTextHistoryDepth - 1).ToUpper());
    CHECK(WriteTextHistory(Nested(MaxTextHistoryDepth).ToUpper(), bytes).Error() ==
          ErrorCode::CapacityExceeded);
}

TEST(TextHistory_RoundTripsEveryShape) {
    SystemAllocator allocator;
    CheckRoundTrip(allocator, Text::Integer(0));
    CheckRoundTrip(allocator, Text::Integer(NumericLimits<int64>::Lowest()));
    CheckRoundTrip(allocator, Text::Integer(NumericLimits<int64>::Max()));

    // 인자 없는 Format, 빈 원문 인자, 내부 NUL.
    CheckRoundTrip(allocator, Text::Format(Text::FromValue("plain"), Span<const TextArgument>()));
    const Text blank = Text::FromValue("");
    const Text withNul = Text::FromValue(StringView("a\0b", 3));
    const Text pattern = Text::FromValue("{A}{B}");
    const Text inner = Text::Format(pattern, {{"A", blank}, {"B", withNul}});
    CheckRoundTrip(allocator, inner);

    // 숫자 끝값과 실수 비트(NaN·음의 0).
    CheckRoundTrip(allocator, Text::Format(pattern, {{"A", NumericLimits<int64>::Lowest()},
                                                     {"B", NumericLimits<uint64>::Max()}}));
    const double nan = platform::BitCast<double>(uint64{0x7FF8000000000001ull});
    CheckRoundTrip(allocator, Text::Format(pattern, {{"A", nan}, {"B", -0.0}}));

    // 중첩과 공유: Format 안의 Format·Integer, 에셋 문구 pattern.
    const Text number = Text::Integer(5);
    const Text line = Localized(LineId, 4, "{A} and {B}");
    CheckRoundTrip(allocator, Text::Format(line, {{"A", inner}, {"B", number}}));
    CheckRoundTrip(allocator, Text::Format(line, {{"A", inner}, {"B", inner}}));
}

// 읽은 문구는 푼 글자가 아니라 이력이다: 읽은 쪽의 언어로 다시 풀리고 복수형도 그 숫자로 고른다.
TEST(TextHistory_ReadTextResolvesInTheReadersLanguage) {
    SystemAllocator allocator;
    const Text pattern = Loc("HistTest.Joined", "{Player} joined with {Count, plural, "
                                                "one {# item} other {# items}}");
    const Text player = Text::FromValue("Bob");
    const Text sent = Text::Format(pattern, {{"Player", player}, {"Count", 1}});
    Array<uint8> bytes(allocator);
    REQUIRE(WriteTextHistory(sent, bytes));
    auto received = ReadTextHistory(bytes.View());
    REQUIRE(received);
    CHECK(Shown(received.Value(), TextContextSnapshot::Source()).View() ==
          StringView("Bob joined with 1 item"));

    const CatalogEntry entry{CodeKeyTextId("HistTest.Joined"), CodeTextSourceRevision(JoinedSource),
                             "{Player}: {Count, plural, other {#x}}"};
    auto catalog = CatalogSnapshot::Create("ko", 1, Span<const CatalogEntry>(&entry, 1));
    REQUIRE(catalog);
    CHECK(Shown(received.Value(), test::localization::ContextOf(catalog.Value())).View() ==
          StringView("Bob: 1x"));
}

// 코드 문구 pattern은 키로 지금 원문을 찾는다. 저장한 뒤 인자가 바뀌어 어긋나도 Fatal이 아니라 빠진
// 자리가 {Name}으로 보이고 센다.
TEST(TextHistory_CodePatternUsesTheCurrentSource) {
    SystemAllocator allocator;
    const RegistryScope registry;
    auto pattern = Text::ScriptCode("HistTest.Moved", "Hi {Name}");
    REQUIRE(pattern);
    const Text name = Text::FromValue("Bob");
    const Text saved = Text::Format(pattern.Value(), {{"Name", name}});
    Array<uint8> bytes(allocator);
    REQUIRE(WriteTextHistory(saved, bytes));

    const CodeTextSource renamed[] = {{"HistTest.Moved", "Hey {Name}"}};
    REQUIRE(SetCodeTextRegistry(renamed));
    auto current = ReadTextHistory(bytes.View());
    REQUIRE(current);
    CHECK(Shown(current.Value(), TextContextSnapshot::Source()).View() == StringView("Hey Bob"));

    const CodeTextSource changed[] = {{"HistTest.Moved", "Hey {Player}"}};
    REQUIRE(SetCodeTextRegistry(changed));
    auto drifted = ReadTextHistory(bytes.View());
    REQUIRE(drifted);
    auto resolved = ResolveText(drifted.Value(), TextContextSnapshot::Source());
    REQUIRE(resolved);
    CHECK(resolved.Value().value.View() == StringView("Hey {Player}"));
    CHECK(resolved.Value().diagnostics.missingArguments == 1u);

    // Text 인자를 준 자리가 숫자 자리로 바뀌어도, 원문이 서식 문법을 어겨도 풀린다.
    const CodeTextSource plural[] = {{"HistTest.Moved", "{Name, plural, one {one} other {many}}"}};
    REQUIRE(SetCodeTextRegistry(plural));
    auto counted = ReadTextHistory(bytes.View());
    REQUIRE(counted);
    CHECK(Shown(counted.Value(), TextContextSnapshot::Source()).View() == StringView("many"));

    // 문법이 틀린 원문은 글자 그대로 보인다.
    const CodeTextSource broken[] = {{"HistTest.Moved", "Hey {Name"}};
    REQUIRE(SetCodeTextRegistry(broken));
    auto raw = ReadTextHistory(bytes.View());
    REQUIRE(raw);
    CHECK(Shown(raw.Value(), TextContextSnapshot::Source()).View() == StringView("Hey {Name"));
}

// 잎 문구는 이 형식이 아니고, 메타데이터 문구는 이력 안에서도 저장하지 않는다. 실패하면 out은
// 그대로다.
TEST(TextHistory_RejectsLeavesAndMetadata) {
    SystemAllocator allocator;
    Array<uint8> bytes(allocator);
    REQUIRE(bytes.TryPushBack(uint8{9}));
    const auto refused = [&](const Text& text) noexcept {
        const bool same = WriteTextHistory(text, bytes).Error() == ErrorCode::Unsupported;
        return same && bytes.Size() == 1 && bytes[0] == 9;
    };
    const Text plain = Text::FromValue("x");
    const Text line = Localized(LineId, 1, "x");
    const Text code = Loc("HistTest.Leaf", "Leaf");
    CHECK(!IsComposedText(Text()) && !IsComposedText(plain) && !IsComposedText(line) &&
          !IsComposedText(code));
    CHECK(refused(Text()) && refused(plain) && refused(line) && refused(code));

    auto metadata = Text::Metadata(LineId, "Health");
    REQUIRE(metadata);
    CHECK(!IsComposedText(metadata.Value()) && refused(metadata.Value()));
    const Text pattern = Text::FromValue("{A}");
    CHECK(refused(Text::Format(pattern, {{"A", metadata.Value()}})));

    // 성공은 이미 있던 byte 뒤에 붙인다.
    REQUIRE(WriteTextHistory(Text::Integer(1), bytes));
    CHECK(bytes.Size() == 10 && bytes[0] == 9 && bytes[1] == 5);
}

// 규칙마다 하나씩 어긴 byte다.
TEST(TextHistory_RejectsMalformedBytes) {
    CHECK(Rejects(Span<const uint8>(), ErrorCode::CorruptData));
    // 뿌리 자리의 잎·숫자 인자, 없는 표지, 남는 byte.
    const uint8 leafRoot[] = {1, 0, 0, 0, 0};
    const uint8 numberRoot[] = {6, 0, 0, 0, 0, 0, 0, 0, 0};
    const uint8 unknownTag[] = {16, 0, 0, 0, 0, 0, 0, 0, 0};
    const uint8 unknownArgument[] = {4, 1, 0, 0, 0, 0, 1, 1, 'T', 16, 0, 0, 0, 0, 0, 0, 0, 0};
    const uint8 zeroTag[] = {0};
    const uint8 trailing[] = {5, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    CHECK(Rejects(leafRoot, ErrorCode::CorruptData));
    CHECK(Rejects(numberRoot, ErrorCode::CorruptData));
    CHECK(Rejects(unknownTag, ErrorCode::CorruptData));
    CHECK(Rejects(unknownArgument, ErrorCode::CorruptData));
    CHECK(Rejects(zeroTag, ErrorCode::CorruptData));
    CHECK(Rejects(trailing, ErrorCode::CorruptData));

    // pattern 자리의 Format·Integer·숫자.
    const uint8 formatPattern[] = {4, 4, 1, 0, 0, 0, 0, 0, 0};
    const uint8 integerPattern[] = {4, 5, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    const uint8 numberPattern[] = {4, 7, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    CHECK(Rejects(formatPattern, ErrorCode::CorruptData));
    CHECK(Rejects(integerPattern, ErrorCode::CorruptData));
    CHECK(Rejects(numberPattern, ErrorCode::CorruptData));

    // 온전한 가장 작은 Format과, 원문 UTF-8·길이, 인자 수, 이름 규칙·중복을 어긴 것.
    const uint8 smallest[] = {4, 1, 0, 0, 0, 0, 0};
    CHECK(CheckError(smallest) == ErrorCode::None && ReadError(smallest) == ErrorCode::None);
    const uint8 badUtf8[] = {4, 1, 2, 0, 0, 0, 0xC3, 0x28, 0};
    const uint8 longSource[] = {4, 1, 0xFF, 0xFF, 0xFF, 0xFF, 0};
    const uint8 tooMany[] = {4, 1, 0, 0, 0, 0, MaxTextArguments + 1};
    const uint8 emptyName[] = {4, 1, 0, 0, 0, 0, 1, 0, 1, 0, 0, 0, 0};
    const uint8 lowerName[] = {4, 1, 0, 0, 0, 0, 1, 1, 'a', 1, 0, 0, 0, 0};
    const uint8 duplicate[] = {4, 1, 0, 0, 0, 0, 2, 1, 'A', 1, 0, 0, 0, 0, 1, 'A', 1, 0, 0, 0, 0};
    CHECK(Rejects(badUtf8, ErrorCode::CorruptData));
    CHECK(Rejects(longSource, ErrorCode::CorruptData));
    CHECK(Rejects(tooMany, ErrorCode::CorruptData));
    CHECK(Rejects(emptyName, ErrorCode::CorruptData));
    CHECK(Rejects(lowerName, ErrorCode::CorruptData));
    CHECK(Rejects(duplicate, ErrorCode::CorruptData));

    // Localized의 id 0·revision 0, 코드 문구 키 문법.
    uint8 localized[] = {4, 2, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                         0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    CHECK(CheckError(localized) == ErrorCode::None);
    localized[2] = 0;
    CHECK(Rejects(localized, ErrorCode::CorruptData));
    localized[2] = 1;
    localized[18] = 0;
    CHECK(Rejects(localized, ErrorCode::CorruptData));
    const uint8 emptyKey[] = {4, 3, 0, 0, 0, 0, 0, 0};
    const uint8 badKey[] = {4, 3, 3, 'A', ' ', 'B', 0, 0, 0, 0, 0};
    CHECK(Rejects(emptyKey, ErrorCode::CorruptData));
    CHECK(Rejects(badKey, ErrorCode::CorruptData));
}

// 같은 이름은 한 Format 안에서만 겹치면 안 된다: 바깥·안쪽·형제 Format은 같은 이름을 쓴다.
TEST(TextHistory_NestedFormatsMayReuseNames) {
    SystemAllocator allocator;
    const Text pattern = Text::FromValue("{A}{B}");
    const Text left = Text::Format(pattern, {{"A", 1}, {"B", 2}});
    const Text right = Text::Format(pattern, {{"A", left}, {"B", 3}});
    CheckRoundTrip(allocator, Text::Format(pattern, {{"A", right}, {"B", left}}));
}

// 어디서 잘려도, 어느 byte가 바뀌어도 검사와 읽기의 판정이 같고 죽지 않는다.
TEST(TextHistory_DamagedBytesGetTheSameVerdictTwice) {
    // 키 byte가 바뀐 이력은 없는 키를 알린다. 그 기록을 다른 시험에 남기지 않는다.
    const RegistryScope registry;
    SystemAllocator allocator;
    const Text pattern = Loc("HistTest.Damage", "{Who} did {What} {Count, number}");
    const Text who = Text::FromValue("Bob");
    const Text what = Text::Format(Localized(LineId, 2, "{N}!"), {{"N", 2.5}});
    const Text text = Text::Format(pattern, {{"Who", who}, {"What", what}, {"Count", 3}});
    Array<uint8> bytes(allocator);
    REQUIRE(WriteTextHistory(text, bytes));
    for (usize size = 0; size < bytes.Size(); ++size) {
        CHECK(Rejects(bytes.View().Slice(0, size), ErrorCode::CorruptData));
    }

    const uint8 flips[] = {0x01, 0x04, 0x80, 0xFF};
    for (usize index = 0; index < bytes.Size(); ++index) {
        for (const uint8 flip : flips) {
            bytes[index] ^= flip;
            const ErrorCode checked = CheckError(bytes.View());
            auto read = ReadTextHistory(bytes.View());
            CHECK((read ? ErrorCode::None : read.Error()) == checked);
            if (read) {
                CHECK(ResolveText(read.Value(), TextContextSnapshot::Source()));
            }

            bytes[index] ^= flip;
        }
    }
}

TEST(TextHistory_DepthNodeAndByteLimits) {
    SystemAllocator allocator;
    Array<uint8> bytes(allocator);

    // 깊이: 한도까지 왕복하고 풀리며, 하나 더 깊으면 쓰지 않는다.
    const Text deepest = Nested(MaxTextHistoryDepth);
    CheckRoundTrip(allocator, deepest);
    CHECK(Shown(deepest, TextContextSnapshot::Source()).View() == StringView("7"));
    CHECK(WriteTextHistory(Nested(MaxTextHistoryDepth + 1), bytes).Error() ==
          ErrorCode::CapacityExceeded);
    CHECK(bytes.IsEmpty());
    // 한도 깊이의 이력을 Format 하나로 더 감싼 byte는 읽지 않는다.
    Array<uint8> inside(allocator);
    REQUIRE(WriteTextHistory(deepest, inside));
    const uint8 wrap[] = {4, 1, 3, 0, 0, 0, '{', 'A', '}', 1, 1, 'A'};
    REQUIRE(bytes.TryAppend(Span<const uint8>(wrap)));
    REQUIRE(bytes.TryAppend(inside.View()));
    CHECK(Rejects(bytes.View(), ErrorCode::CapacityExceeded));

    // 노드: 묶음 15개(각 66) + 정수 32개 + 바깥 2 = 1024개, 정수 하나 더면 넘는다.
    constexpr usize Groups = 15;
    constexpr usize Integers = MaxTextHistoryNodes - 2 - Groups * (MaxTextArguments + 2);
    const Text group = WideIntegers(allocator, MaxTextArguments);
    Array<Text> values(allocator);
    for (usize index = 0; index < Groups; ++index) {
        REQUIRE(values.TryPushBack(group.Clone()));
    }

    for (usize index = 0; index < Integers; ++index) {
        REQUIRE(values.TryPushBack(Text::Integer(1)));
    }

    CheckRoundTrip(allocator, Wide(allocator, values.View()));
    REQUIRE(values.TryPushBack(Text::Integer(1)));
    bytes.Clear();
    CHECK(WriteTextHistory(Wide(allocator, values.View()), bytes).Error() ==
          ErrorCode::CapacityExceeded);
    CHECK(bytes.IsEmpty());

    // 같은 노드를 두 번씩 쓰는 이력은 펴면 두 배씩 커진다. 한도에서 곧 멈춘다.
    const Text pair = Text::FromValue("{A}{B}");
    Text doubled = Text::Integer(1);
    for (uint32 level = 0; level < 40; ++level) {
        doubled = Text::Format(pair, {{"A", doubled}, {"B", doubled}});
    }

    CHECK(WriteTextHistory(doubled, bytes).Error() == ErrorCode::CapacityExceeded);
    CHECK(bytes.IsEmpty());

    // byte: 표지·길이·이름 17 byte를 뺀 원문까지 받는다.
    constexpr usize Overhead = 17;
    Array<char> big(allocator);
    REQUIRE(big.TryResize(MaxTextHistoryBytes - Overhead + 1));
    platform::MemorySet(big.Data(), 'a', big.Size());
    const Text pattern = Text::FromValue("{A}");
    const Text fits = Text::FromValue(StringView(big.Data(), big.Size() - 1));
    REQUIRE(WriteTextHistory(Text::Format(pattern, {{"A", fits}}), bytes));
    CHECK(bytes.Size() == MaxTextHistoryBytes);
    CHECK(CheckError(bytes.View()) == ErrorCode::None);
    REQUIRE(bytes.TryPushBack(uint8{0}));
    CHECK(Rejects(bytes.View(), ErrorCode::CapacityExceeded));
    bytes.Clear();
    const Text over = Text::FromValue(StringView(big.Data(), big.Size()));
    CHECK(WriteTextHistory(Text::Format(pattern, {{"A", over}}), bytes).Error() ==
          ErrorCode::CapacityExceeded);
    CHECK(bytes.IsEmpty());
}

// 할당 시도마다 한 번씩 실패시킨다: 쓰기는 out을 되돌리고, 읽기는 만든 노드를 모두 반환한다.
TEST(TextHistory_AllocationFailuresLeaveNothing) {
    SystemAllocator allocator;
    const Text pattern = Text::FromValue("{A} {B} {C}");
    const Text inner = Text::Format(Localized(LineId, 1, "{N}"), {{"N", 4}});
    const Text plain = Text::FromValue("a value that is longer than any inline string storage");
    const Text text = Text::Format(pattern, {{"A", inner}, {"B", plain.ToUpper()}, {"C", 2.5}});
    Array<uint8> bytes(allocator);
    REQUIRE(WriteTextHistory(text, bytes));

    test::NFailAllocator failing(allocator);
    bool written = false;
    uint64 writeFailures = 0;
    for (uint64 attempt = 1; attempt <= 64 && !written; ++attempt) {
        Array<uint8> out(failing);
        failing.FailOnAttempt(attempt);
        const auto result = WriteTextHistory(text, out);
        failing.DisableFailure();
        written = result.IsOk();
        if (!written) {
            ++writeFailures;
            CHECK(result.Error() == ErrorCode::OutOfMemory);
            CHECK(out.IsEmpty());
        }
    }

    CHECK(written && writeFailures > 0);

    SystemAllocator textBacking;
    test::NFailAllocator textFailing(textBacking);
    bool read = false;
    uint64 readFailures = 0;
    for (uint64 attempt = 1; attempt <= 256 && !read; ++attempt) {
        ScopedTextAllocatorOverride scope(textFailing);
        textFailing.FailOnAttempt(attempt);
        auto result = ReadTextHistory(bytes.View());
        textFailing.DisableFailure();
        read = result.IsOk();
        if (read) {
            CHECK(result.Value().IsIdentical(text));
        } else {
            ++readFailures;
            CHECK(result.Error() == ErrorCode::OutOfMemory);
            CHECK(textBacking.Stats().liveAllocations == 0);
        }
    }

    CHECK(read && readFailures > 0);
    CHECK(textBacking.Stats().liveAllocations == 0);
}

} // namespace text_history_tests_file
