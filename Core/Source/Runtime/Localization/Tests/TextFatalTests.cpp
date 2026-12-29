#include <TestSupport/HostFailure.h>
#include <TestSupport/Test.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Time/DateTime.h>
#include <Core/Time/TimeSpan.h>
#include <Localization/CultureRules.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <Localization/TextContext.h>
#include <Localization/TextContractOverride.h>
#include <Localization/TextKeyView.h>
#include <Platform/Process.h>
#include <TestSupport/ProcessProbe.h>
#include <string.h>

// 계약 위반이 Fatal로 끝나는지 자식 프로세스로 확인한다(Docs/Design/Localization 4.2·4.6절).
// Text::Format의 계약 위반은 Release에서 Error 로그를 남기고 계속하므로(4.6절 "LZ21b 구현 규칙"),
// 두 처리를 어느 구성에서나 보도록 처리를 정하고 시나리오를 돈다.
using namespace rocks;

namespace rocks::test {
bool RegisterProcessProbe(const char* mode,
                          int (*function)(int, const char* const*) noexcept) noexcept;
} // namespace rocks::test

namespace text_fatal_tests_file {

namespace {

constexpr char FatalProbeMode[] = "localization-text-fatal";
// probe가 시나리오 이름을 받는 인자 위치다(실행 파일, --process-probe, 모드, 시나리오).
constexpr int ScenarioArgument = 3;
// 시나리오 이름 앞에 붙이면 계약 위반을 알리기만 한다(TextContractMode::Report).
constexpr StringView ReportPrefix = "report:";

// 자식 쪽이다. Fatal이 나면 돌아오지 않는다. 돌아오면 검출이 빠졌다는 뜻이라 0으로 끝내 부모가
// 실패로 본다.
int FatalProbe(int argc, const char* const* argv) noexcept {
    rocks::test::PrepareFatalTestProcess();
    if (argc <= ScenarioArgument) {
        return 0;
    }

    StringView scenario(argv[ScenarioArgument], strlen(argv[ScenarioArgument]));
    const bool reports = scenario.StartsWith(ReportPrefix, StringComparison::CaseSensitive);
    if (reports) {
        scenario = scenario.SliceBytes(ReportPrefix.ByteCount(),
                                       scenario.ByteCount() - ReportPrefix.ByteCount());
    }

    if (scenario == "default-contract") {
        // 구성의 기본 처리다(override 없음).
        (void)Loc("FatalTest.Default", "{Name}").Format({});
        return 0;
    }

    const ScopedTextContractOverride contract(reports ? TextContractMode::Report
                                                      : TextContractMode::Stop);
    Text pattern = Text::FromValue("{Name}");
    Text value = Text::FromValue("x");
    if (scenario == "from-value-invalid-utf8") {
        (void)Text::FromValue(StringView("\xC0\xAF", 2));
    } else if (scenario == "loc-invalid-utf8") {
        // 원문 UTF-8은 컴파일 때 보지 않고 첫 변환 때 본다(Loc.h 컴파일 시간 메모).
        const Text broken = Loc("FatalTest.Broken", "x\xFF");
        (void)broken;
    } else if (scenario == "format-empty-pattern") {
        Text empty;
        (void)Text::Format(empty, {{"Name", value}});
    } else if (scenario == "from-value-too-large") {
        // 검사 순서와 무관하게 실제 byte를 준다('a' 채움은 유효 UTF-8이라 크기만 어긋난다).
        SystemAllocator allocator;
        const usize bytes = MaxTextSourceBytes + 1;
        auto block = allocator.Allocate(bytes, 1);
        if (block) {
            memset(block.Value(), 'a', bytes);
            (void)Text::FromValue(StringView(static_cast<const char*>(block.Value()), bytes));
        }
    } else if (scenario == "format-bad-name") {
        (void)Text::Format(pattern, {{"0bad", value}});
    } else if (scenario == "format-empty-name") {
        (void)Text::Format(pattern, {{"", value}});
    } else if (scenario == "format-long-name") {
        // MaxTextArgumentNameBytes + 1 byte다(규칙에 맞는 PascalCase라 길이만 어긋난다).
        char name[MaxTextArgumentNameBytes + 1];
        memset(name, 'A', sizeof(name));
        (void)Text::Format(pattern, {{StringView(name, sizeof(name)), value}});
    } else if (scenario == "format-non-ascii-name") {
        // "이름"(UTF-8)이다 — 인자 이름은 ASCII 식별자만 받는다.
        (void)Text::Format(pattern, {{"\xEC\x9D\xB4\xEB\xA6\x84", value}});
    } else if (scenario == "format-too-many") {
        // 인자 수 검사는 이름 검사보다 앞이라 이름이 겹쳐도 수 초과로 끝난다.
        SystemAllocator allocator;
        Array<TextArgument> arguments(allocator);
        for (usize index = 0; index <= MaxTextArguments; ++index) {
            if (!arguments.TryPushBack({"Name", value})) {
                return 0;
            }
        }

        (void)Text::Format(pattern, arguments.View());
    } else if (scenario == "format-duplicate-name") {
        (void)Text::Format(pattern, {{"Name", value}, {"Name", value}});
    } else if (scenario == "format-empty-argument") {
        Text empty;
        (void)Text::Format(pattern, {{"Name", empty}});
    } else if (scenario == "format-code-syntax") {
        // 코드 pattern(FromValue)의 문법 오류는 계약 위반이다(데이터 pattern은 Error와 pattern
        // 그대로).
        (void)Text::Format(Text::FromValue("{Name"), {{"Name", value}});
    } else if (scenario == "contract-scope-end") {
        {
            const ScopedTextContractOverride outer(TextContractMode::Stop);
            {
                const ScopedTextContractOverride inner(TextContractMode::Report);
                (void)Loc("FatalTest.InnerScope", "{Name}").Format({});
            }

            // 안쪽 범위가 끝나 바깥의 Stop으로 돌아왔으므로 여기서 멈춘다.
            (void)Loc("FatalTest.OuterScope", "{Name}").Format({});
        }

        (void)Loc("FatalTest.AfterScope", "{Name}").Format({});
    } else if (scenario == "format-code-missing") {
        (void)Loc("FatalTest.Missing", "{Count} {Name}").Format({{"Count", 1}});
    } else if (scenario == "format-code-unused") {
        (void)Loc("FatalTest.Unused", "{Count}").Format({{"Count", 1}, {"Extra", value}});
    } else if (scenario == "format-code-kind") {
        (void)Loc("FatalTest.Kind", "{Count, plural, other {#}}").Format({{"Count", value}});
    } else if (scenario == "format-code-date") {
        (void)Loc("FatalTest.Date", "{When, date}").Format({{"When", 1}});
    } else if (scenario == "format-code-date-number") {
        (void)Loc("FatalTest.DateNumber", "{Ratio, number, percent}")
            .Format({{"Ratio", DateTime::MinValue()}});
    } else if (scenario == "format-code-date-select") {
        (void)Loc("FatalTest.DateSelect", "{When, select, other {x}}")
            .Format({{"When", DateTime::MinValue()}});
    } else if (scenario == "format-code-duration") {
        (void)Loc("FatalTest.Duration", "{Took, duration}").Format({{"Took", 1}});
    } else if (scenario == "format-code-duration-number") {
        (void)Loc("FatalTest.DurationNumber", "{Took, number}").Format({{"Took", TimeSpan()}});
    } else if (scenario == "format-code-currency") {
        (void)Loc("FatalTest.Currency", "{Price, number, currency}").Format({{"Price", 1.5}});
    } else if (scenario == "format-code-currency-number") {
        (void)Loc("FatalTest.CurrencyNumber", "{Price, number}")
            .Format({{"Price", TextCurrency()}});
    } else if (scenario == "provider-scope-order") {
        // 바깥 범위를 먼저 닫는다(안쪽부터 닫는 규칙 위반).
        SourceTextContextProvider first;
        SourceTextContextProvider second;
        alignas(TextContextProviderScope) unsigned char outer[sizeof(TextContextProviderScope)];
        alignas(TextContextProviderScope) unsigned char inner[sizeof(TextContextProviderScope)];
        auto* outerScope = InitializeAt<TextContextProviderScope>(outer, &first);
        auto* innerScope = InitializeAt<TextContextProviderScope>(inner, &second);
        DestroyAt(outerScope);
        DestroyAt(innerScope);
    } else if (scenario == "key-state-name-out-of-range") {
        // 열거 밖 값이다(마지막 상태 다음).
        (void)TextKeyStateName(
            static_cast<TextKeyState>(static_cast<uint8>(TextKeyState::Invalid) + 1));
    } else if (scenario == "format-not-source") {
        Text formatted = Text::Format(pattern, {{"Name", value}});
        (void)Text::Format(formatted, {{"Name", value}});
    } else if (scenario == "format-case-pattern") {
        // 대소문자를 바꾼 문구는 원문 문구가 아니다(5.10절).
        (void)Text::Format(pattern.ToUpper(), {{"Name", value}});
    } else if (scenario == "format-metadata-pattern") {
        // 메타데이터 문구는 서식이 아니다(6.2절). 원문이 맞는 서식이어도 pattern으로 쓸 수 없다.
        auto metadata = Text::Metadata(TextId{1, 2}, "{Name}");
        if (metadata) {
            (void)Text::Format(metadata.Value(), {{"Name", value}});
        }
    } else if (scenario == "number-min-above-max") {
        TextNumber number = TextNumber::Real(1.5);
        number.minFractionDigits = 2;
        number.maxFractionDigits = 1;
        (void)CultureRules::Root().Cardinal(number);
    } else if (scenario == "number-max-too-large") {
        TextNumber number = TextNumber::Real(1.5);
        number.maxFractionDigits = MaxTextNumberFractionDigits + 1;
        SystemAllocator allocator;
        String out(allocator);
        CultureRules::Root().FormatNumber(number, true, out);
    }

    return 0;
}

const bool FatalProbeRegistered = rocks::test::RegisterProcessProbe(FatalProbeMode, &FatalProbe);

struct FatalRun {
    bool ran = false;
    bool abnormal = false;
    char error[4096] = {};
};

// 자식을 띄워 끝날 때까지 기다린다(시간 한도를 두지 않는다 — 기계 부하로 결과가 바뀌지 않게).
FatalRun RunFatalProbe(const char* scenario) noexcept {
    FatalRun result;
    char executable[4096];
    usize executableBytes = 0;
    if (!platform::GetExecutablePath(executable, sizeof(executable), executableBytes)) {
        return result;
    }

    constexpr char ProbeSwitch[] = "--process-probe";
    const platform::ProcessArgument arguments[] = {{ProbeSwitch, sizeof(ProbeSwitch) - 1},
                                                   {FatalProbeMode, sizeof(FatalProbeMode) - 1},
                                                   {scenario, strlen(scenario)}};
    platform::ProcessStartInfo info;
    info.executable = executable;
    info.executableBytes = executableBytes;
    info.arguments = arguments;
    info.argumentCount = sizeof(arguments) / sizeof(arguments[0]);
    info.output = platform::ProcessStreamMode::Null;
    info.error = platform::ProcessStreamMode::Pipe;
    platform::ProcessRunOptions options;
    options.error = result.error;
    options.errorCapacity = sizeof(result.error) - 1;
    const platform::ProcessRunResult run = platform::RunProcess(info, options);
    if (!run.status || run.timedOut) {
        return result;
    }

    result.ran = true;
    result
        .error[run.errorBytes < sizeof(result.error) ? run.errorBytes : sizeof(result.error) - 1] =
        '\0';
    result.abnormal = run.exit.kind != platform::ProcessExitKind::Exited || run.exit.code != 0;
    return result;
}

void CheckFatal(const char* scenario, const char* message) {
    if (!rocks::test::ProcessSpawnExpected()) {
        return;
    }

    REQUIRE(FatalProbeRegistered);
    const FatalRun run = RunFatalProbe(scenario);
    REQUIRE(run.ran);
    CHECK(run.abnormal);
    CHECK(strstr(run.error, message) != nullptr);
}

// 같은 위반을 알리기만 하면 Error 로그(LogSystem 설치 전이라 표준 오류로 간다)를 남기고 끝까지
// 간다. scenario는 ReportPrefix가 붙은 이름이다.
void CheckReported(const char* scenario, const char* message) {
    if (!rocks::test::ProcessSpawnExpected()) {
        return;
    }

    REQUIRE(FatalProbeRegistered);
    const FatalRun run = RunFatalProbe(scenario);
    REQUIRE(run.ran);
    CHECK(!run.abnormal);
    CHECK(strstr(run.error, message) != nullptr);
}

} // namespace

TEST(TextFromValueInvalidUtf8IsFatal) {
    CheckFatal("from-value-invalid-utf8", "Text::FromValue received invalid UTF-8");
    CheckFatal("from-value-too-large", "Text::FromValue received more than MaxTextSourceBytes");
}

TEST(TextFormatCodePatternMismatchesAreFatal) {
    CheckFatal("format-code-syntax", "Text::Format received a pattern with invalid format syntax");
    CheckFatal("format-code-missing", "Text format arguments do not match the pattern");
    CheckFatal("format-code-unused", "Text format arguments do not match the pattern");
    CheckFatal("format-code-kind", "Text format arguments do not match the pattern");
    CheckFatal("format-code-date", "Text format arguments do not match the pattern");
    CheckFatal("format-code-date-number", "Text format arguments do not match the pattern");
    CheckFatal("format-code-date-select", "Text format arguments do not match the pattern");
    CheckFatal("format-code-duration", "Text format arguments do not match the pattern");
    CheckFatal("format-code-duration-number", "Text format arguments do not match the pattern");
    CheckFatal("format-code-currency", "Text format arguments do not match the pattern");
    CheckFatal("format-code-currency-number", "Text format arguments do not match the pattern");
    CheckFatal("format-not-source", "Text::Format received a pattern that is not source text");
    CheckFatal("format-case-pattern", "Text::Format received a pattern that is not source text");
    CheckFatal("format-metadata-pattern", "Text::Format received a metadata text as its pattern");
}

TEST(TextFormatContractViolationsAreReportedInReportMode) {
    CheckReported("report:format-empty-pattern", "Text::Format received an empty pattern");
    CheckReported("report:format-too-many",
                  "Text::Format received more than MaxTextArguments arguments");
    CheckReported("report:format-bad-name", "Text::Format received an invalid argument name");
    CheckReported("report:format-duplicate-name",
                  "Text::Format received a duplicate argument name");
    CheckReported("report:format-empty-argument", "Text::Format received an empty Text argument");
    CheckReported("report:format-not-source",
                  "Text::Format received a pattern that is not source text");
    CheckReported("report:format-metadata-pattern",
                  "Text::Format received a metadata text as its pattern");
    CheckReported("report:format-code-syntax", "Text format arguments do not match");
    // 코드 문구는 키와 원인을 적는다.
    CheckReported("report:format-code-missing",
                  "do not match the source of 'FatalTest.Missing': missing Name");
    CheckReported("report:format-code-unused",
                  "do not match the source of 'FatalTest.Unused': unused Extra");
    CheckReported("report:format-code-kind",
                  "do not match the source of 'FatalTest.Kind': a number is needed for Count");
}

// 범위가 끝나면 바깥 처리로 돌아가고, 멈추기 전에 Error 로그가 남는다.
TEST(TextContractOverrideEndsWithItsScope) {
    CheckFatal("report:contract-scope-end", "source of 'FatalTest.InnerScope': missing Name");
    CheckFatal("report:contract-scope-end", "source of 'FatalTest.OuterScope': missing Name");
}

// override가 없으면 Release만 계속한다.
TEST(TextContractDefaultFollowsTheConfiguration) {
    constexpr const char* Message = "source of 'FatalTest.Default': missing Name";
    if (IsReleaseBuild) {
        CheckReported("default-contract", Message);
    } else {
        CheckFatal("default-contract", Message);
    }
}

TEST(LocInvalidUtf8IsFatalOnFirstConversion) {
    CheckFatal("loc-invalid-utf8", "A Loc or Invariant literal is not valid UTF-8");
}

TEST(TextKeyStateNameOutsideTheEnumerationIsFatal) {
    CheckFatal("key-state-name-out-of-range",
               "TextKeyStateName got a state outside the enumeration");
}

TEST(TextContextProviderScopesClosedOutOfOrderAreFatal) {
    CheckFatal("provider-scope-order",
               "TextContextProviderScope instances were not closed innermost first");
}

// TextNumber의 소수 자리는 min ≤ max ≤ 15다(5.5절 "LZ4a 구현 규칙").
TEST(CultureRulesTextNumberFractionDigitContractIsFatal) {
    CheckFatal("number-min-above-max", "Text number fraction digits break min <= max <= 15");
    CheckFatal("number-max-too-large", "Text number fraction digits break min <= max <= 15");
}

TEST(TextFormatContractViolationsAreFatal) {
    CheckFatal("format-empty-pattern", "Text::Format received an empty pattern");
    CheckFatal("format-bad-name", "Text::Format received an invalid argument name");
    CheckFatal("format-empty-name", "Text::Format received an invalid argument name");
    CheckFatal("format-long-name", "Text::Format received an invalid argument name");
    CheckFatal("format-non-ascii-name", "Text::Format received an invalid argument name");
    CheckFatal("format-too-many", "Text::Format received more than MaxTextArguments arguments");
    CheckFatal("format-duplicate-name", "Text::Format received a duplicate argument name");
    CheckFatal("format-empty-argument", "Text::Format received an empty Text argument");
}

} // namespace text_fatal_tests_file
