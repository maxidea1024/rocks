#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/CodeTextId.h>
#include <Localization/CultureRules.h>
#include <Localization/CultureTag.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <Localization/TextAllocatorOverride.h>
#include <Localization/TextContext.h>
#include <Localization/TextKeyView.h>
#include <Platform/Fatal.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 대소문자를 바꾼 문구 시험이다(Docs/Design/Localization 5.10절, 10장 대소문자 행). 글자 규칙은
// Core의 CaseMappingTests, 이력 byte는 TextHistoryTests가 본다.
using namespace rocks;

namespace text_case_tests_file {

namespace {

CultureTag TagOf(StringView culture) noexcept {
    auto tag = CultureTag::Parse(culture);
    if (!tag) {
        platform::Fatal("The test culture is not valid");
    }

    return tag.Value();
}

// 화면 언어 culture, 서식 언어 formats의 빈 사슬 문맥이다.
TextContextSnapshot ContextOf(StringView culture, StringView formats) noexcept {
    auto made = TextContextSnapshot::Create(TagOf(culture), TagOf(formats), {}, nullptr);
    if (!made) {
        platform::Fatal("The test text context could not be created");
    }

    return Move(made.Value());
}

bool Shows(const Text& text, const TextContextSnapshot& context, StringView expected) noexcept {
    auto resolved = ResolveText(text, context);
    return resolved && resolved.Value().value.View() == expected;
}

} // namespace

TEST(TextCase_FollowsTheTextLanguage) {
    const Text title = Loc("TextCaseTest.Title", "diz ISI");
    const Text upper = title.ToUpper();
    const Text lower = title.ToLower();
    CHECK(Shows(upper, TextContextSnapshot::Source(), "DIZ ISI"));
    CHECK(Shows(lower, TextContextSnapshot::Source(), "diz isi"));
    for (const StringView culture :
         {StringView("tr"), StringView("tr-TR"), StringView("az-Latn")}) {
        CHECK(Shows(upper, ContextOf(culture, "en"), "D\u0130Z ISI"));
        CHECK(Shows(lower, ContextOf(culture, "en"), "diz \u0131s\u0131"));
    }

    // 서식 언어는 대소문자를 바꾸지 않는다.
    CHECK(Shows(upper, ContextOf("en", "tr"), "DIZ ISI"));

    const Text greek = Text::FromValue("\u0386\u03BB\u03C6\u03B1 \u0587").ToUpper();
    CHECK(Shows(greek, ContextOf("el", "el"), "\u0391\u039B\u03A6\u0391 \u0535\u0552"));
    CHECK(Shows(greek, ContextOf("hy", "hy"), "\u0386\u039B\u03A6\u0391 \u0535\u054E"));
    CHECK(Shows(Text::FromValue("I\u0301").ToLower(), ContextOf("lt", "lt"), "i\u0307\u0301"));
}

TEST(TextCase_AliasesAndRootNumbersKeepTheLanguageRules) {
    // 별칭(ISO 639-2 세 글자)은 푼 언어의 규칙이다.
    const Text upper = Text::FromValue("diz").ToUpper();
    CHECK(Shows(upper, ContextOf("tur", "en"), "D\u0130Z"));
    CHECK(Shows(upper, ContextOf("aze", "en"), "D\u0130Z"));

    // 숫자 데이터가 없어 root 숫자를 쓰는 규칙도 그 언어의 대소문자다.
    SystemAllocator allocator;
    auto rootNumbers = CultureRules::FindWithRootNumbers(TagOf("tr"));
    REQUIRE(rootNumbers);
    String out(allocator);
    REQUIRE(rootNumbers.Value().TryToUpper("i", out));
    CHECK(out.View() == StringView("\u0130"));

    // 그런 언어의 문맥(az-Arab — 숫자 데이터가 없는 문자 체계)도 같다.
    const TextContextSnapshot arabic = ContextOf("az-Arab", "az-Arab");
    CHECK(arabic.UsesRootNumbers());
    CHECK(Shows(upper, arabic, "D\u0130Z"));
}

TEST(TextCase_TranslationIsMappedAfterTheLanguageSwitch) {
    constexpr StringView Source = "Quests";
    const Text upper = Text(Loc("TextCaseTest.Quests", "Quests")).ToUpper();
    const CatalogEntry entries[] = {
        {CodeKeyTextId("TextCaseTest.Quests"), CodeTextSourceRevision(Source), "\u00DCbersicht"}};
    auto catalog = CatalogSnapshot::Create("de", 1, Span<const CatalogEntry>(entries));
    REQUIRE(catalog);
    auto german =
        TextContextSnapshot::Create(TagOf("de"), Span<const CatalogSnapshot>(&catalog.Value(), 1));
    REQUIRE(german);
    CHECK(Shows(upper, TextContextSnapshot::Source(), "QUESTS"));
    CHECK(Shows(upper, german.Value(), "\u00DCBERSICHT"));
    CHECK(Shows(upper, TextContextSnapshot::Source(), "QUESTS"));
}

TEST(TextCase_ComposesWithOtherTexts) {
    const TextContextSnapshot& source = TextContextSnapshot::Source();
    const Text name = Text::FromValue("Bob \u00DF");
    // 바꾼 문구를 다시 바꾼다: 되돌아가지 않는다(ß → SS → ss).
    CHECK(Shows(name.ToUpper(), source, "BOB SS"));
    CHECK(Shows(name.ToUpper().ToLower(), source, "bob ss"));

    // Format의 인자만, 또는 Format 전체(숫자·원문 글자 포함)를 바꾼다.
    const Text joined = Loc("TextCaseTest.Joined", "{Name} joined ({Count})");
    CHECK(Shows(Text::Format(joined, {{"Name", name.ToUpper()}, {"Count", 1234}}), source,
                "BOB SS joined (1,234)"));
    CHECK(Shows(Text::Format(joined, {{"Name", name}, {"Count", 1234}}).ToUpper(), source,
                "BOB SS JOINED (1,234)"));

    // selector는 바꾼 결과로 고르고, 조사는 바꾼 결과의 끝 글자를 본다.
    const Text choice = Loc("TextCaseTest.Choice", "{Kind, select, YES {on} other {off}}");
    const Text yes = Text::FromValue("yes");
    CHECK(Shows(Text::Format(choice, {{"Kind", yes.ToUpper()}}), source, "on"));
    CHECK(Shows(Text::Format(choice, {{"Kind", yes}}), source, "off"));
    const Text josa = Loc("TextCaseTest.Josa", "{Name}{Name, josa, \uC744}");
    const Text korean = Text::FromValue("Rocks \uAC80");
    CHECK(Shows(Text::Format(josa, {{"Name", korean.ToUpper()}}), ContextOf("ko", "ko"),
                "ROCKS \uAC80\uC744"));
}

TEST(TextCase_EmptyTextsStayAsTheyAre) {
    CHECK(!Text().ToUpper().IsValid());
    CHECK(!Text().ToLower().IsValid());
    const Text blank = Text::FromValue("");
    CHECK(blank.ToUpper().IsIdentical(blank));
    TextPersistentView view;
    REQUIRE(blank.ToUpper().TryGetPersistentForm(view));
    CHECK(view.form == TextPersistentForm::Invariant);
}

TEST(TextCase_InspectionLooksAtTheOriginal) {
    SystemAllocator allocator;
    const Text code = Loc("TextCaseTest.Inspect", "Inspect");
    const Text upper = code.ToUpper();
    CHECK(upper.SourcePattern() == StringView("Inspect"));
    CHECK(!upper.IsEmpty());
    CHECK(upper.IsIdentical(code.ToUpper()));
    CHECK(!upper.IsIdentical(code));
    CHECK(!upper.IsIdentical(code.ToLower()));
    CHECK(!upper.IsIdentical(upper.ToUpper()));
    CHECK(!upper.IsIdentical(Text::FromValue("Inspect").ToUpper()));
    // 잎 형태로 저장하지 않는다(이력이 싣는다).
    TextPersistentView view;
    CHECK(!upper.TryGetPersistentForm(view));

    // 키 보기는 원본의 코드 문구를 모은다. 원본과 바꾼 문구가 함께 있어도 한 번이다.
    const Text pattern = Text::FromValue("{A}{B}");
    Array<Text> parts(allocator);
    auto truncated = CollectTextKeyParts(Text::Format(pattern, {{"A", upper}, {"B", code}}), parts,
                                         TextKeyViewMaxParts);
    REQUIRE(truncated);
    CHECK(!truncated.Value());
    REQUIRE(parts.Size() == 1);
    CHECK(parts[0].IsIdentical(code));
}

TEST(TextCase_PseudoTextIsMappedAsShown) {
    if (IsReleaseBuild) {
        return;
    }

    SystemAllocator allocator;
    auto pseudo = TextContextSnapshot::Create(TagOf("pseudo"), {});
    REQUIRE(pseudo);
    const Text code = Loc("TextCaseTest.Pseudo", "diz");
    auto plain = ResolveText(code, pseudo.Value());
    REQUIRE(plain);
    String expected(allocator);
    REQUIRE(CultureRules::Root().TryToUpper(plain.Value().value.View(), expected));
    CHECK(expected.View() != plain.Value().value.View());
    CHECK(Shows(code.ToUpper(), pseudo.Value(), expected.View()));
}

TEST(TextCase_LimitsCoverBothResults) {
    const TextContextSnapshot& source = TextContextSnapshot::Source();
    const auto errorOf = [&](const Text& text, const TextResolveLimits& limits) noexcept {
        auto resolved = ResolveText(text, source, limits);
        return resolved ? ErrorCode::None : resolved.Error();
    };
    // ß 셋은 6 byte이고 대문자 결과(SSSSSS)도 6 byte다. ŉ는 2 byte에서 3 byte로 는다.
    TextResolveLimits limits;
    limits.maxOutputBytes = 6;
    CHECK(errorOf(Text::FromValue("\u00DF\u00DF\u00DF").ToUpper(), limits) == ErrorCode::None);
    CHECK(errorOf(Text::FromValue("\u0149\u0149\u0149").ToUpper(), limits) ==
          ErrorCode::CapacityExceeded);
    limits.maxOutputBytes = 5;
    CHECK(errorOf(Text::FromValue("\u00DF\u00DF\u00DF").ToUpper(), limits) ==
          ErrorCode::CapacityExceeded);

    // 깊이는 한 단계다.
    limits = TextResolveLimits{};
    const Text plain = Text::FromValue("a");
    limits.maxDepth = 1;
    CHECK(errorOf(plain, limits) == ErrorCode::None);
    CHECK(errorOf(plain.ToUpper(), limits) == ErrorCode::CapacityExceeded);
    limits.maxDepth = 2;
    CHECK(errorOf(plain.ToUpper(), limits) == ErrorCode::None);
    CHECK(errorOf(plain.ToUpper().ToLower(), limits) == ErrorCode::CapacityExceeded);

    // 작업량: 노드 1 + 원본(노드 1 + 원문 1 + 출력 1) + 원본 결과 1 + 쓴 byte 1.
    limits = TextResolveLimits{};
    limits.maxWork = 5;
    CHECK(errorOf(plain.ToUpper(), limits) == ErrorCode::CapacityExceeded);
    limits.maxWork = 6;
    CHECK(errorOf(plain.ToUpper(), limits) == ErrorCode::None);
}

TEST(TextCase_AllocationFailuresLeaveNothing) {
    SystemAllocator backing;
    test::NFailAllocator failing(backing);
    constexpr uint64 MaxAttempts = 32;
    constexpr StringView Long = "a value that is longer than any inline string storage";
    constexpr StringView LongUpper = "A VALUE THAT IS LONGER THAN ANY INLINE STRING STORAGE";
    bool succeeded = false;
    uint64 failures = 0;
    for (uint64 attempt = 1; attempt <= MaxAttempts && !succeeded; ++attempt) {
        {
            ScopedTextAllocatorOverride scope(failing);
            const Text plain = Text::FromValue(Long);
            REQUIRE(plain.IsValid());
            failing.FailOnAttempt(attempt);
            const Text upper = plain.ToUpper();
            auto resolved = ResolveText(upper, TextContextSnapshot::Source());
            failing.DisableFailure();
            succeeded = upper.IsValid() && resolved;
            if (succeeded) {
                CHECK(resolved.Value().value.View() == LongUpper);
            } else {
                ++failures;
                CHECK(!upper.IsValid() || resolved.Error() == ErrorCode::OutOfMemory);
            }
        }

        CHECK(backing.Stats().liveAllocations == 0);
    }

    CHECK(succeeded && failures > 0);
}

TEST(TextCase_CultureRulesAppendTheResult) {
    SystemAllocator allocator;
    auto turkish = CultureRules::Find(TagOf("tr"));
    auto english = CultureRules::Find(TagOf("en"));
    REQUIRE(turkish && english);
    String out(allocator);
    REQUIRE(out.TryAppend("> "));
    REQUIRE(turkish.Value().TryToUpper("diz", out));
    CHECK(out.View() == StringView("> D\u0130Z"));
    REQUIRE(turkish.Value().TryToLower("I", out));
    CHECK(out.View() == StringView("> D\u0130Z\u0131"));
    // 표기만 바꾼 규칙은 대소문자 규칙을 지킨다.
    REQUIRE(turkish.Value().WithFormatsOf(english.Value()).TryToUpper("i", out));
    REQUIRE(english.Value().WithFormatsOf(turkish.Value()).TryToUpper("i", out));
    CHECK(out.View() == StringView("> D\u0130Z\u0131\u0130I"));
    auto broken = english.Value().TryToUpper(StringView("a\xFF", 2), out);
    CHECK(!broken && broken.Error() == ErrorCode::InvalidArgument);
    CHECK(out.View() == StringView("> D\u0130Z\u0131\u0130I"));
}

} // namespace text_case_tests_file
