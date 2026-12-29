#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <Localization/TextAllocatorOverride.h>
#include <Localization/TextContext.h>
#include <Localization/TextContractOverride.h>

// 계약 위반 뒤에도 계속하는 처리(Release — Docs/Design/Localization 4.6절 "LZ21b 구현 규칙")가
// 돌려주는 값이다. 멈추는 처리와 Error 로그는 TextFatalTests가 자식 프로세스로 본다.
using namespace rocks;

namespace text_contract_tests_file {

namespace {

constexpr TextLiteral ContractPattern = Loc("TextContractTest.Pattern", "{Name}: {Count}");

void CheckShown(const Text& text, StringView expected) {
    auto resolved = ResolveText(text, TextContextSnapshot::Source());
    REQUIRE(resolved);
    CHECK(resolved.Value().value.View() == expected);
}

} // namespace

TEST(TextFormatReportModeLeavesOutUnusedArguments) {
    const ScopedTextContractOverride contract(TextContractMode::Report);
    const Text word = Text::FromValue("x");
    // 남는 인자가 앞·가운데·뒤 어디에 있어도 나머지로 만든다.
    CheckShown(ContractPattern.Format(
                   {{"First", word}, {"Name", word}, {"Middle", 7}, {"Count", 3}, {"Last", word}}),
               "x: 3");
    CheckShown(Loc("TextContractTest.Plain", "Saved").Format({{"Name", word}}), "Saved");
    CheckShown(Text::Format(Text::FromValue("[{Name}]"), {{"Name", word}, {"Other", word}}), "[x]");
}

TEST(TextFormatReportModeKeepsThePatternVisible) {
    const ScopedTextContractOverride contract(TextContractMode::Report);
    const Text word = Text::FromValue("x");
    const Text pattern = ContractPattern;
    const auto isPattern = [&pattern](const Text& text) noexcept {
        return text.IsIdentical(pattern, {.maxDepth = 1, .maxWork = 0});
    };
    // 모자람, 모자람과 남음, 틀린 종류, 잘못된 이름, 같은 이름 두 번이다.
    CHECK(isPattern(ContractPattern.Format({{"Name", word}})));
    CHECK(isPattern(ContractPattern.Format({{"Name", word}, {"Other", 1}})));
    CHECK(isPattern(ContractPattern.Format({{"Name", word}, {"Count", 1}, {"0bad", 1}})));
    CHECK(isPattern(ContractPattern.Format({{"Name", word}, {"Count", 1}, {"Name", word}})));
    CheckShown(ContractPattern.Format({{"Name", word}}), "{Name}: {Count}");
    const Text plural = Loc("TextContractTest.Plural", "{Count, plural, other {#}}");
    CHECK(
        Text::Format(plural, {{"Count", word}}).IsIdentical(plural, {.maxDepth = 1, .maxWork = 0}));

    // 문법 오류인 pattern과 너무 많은 인자다.
    CheckShown(Text::Format(Text::FromValue("{Name"), {{"Name", word}}), "{Name");
    SystemAllocator allocator;
    Array<TextArgument> many(allocator);
    for (usize index = 0; index <= MaxTextArguments; ++index) {
        REQUIRE(many.TryPushBack({"Name", word}));
    }

    CHECK(isPattern(ContractPattern.Format(many.View())));

    // 원문이 아닌 pattern(Format 이력)과 메타데이터 문구다.
    const Text formatted = ContractPattern.Format({{"Name", word}, {"Count", 3}});
    CheckShown(Text::Format(formatted, {{"Name", word}}), "x: 3");
    auto metadata = Text::Metadata(TextId{1, 2}, "{Name}");
    REQUIRE(metadata);
    CheckShown(Text::Format(metadata.Value(), {{"Name", word}}), "{Name}");
}

TEST(TextFormatReportModeShowsEmptyTextArgumentsAsBlank) {
    const ScopedTextContractOverride contract(TextContractMode::Report);
    const Text empty;
    CheckShown(ContractPattern.Format({{"Name", empty}, {"Count", 3}}), ": 3");
    CHECK(!Text::Format(empty, {{"Name", 1}}).IsValid());
}

TEST(TextFormatReportModeKeepsDataPatternRules) {
    const ScopedTextContractOverride contract(TextContractMode::Report);
    // 데이터(에셋) pattern은 남는 인자도 pattern 그대로다(구성과 상관없는 규칙 — 4.6절).
    auto pattern = Text::Localized({31, 41}, 1, "{Name}");
    REQUIRE(pattern);
    const Text word = Text::FromValue("x");
    CHECK(Text::Format(pattern.Value(), {{"Name", word}, {"Other", word}})
              .IsIdentical(pattern.Value(), {.maxDepth = 1, .maxWork = 0}));
}

TEST(TextFormatReportModeReleasesEverythingOnAllocationFailure) {
    const ScopedTextContractOverride contract(TextContractMode::Report);
    SystemAllocator backing;
    test::NFailAllocator failing(backing);
    {
        const ScopedTextAllocatorOverride scope(failing);
        const Text pattern = Text::FromValue("{Name}: {Count}");
        const Text empty;
        // 남는 인자를 빼고 빈 인자를 채우는 길의 할당마다 실패시킨다.
        const auto format = [&pattern, &empty]() noexcept {
            return Text::Format(pattern, {{"Unused", 1}, {"Name", empty}, {"Count", 3}});
        };
        failing.DisableFailure();
        REQUIRE(format().IsValid());
        const uint64 attempts = failing.Attempts();
        REQUIRE(attempts > 0);
        const uint64 live = backing.Stats().liveAllocations;
        for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
            failing.FailOnAttempt(attempt);
            CHECK(!format().IsValid());
            CHECK(backing.Stats().liveAllocations == live);
        }

        failing.DisableFailure();
    }

    CHECK(backing.Stats().liveAllocations == 0);
}

} // namespace text_contract_tests_file
