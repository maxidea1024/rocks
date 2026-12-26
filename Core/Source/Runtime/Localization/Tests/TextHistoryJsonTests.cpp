#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Time/DateTime.h>
#include <Core/Time/TimeSpan.h>
#include <Localization/CodeTextRegistry.h>
#include <Localization/Loc.h>
#include <Localization/TextAllocatorOverride.h>
#include <Localization/TextHistory.h>
#include <Localization/TextJson.h>
#include <Localization/TextWallClock.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include "TextContextTestSupport.h"

// 문구의 JSON 표기(Localization/TextJson.h — Docs/Design/Localization 4.9절 "LZ17 구현 규칙")
// 시험이다. 리플렉션 필드의 왕복과 진단은 ReflectionText TextFieldTextTests가 본다.
using namespace rocks;

namespace text_history_json_tests_file {

namespace {

constexpr TextId CaptionId{0x5446, 7};

Text Localized(TextId id, uint64 revision, StringView source) noexcept {
    auto made = Text::Localized(id, revision, source);
    if (!made) {
        platform::Fatal("test text creation failed");
    }

    return Move(made.Value());
}

TextCurrency Units(int64 units, uint8 digits, StringView code) noexcept {
    auto made = TextCurrency::TryFromMinorUnits(units, digits, code);
    if (!made) {
        platform::Fatal("test currency creation failed");
    }

    return made.Value();
}

TextCurrency Amount(double amount, StringView code) noexcept {
    auto made = TextCurrency::TryFromAmount(amount, code);
    if (!made) {
        platform::Fatal("test currency creation failed");
    }

    return made.Value();
}

// value 하나를 인자 A로 가진 조합 문구다.
Text One(const TextArgumentValue& value) noexcept {
    return Text::Format(Text::FromValue("{A}"), {{"A", value}});
}

// text의 한 줄 JSON이다.
Result<void> WriteLine(const Text& text, StringBuilderBase& out) noexcept {
    JsonWriterOptions options;
    options.compact = true;
    options.maxDepth = 256;
    JsonWriter writer(out, options);
    return WriteTextJson(text, writer);
}

ErrorCode WriteError(const Text& text) noexcept {
    SystemAllocator allocator;
    StringBuilder<256> out(allocator);
    const Result<void> written = WriteLine(text, out);
    return written ? ErrorCode::None : written.Error();
}

Result<Text> ReadLine(StringView json, TextJsonReport& report) noexcept {
    SystemAllocator allocator;
    JsonDocument document(allocator);
    JsonReadOptions options;
    options.maxDepth = 256;
    if (!document.Parse(json, options).Succeeded()) {
        platform::Fatal("test JSON is not valid");
    }

    return ReadTextJson(document.Root(), report);
}

bool SameHistory(const Text& left, const Text& right) noexcept {
    SystemAllocator allocator;
    Array<uint8> first(allocator);
    Array<uint8> second(allocator);
    return WriteTextHistory(left, first) && WriteTextHistory(right, second) &&
           first.Size() == second.Size() &&
           platform::MemoryEquals(first.Data(), second.Data(), first.Size());
}

// 조합 문구 text의 JSON이 expected이고, 읽으면 이력 byte까지 같다.
bool Matches(const Text& text, StringView expected) noexcept {
    SystemAllocator allocator;
    StringBuilder<512> out(allocator);
    if (!WriteLine(text, out) || out.View() != expected) {
        return false;
    }

    TextJsonReport report;
    auto read = ReadLine(out.View(), report);
    return read && report.problem.IsEmpty() && report.inputBytes > 0 &&
           read.Value().IsIdentical(text) && SameHistory(read.Value(), text);
}

// 인자 A의 값 JSON이 expected인지다.
bool ArgumentMatches(const TextArgumentValue& value, StringView expected) noexcept {
    SystemAllocator allocator;
    StringBuilder<512> json(allocator);
    return json.TryAppendFormat("{{\"format\":\"{{A}}\",\"args\":{{\"A\":{}}}}}", expected) &&
           Matches(One(value), json.View());
}

// 인자 A의 값이 json인 문구를 읽는다.
Result<Text> ReadArgument(StringView json, TextJsonReport& report) noexcept {
    SystemAllocator allocator;
    StringBuilder<512> whole(allocator);
    if (!whole.TryAppendFormat("{{\"format\":\"{{A}}\",\"args\":{{\"A\":{}}}}}", json)) {
        platform::Fatal("test JSON does not fit");
    }

    return ReadLine(whole.View(), report);
}

// json을 읽으면 InvalidArgument이고 까닭에 part가 들며 위치가 column이다(한 줄이라 행은 1).
bool Rejects(StringView json, StringView part, uint32 column) noexcept {
    TextJsonReport report;
    const auto read = ReadLine(json, report);
    return !read && read.Error() == ErrorCode::InvalidArgument && report.inputBytes == 0 &&
           report.problem.Contains(part, StringComparison::CaseSensitive) &&
           report.position.line == 1 && report.position.column == column;
}

// 인자 A 자리의 json을 거부하는지다(위치는 인자 값부터 센다 — 0이 그 첫 글자).
bool RejectsArgument(StringView json, StringView part, uint32 offset) noexcept {
    // `{"format":"{A}","args":{"A":`의 길이 다음 칸이다.
    constexpr uint32 argumentColumn = 29;
    TextJsonReport report;
    const auto read = ReadArgument(json, report);
    return !read && read.Error() == ErrorCode::InvalidArgument &&
           report.problem.Contains(part, StringComparison::CaseSensitive) &&
           report.position.column == argumentColumn + offset;
}

String Shown(const Text& text, const TextContextSnapshot& context) noexcept {
    auto resolved = ResolveText(text, context);
    if (!resolved) {
        platform::Fatal("test text could not be resolved");
    }

    return Move(resolved.Value().value);
}

// 깊이가 depth인 이력이다(가장 안은 정수, 바깥마다 "{A}" pattern 하나).
Text Nested(uint32 depth) noexcept {
    Text value = Text::Integer(7);
    for (uint32 level = 1; level < depth; ++level) {
        value = One(value);
    }

    return value;
}

struct RegistryScope {
    ~RegistryScope() noexcept {
        ClearCodeTextRegistry();
    }
};

} // namespace

// 잎과 빈 문구다. 코드 문구의 키와 원문, id 표기가 그대로다.
TEST(TextHistoryJson_LeavesMatchGolden) {
    const auto same = [](const Text& text, StringView expected) noexcept {
        SystemAllocator allocator;
        StringBuilder<256> out(allocator);
        TextJsonReport report;
        if (!WriteLine(text, out) || out.View() != expected) {
            return false;
        }

        auto read = ReadLine(expected, report);
        return read && report.problem.IsEmpty() && read.Value().IsIdentical(text);
    };
    CHECK(same(Text::FromValue("plain \"quoted\""), "\"plain \\\"quoted\\\"\""));
    CHECK(same(Localized(CaptionId, 4, "Caption"),
               "{\"id\":\"00000000-0000-5446-0000-000000000007\",\"revision\":4,"
               "\"source\":\"Caption\"}"));
    CHECK(same(Loc("TextJsonTest.Title", "Title"),
               "{\"key\":\"TextJsonTest.Title\",\"source\":\"Title\"}"));

    SystemAllocator allocator;
    StringBuilder<64> out(allocator);
    REQUIRE(WriteLine(Text(), out));
    CHECK(out.View() == StringView("null"));
    TextJsonReport report;
    auto empty = ReadLine("null", report);
    REQUIRE(empty);
    CHECK(!empty.Value().IsValid() && report.inputBytes == 0);
    auto blank = ReadLine("\"\"", report);
    REQUIRE(blank);
    CHECK(!blank.Value().IsValid());
}

// 조합 문구의 꼴은 파일에 남는 계약이다.
TEST(TextHistoryJson_ComposedTextsMatchGolden) {
    CHECK(Matches(Text::Integer(-12), "{\"integer\":-12}"));
    CHECK(
        Matches(Text::Integer(NumericLimits<int64>::Min()), "{\"integer\":-9223372036854775808}"));

    const Text joined = Text::Format(Loc("TextJsonTest.Joined", "{Player} joined with {Count}"),
                                     {{"Player", Text::FromValue("Mina")}, {"Count", 3}});
    CHECK(Matches(joined, "{\"format\":{\"key\":\"TextJsonTest.Joined\",\"source\":\"{Player} "
                          "joined with {Count}\"},\"args\":{\"Player\":\"Mina\",\"Count\":{"
                          "\"int64\":3}}}"));

    // 인자 없는 Format, 빈 Invariant 인자, Format 안 Format과 대소문자.
    CHECK(Matches(Text::Format(Text::FromValue("x"), Span<const TextArgument>()),
                  "{\"format\":\"x\",\"args\":{}}"));
    CHECK(Matches(One(One(Localized(CaptionId, 1, "Deep"))),
                  "{\"format\":\"{A}\",\"args\":{\"A\":{\"format\":\"{A}\",\"args\":{\"A\":{"
                  "\"id\":\"00000000-0000-5446-0000-000000000007\",\"revision\":1,"
                  "\"source\":\"Deep\"}}}}}"));
    CHECK(Matches(Text::FromValue("abc").ToUpper(), "{\"upper\":\"abc\"}"));
    CHECK(Matches(Text::FromValue("Abc").ToUpper().ToLower(), "{\"lower\":{\"upper\":\"Abc\"}}"));
    CHECK(Matches(One(Text::Integer(5)), "{\"format\":\"{A}\",\"args\":{\"A\":{\"integer\":5}}}"));
}

// 인자 값의 꼴이다(숫자 종류가 남고, 비유한·부호 있는 0·양 끝 값이 왕복한다).
TEST(TextHistoryJson_ArgumentValuesMatchGolden) {
    CHECK(ArgumentMatches(NumericLimits<int64>::Min(), "{\"int64\":-9223372036854775808}"));
    CHECK(ArgumentMatches(NumericLimits<uint64>::Max(), "{\"uint64\":18446744073709551615}"));
    CHECK(ArgumentMatches(uint64{3}, "{\"uint64\":3}"));
    CHECK(ArgumentMatches(1.5, "{\"double\":1.5}"));
    CHECK(ArgumentMatches(2.0, "{\"double\":2.0}"));
    CHECK(ArgumentMatches(-0.0, "{\"double\":-0.0}"));
    CHECK(ArgumentMatches(0.1, "{\"double\":0.1}"));
    CHECK(ArgumentMatches(platform::PlatformMath::QuietNaN<double>(), "{\"double\":\"nan\"}"));
    CHECK(ArgumentMatches(platform::PlatformMath::Infinity<double>(), "{\"double\":\"inf\"}"));
    CHECK(ArgumentMatches(-platform::PlatformMath::Infinity<double>(), "{\"double\":\"-inf\"}"));

    const auto time = DateTime::TryFromDate(2026, 12, 26, 3, 4, 5, 500);
    REQUIRE(time);
    CHECK(ArgumentMatches(time.Value(), "{\"utcTime\":\"2026-12-26T03:04:05.5Z\"}"));
    CHECK(ArgumentMatches(TextWallClock{time.Value()}, "{\"wallTime\":\"2026-12-26T03:04:05.5\"}"));
    CHECK(ArgumentMatches(DateTime::MinValue(), "{\"utcTime\":\"0001-01-01T00:00:00Z\"}"));
    CHECK(ArgumentMatches(DateTime::MaxValue(), "{\"utcTime\":\"9999-12-31T23:59:59.9999999Z\"}"));
    CHECK(ArgumentMatches(TextWallClock{DateTime::MaxValue()},
                          "{\"wallTime\":\"9999-12-31T23:59:59.9999999\"}"));

    CHECK(ArgumentMatches(TimeSpan::FromTicks(54000000000), "{\"duration\":\"01:30:00\"}"));
    CHECK(ArgumentMatches(TimeSpan::MinValue(), "{\"duration\":\"-10675199.02:48:05.4775808\"}"));
    CHECK(ArgumentMatches(TimeSpan::MaxValue(), "{\"duration\":\"10675199.02:48:05.4775807\"}"));

    CHECK(ArgumentMatches(Amount(1.5, "USD"), "{\"currency\":\"USD\",\"amount\":1.5}"));
    CHECK(ArgumentMatches(Units(-150, 2, "KWD"),
                          "{\"currency\":\"KWD\",\"minorUnits\":-150,\"digits\":2}"));
}

// 사람이 고친 값은 정한 표기가 아니어도 뜻이 하나면 받는다: 정수로 적은 실수, 시간대가 있는 UTC
// 시각, 멤버 순서.
TEST(TextHistoryJson_AcceptsEquivalentHandWrittenValues) {
    TextJsonReport report;
    auto real = ReadArgument("{\"double\":2}", report);
    REQUIRE(real);
    CHECK(real.Value().IsIdentical(One(2.0)));

    const auto time = DateTime::TryFromDate(2026, 12, 26, 0, 30, 0, 0);
    REQUIRE(time);
    auto zoned = ReadArgument("{\"utcTime\":\"2026-12-26T09:30:00+09:00\"}", report);
    REQUIRE(zoned);
    CHECK(zoned.Value().IsIdentical(One(time.Value())));
    auto date = ReadArgument("{\"wallTime\":\"2026-12-26 00:30\"}", report);
    REQUIRE(date);
    CHECK(date.Value().IsIdentical(One(TextWallClock{time.Value()})));

    auto swapped = ReadLine("{\"args\":{\"A\":{\"amount\":2,\"currency\":\"EUR\"}},"
                            "\"format\":\"{A}\"}",
                            report);
    REQUIRE(swapped);
    CHECK(swapped.Value().IsIdentical(One(Amount(2.0, "EUR"))));

    // 설정 파일처럼 Json5로 읽은 문서는 비유한 수를 리터럴로도 적는다.
    SystemAllocator allocator;
    JsonDocument document(allocator);
    JsonReadOptions options;
    options.syntax = JsonSyntax::Json5;
    REQUIRE(document.Parse("{format: '{A}', args: {A: {double: -Infinity}}}", options).Succeeded());
    auto literal = ReadTextJson(document.Root(), report);
    REQUIRE(literal);
    CHECK(literal.Value().IsIdentical(One(-platform::PlatformMath::Infinity<double>())));
}

// 빈 평문은 ""로 쓰고 빈 Text로 읽는다(JSON에는 둘을 가르는 표기가 없다).
TEST(TextHistoryJson_EmptyInvariantReadsAsEmpty) {
    SystemAllocator allocator;
    StringBuilder<256> out(allocator);
    REQUIRE(WriteLine(Text::FromValue(""), out));
    CHECK(out.View() == "\"\"");
    TextJsonReport report;
    auto read = ReadLine(out.View(), report);
    REQUIRE(read);
    CHECK(read.Value().IsEmpty() && !read.Value().IsValid());
}

// 읽은 문구는 읽은 쪽의 언어로 풀리고, 코드 문구 pattern은 지금 원문을 쓴다. 인자가 어긋난
// pattern은 Fatal이 아니라 `{Name}`이다.
TEST(TextHistoryJson_ReadTextResolvesInTheReadersLanguage) {
    RegistryScope cleanup;
    TextJsonReport report;
    const CodeTextSource entries[] = {{"TextJsonTest.Moved", "Now {Name}"}};
    REQUIRE(SetCodeTextRegistry(entries));
    auto moved = ReadLine("{\"format\":{\"key\":\"TextJsonTest.Moved\",\"source\":\"Was "
                          "{Player}\"},\"args\":{\"Name\":\"Mina\"}}",
                          report);
    REQUIRE(moved);
    CHECK(Shown(moved.Value(), TextContextSnapshot::Source()).View() == StringView("Now Mina"));

    auto missing = ReadLine("{\"format\":\"Hey {Name}\",\"args\":{}}", report);
    REQUIRE(missing);
    CHECK(Shown(missing.Value(), TextContextSnapshot::Source()).View() == StringView("Hey {Name}"));
}

// 거부는 틀린 값의 자리와 까닭을 준다.
TEST(TextHistoryJson_RejectionsPointAtTheWrongValue) {
    // 모르는 꼴과 자리.
    CHECK(Rejects("7", "expected a string or a text object", 1));
    CHECK(Rejects("[]", "expected a string or a text object", 1));
    CHECK(Rejects("{}", "unknown text object", 1));
    CHECK(Rejects("{\"Format\":\"x\",\"args\":{}}", "unknown text object", 1));
    CHECK(Rejects("{\"int64\":3}", "cannot be used here", 1));
    CHECK(Rejects("{\"format\":{\"integer\":3},\"args\":{}}", "cannot be used here", 11));
    CHECK(Rejects("{\"upper\":{\"double\":1.5}}", "cannot be used here", 10));
    CHECK(Rejects("{\"upper\":\"\"}", "empty", 10));
    CHECK(RejectsArgument("3", "expected a string or a text object", 0));
    CHECK(RejectsArgument("null", "expected a string or a text object", 0));

    // 멤버.
    CHECK(Rejects("{\"integer\":3,\"x\":1}", "missing or unknown members", 1));
    CHECK(Rejects("{\"format\":\"x\"}", "missing or unknown members", 1));
    CHECK(Rejects("{\"format\":\"x\",\"arguments\":{}}", "\"args\"", 1));
    CHECK(Rejects("{\"format\":\"x\",\"args\":[]}", "\"args\"", 1));
    CHECK(Rejects("{\"format\":\"x\",\"args\":{\"lower\":\"a\"}}", "argument name", 31));
    CHECK(Rejects("{\"key\":\"Text.Key\"}", "\"key\"", 1));
    CHECK(Rejects("{\"key\":\"Bad Key\",\"source\":\"a\"}", "code text key", 8));
    CHECK(Rejects("{\"id\":\"x\",\"revision\":1}", "\"revision\"", 1));

    // id는 36자 소문자, revision은 1 이상이다(조합 문구 안에서도).
    CHECK(Rejects("{\"id\":\"0000000000005446000000000000000a\",\"revision\":1,\"source\":\"a\"}",
                  "text id", 7));
    CHECK(Rejects("{\"id\":\"00000000-0000-5446-0000-00000000000A\",\"revision\":1,"
                  "\"source\":\"a\"}",
                  "text id", 7));
    CHECK(Rejects("{\"id\":\"00000000-0000-0000-0000-000000000000\",\"revision\":1,"
                  "\"source\":\"a\"}",
                  "text id", 7));
    CHECK(Rejects("{\"id\":\"00000000-0000-5446-0000-00000000000a\",\"revision\":0,"
                  "\"source\":\"a\"}",
                  "revision", 57));
    CHECK(RejectsArgument("{\"id\":\"00000000-0000-5446-0000-00000000000a\",\"revision\":0,"
                          "\"source\":\"a\"}",
                          "revision", 56));

    // 값.
    CHECK(Rejects("{\"integer\":9223372036854775808}", "signed 64-bit", 12));
    CHECK(Rejects("{\"integer\":1.0}", "signed 64-bit", 12));
    CHECK(Rejects("{\"integer\":\"1\"}", "signed 64-bit", 12));
    CHECK(RejectsArgument("{\"uint64\":-1}", "unsigned 64-bit", 10));
    CHECK(RejectsArgument("{\"double\":\"NaN\"}", "\"nan\"", 10));
    CHECK(RejectsArgument("{\"utcTime\":\"2026-02-30T00:00:00Z\"}", "ISO 8601", 11));
    CHECK(RejectsArgument("{\"utcTime\":5}", "ISO 8601", 11));
    CHECK(RejectsArgument("{\"wallTime\":\"2026-12-26T00:00:00Z\"}", "no time zone", 12));
    CHECK(RejectsArgument("{\"wallTime\":\"2026-12-26T00:00:00-08:00\"}", "no time zone", 12));
    CHECK(RejectsArgument("{\"duration\":90}", "duration", 12));
    CHECK(RejectsArgument("{\"duration\":\"1h\"}", "duration", 12));
    CHECK(RejectsArgument("{\"currency\":\"usd\",\"amount\":1}", "currency code", 12));
    CHECK(RejectsArgument("{\"currency\":\"USD\"}", "\"amount\"", 0));
    CHECK(RejectsArgument("{\"currency\":\"USD\",\"minorUnits\":1}", "\"digits\"", 0));
    CHECK(RejectsArgument("{\"currency\":\"USD\",\"amount\":1,\"digits\":2}", "\"digits\"", 0));
    CHECK(RejectsArgument("{\"currency\":\"USD\",\"minorUnits\":1.5,\"digits\":2}", "signed 64-bit",
                          31));
    CHECK(RejectsArgument("{\"currency\":\"USD\",\"minorUnits\":1,\"digits\":16}", "digits", 42));
}

// 메타데이터 문구는 단독으로도 이력 안에서도 쓰지 않는다.
TEST(TextHistoryJson_MetadataTextsAreUnsupported) {
    auto metadata = Text::Metadata(CaptionId, "Health");
    REQUIRE(metadata);
    CHECK(WriteError(metadata.Value()) == ErrorCode::Unsupported);
    CHECK(WriteError(One(metadata.Value())) == ErrorCode::Unsupported);
}

// 한도는 byte 이력과 같다: 깊이 64, 노드 1024, 이력 1 MiB, 인자 수.
TEST(TextHistoryJson_LimitsMatchTheByteHistory) {
    SystemAllocator allocator;
    StringBuilder<4096> deepest(allocator);
    REQUIRE(WriteLine(Nested(MaxTextHistoryDepth), deepest));
    TextJsonReport report;
    auto read = ReadLine(deepest.View(), report);
    REQUIRE(read);
    CHECK(SameHistory(read.Value(), Nested(MaxTextHistoryDepth)));
    CHECK(WriteError(Nested(MaxTextHistoryDepth + 1)) == ErrorCode::CapacityExceeded);

    const auto tooLarge = [&](StringView json, StringView part) noexcept {
        const auto result = ReadLine(json, report);
        return !result && result.Error() == ErrorCode::CapacityExceeded &&
               report.problem.Contains(part, StringComparison::CaseSensitive);
    };
    StringBuilder<4096> deeper(allocator);
    REQUIRE(
        deeper.TryAppendFormat("{{\"format\":\"{{A}}\",\"args\":{{\"A\":{}}}}}", deepest.View()));
    CHECK(tooLarge(deeper.View(), "nested too deeply"));

    // 노드 1024개까지: 뿌리 1 + pattern 1 + 묶음 64개(각각 Format 1 + pattern 1 + 인자).
    const auto wide = [](usize lastGroup, StringBuilderBase& out) noexcept {
        constexpr usize groups = 64;
        constexpr usize perGroup = 14;
        bool appended = out.TryAppend("{\"format\":\"x\",\"args\":{").IsOk();
        for (usize group = 0; group < groups; ++group) {
            appended = appended && out.TryAppendFormat("{}\"G{}\":{{\"format\":\"x\",\"args\":{{",
                                                       group == 0 ? "" : ",", group);
            const usize count = group + 1 == groups ? lastGroup : perGroup;
            for (usize index = 0; index < count; ++index) {
                appended =
                    appended && out.TryAppendFormat("{}\"A{}\":\"\"", index == 0 ? "" : ",", index);
            }

            appended = appended && out.TryAppend("}}");
        }

        return appended && out.TryAppend("}}");
    };
    // 2 + 63 × (2 + 14) + (2 + 12) = 1024.
    static_assert(MaxTextArguments == 64 && MaxTextHistoryNodes == 1024);
    StringBuilder<4096> full(allocator);
    REQUIRE(wide(12, full));
    CHECK(ReadLine(full.View(), report));
    StringBuilder<4096> over(allocator);
    REQUIRE(wide(13, over));
    CHECK(tooLarge(over.View(), "too many parts"));

    StringBuilder<4096> many(allocator);
    REQUIRE(many.TryAppend("{\"format\":\"x\",\"args\":{\"A\":\"\""));
    for (usize index = 0; index < MaxTextArguments; ++index) {
        REQUIRE(many.TryAppendFormat(",\"A{}\":\"\"", index));
    }

    REQUIRE(many.TryAppend("}}"));
    CHECK(tooLarge(many.View(), "too many arguments"));

    // 원문 byte: 표지·길이까지 1 MiB에 꼭 맞으면 되고 하나 더 길면 안 된다.
    constexpr usize caseOverhead = 1 + 1 + 4;
    const auto upper = [&](usize bytes, StringBuilderBase& out) noexcept {
        bool appended = out.TryAppend("{\"upper\":\"").IsOk();
        for (usize index = 0; index < bytes && appended; ++index) {
            appended = out.TryAppend("a").IsOk();
        }

        return appended && out.TryAppend("\"}");
    };
    StringBuilder<64> fits(allocator);
    REQUIRE(upper(MaxTextHistoryBytes - caseOverhead, fits));
    auto longest = ReadLine(fits.View(), report);
    REQUIRE(longest);
    CHECK(report.inputBytes == MaxTextHistoryBytes);
    StringBuilder<64> tooLong(allocator);
    REQUIRE(upper(MaxTextHistoryBytes - caseOverhead + 1, tooLong));
    CHECK(tooLarge(tooLong.View(), "too long"));
}

// 할당이 어디서 실패해도 그 오류이고(값이 틀렸다고 하지 않는다) 남는 할당이 없다.
TEST(TextHistoryJson_AllocationFailuresLeaveNothing) {
    const Text text =
        Text::Format(Text::FromValue("{A} {B} {C}"),
                     {{"A", Text::Format(Localized(CaptionId, 1, "{N}"), {{"N", 4}})},
                      {"B", Text::FromValue("a value longer than any inline string").ToUpper()},
                      {"C", 2.5}});
    SystemAllocator allocator;
    StringBuilder<1024> json(allocator);
    REQUIRE(WriteLine(text, json));
    JsonDocument document(allocator);
    REQUIRE(document.Parse(json.View()).Succeeded());

    SystemAllocator backing;
    test::NFailAllocator failing(backing);
    bool written = false;
    bool read = false;
    uint64 failures = 0;
    for (uint64 attempt = 1; attempt <= 256 && !(written && read); ++attempt) {
        ScopedTextAllocatorOverride scope(failing);
        StringBuilder<1024> out(allocator);
        failing.FailOnAttempt(attempt);
        const auto wrote = WriteLine(text, out);
        failing.DisableFailure();
        written = wrote.IsOk();
        CHECK(written ? out.View() == json.View() : wrote.Error() == ErrorCode::OutOfMemory);

        TextJsonReport report;
        failing.FailOnAttempt(attempt);
        auto result = ReadTextJson(document.Root(), report);
        failing.DisableFailure();
        read = result.IsOk();
        CHECK(report.problem.IsEmpty());
        if (read) {
            CHECK(result.Value().IsIdentical(text));
        } else {
            ++failures;
            CHECK(result.Error() == ErrorCode::OutOfMemory);
            CHECK(backing.Stats().liveAllocations == 0);
        }
    }

    CHECK(written && read && failures > 0);
    CHECK(backing.Stats().liveAllocations == 0);
}

} // namespace text_history_json_tests_file
