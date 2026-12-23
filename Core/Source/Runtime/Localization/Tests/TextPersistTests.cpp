#include <TestSupport/Test.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/Text.h>
#include <Localization/TextAllocatorOverride.h>
#include <Platform/Memory.h>
#include "TextContextTestSupport.h"

// 리플렉션 B9l Text 영속 API 시험이다(Docs/Design/ReflectionExtensions.ko.md 13절):
// TryGetPersistentForm의 세 형태와 Format·숫자 Unsupported, IsIdentical. DeepClone은 문구
// allocator가 프로세스 수명이 되며 없어졌다(Docs/Design/Localization 4.7·4.8절) — 노드를 공유하는
// Clone이 원본보다 오래 산다.
using namespace rocks;
namespace text_persist_tests_file {

namespace {

constexpr TextId GreetingId{0x51, 0x52};
// 조용한 NaN의 비트다(끝자리가 payload).
constexpr uint64 QuietNanBits = 0x7FF8000000000000ull;

void CheckResolves(const Text& text, StringView expected) noexcept {
    auto resolved = ResolveText(text, TextContextSnapshot::Source());
    REQUIRE(resolved);
    CHECK(resolved.Value().value.View() == expected);
}

} // namespace

// 비어 있음·Invariant·Localized는 형태와 내용을 돌려주고 Format·Integer는 Unsupported다(out은
// 그대로 — 조합 문구는 TextHistory.h가 싣는다, TextHistoryTests).
TEST(TextPersist_FormsAndUnsupportedHistories) {
    SystemAllocator allocator;
    {
        ScopedTextAllocatorOverride scope(allocator);
        TextPersistentView view;
        Text empty;
        REQUIRE(empty.TryGetPersistentForm(view));
        CHECK(view.form == TextPersistentForm::Empty && view.source.IsEmpty() &&
              view.id == TextId{} && view.sourceRevision == 0);

        Text invariant = Text::FromValue("plain");
        REQUIRE(invariant.TryGetPersistentForm(view));
        CHECK(view.form == TextPersistentForm::Invariant && view.source == "plain" &&
              view.id == TextId{} && view.sourceRevision == 0);

        auto localized = Text::Localized(GreetingId, 7, "Hello");
        REQUIRE(localized);
        REQUIRE(localized.Value().TryGetPersistentForm(view));
        CHECK(view.form == TextPersistentForm::Localized && view.source == "Hello" &&
              view.id == GreetingId && view.sourceRevision == 7);

        Text number = Text::Integer(-42);
        CheckResolves(number, "-42");
        auto integer = number.TryGetPersistentForm(view);
        CHECK(!integer && integer.Error() == ErrorCode::Unsupported);
        CHECK(view.form == TextPersistentForm::Localized && view.source == "Hello");

        Text pattern = Text::FromValue("count {N}");
        Text formatted = Text::Format(pattern, {{"N", number}});
        REQUIRE(formatted.IsValid());
        auto format = formatted.TryGetPersistentForm(view);
        CHECK(!format && format.Error() == ErrorCode::Unsupported);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// Text::Localized가 거부하는 집합(textId 0·sourceRevision 0)이다. Serialization ReadTextWire·
// WriteTextWire의 거부 집합과의 대조는 ObjectSerialization TextGraph 시험이 한다.
TEST(TextPersist_LocalizedRejectsZeroIdentity) {
    SystemAllocator allocator;
    {
        ScopedTextAllocatorOverride scope(allocator);
        auto noId = Text::Localized(TextId{}, 1, "a");
        CHECK(!noId && noId.Error() == ErrorCode::InvalidArgument);
        auto noRevision = Text::Localized(GreetingId, 0, "a");
        CHECK(!noRevision && noRevision.Error() == ErrorCode::InvalidArgument);
        CHECK(Text::Localized(GreetingId, 1, "a"));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// Clone은 노드를 공유하고 원본을 해제한 뒤에도 형태·해석이 그대로다(DeepClone이 하던 일 — 원래
// allocator와 독립인 수명 — 을 문구 allocator가 대신한다).
TEST(TextPersist_CloneOutlivesOriginal) {
    Text localizedCopy;
    Text formatCopy;
    {
        auto localized = Text::Localized(GreetingId, 3, "Hi");
        REQUIRE(localized);
        localizedCopy = localized.Value().Clone();

        Text pattern = Text::FromValue("{A}-{B}");
        Text shared = Text::FromValue("x");
        Text formatted = Text::Format(pattern, {{"A", shared}, {"B", shared}});
        formatCopy = formatted.Clone();

        Text empty;
        CHECK(!empty.Clone().IsValid());
    }

    TextPersistentView view;
    REQUIRE(localizedCopy.TryGetPersistentForm(view));
    CHECK(view.form == TextPersistentForm::Localized && view.source == "Hi" &&
          view.id == GreetingId && view.sourceRevision == 3);
    CheckResolves(formatCopy, "x-x");
    auto format = formatCopy.TryGetPersistentForm(view);
    CHECK(!format && format.Error() == ErrorCode::Unsupported);
}

// IsIdentical(값 같음 — ChangeNotification CN-D15): 같은 노드는 같고, 형태·원문·ID·revision·
// Format 인자가 다르면 다르며, 한도를 넘으면 다르다로 본다. 할당하지 않는다.
TEST(TextPersist_IsIdenticalComparesHistory) {
    SystemAllocator allocator;
    {
        ScopedTextAllocatorOverride scope(allocator);
        Text empty;
        Text otherEmpty;
        CHECK(empty.IsIdentical(otherEmpty));

        Text plain = Text::FromValue("plain");
        Text plainAgain = Text::FromValue("plain");
        Text other = Text::FromValue("plaiN");
        auto localized = Text::Localized(GreetingId, 7, "plain");
        auto localizedAgain = Text::Localized(GreetingId, 7, "plain");
        auto revised = Text::Localized(GreetingId, 8, "plain");
        auto renamed = Text::Localized(TextId{0x51, 0x53}, 7, "plain");
        REQUIRE(localized && localizedAgain && revised && renamed);
        CHECK(!empty.IsIdentical(plain) && !plain.IsIdentical(empty));
        CHECK(plain.IsIdentical(plain));
        CHECK(plain.IsIdentical(plainAgain));
        CHECK(!plain.IsIdentical(other));
        CHECK(!plain.IsIdentical(localized.Value()));
        CHECK(localized.Value().IsIdentical(localizedAgain.Value()));
        CHECK(!localized.Value().IsIdentical(revised.Value()));
        CHECK(!localized.Value().IsIdentical(renamed.Value()));

        Text shared = plain.Clone();
        CHECK(shared.IsIdentical(plain));

        Text seven = Text::Integer(7);
        Text sevenAgain = Text::Integer(7);
        Text eight = Text::Integer(8);
        Text sevenText = Text::FromValue("7");
        CHECK(seven.IsIdentical(sevenAgain));
        CHECK(!seven.IsIdentical(eight));
        CHECK(!seven.IsIdentical(sevenText));

        Text pattern = Text::FromValue("count {N}");
        Text patternAgain = Text::FromValue("count {N}");
        Text formatted = Text::Format(pattern, {{"N", seven}});
        Text formattedAgain = Text::Format(patternAgain, {{"N", sevenAgain}});
        Text formattedEight = Text::Format(pattern, {{"N", eight}});
        // 인자 이름이 다르면(원문도 그 이름을 쓴다) 다르다.
        Text patternRenamed = Text::FromValue("count {M}");
        Text formattedRenamed = Text::Format(patternRenamed, {{"M", seven}});
        // 숫자로 바로 넘긴 인자는 Number 이력이라(해석이 언어 규칙으로 표기한다) ASCII 고정 표기인
        // Text::Integer 인자와 다르다.
        Text formattedNumber = Text::Format(pattern, {{"N", 7}});
        Text formattedNumberAgain = Text::Format(patternAgain, {{"N", 7}});
        CHECK(formatted.IsIdentical(formattedAgain));
        CHECK(!formatted.IsIdentical(formattedNumber));
        CHECK(formattedNumber.IsIdentical(formattedNumberAgain));
        // 표기가 같은 "7"이라도 숫자 종류가 다르면 다르고, 실수는 비트로 견준다(NaN도 자기와 같다).
        const Text unsignedNumber = Text::Format(pattern, {{"N", uint32{7}}});
        const Text realNumber = Text::Format(pattern, {{"N", 7.0}});
        const Text nan = Text::Format(pattern, {{"N", platform::BitCast<double>(QuietNanBits)}});
        const Text nanAgain =
            Text::Format(pattern, {{"N", platform::BitCast<double>(QuietNanBits)}});
        const Text nanPayload =
            Text::Format(pattern, {{"N", platform::BitCast<double>(QuietNanBits + 1)}});
        CHECK(!formattedNumber.IsIdentical(unsignedNumber));
        CHECK(!formattedNumber.IsIdentical(realNumber));
        CHECK(!unsignedNumber.IsIdentical(realNumber));
        CHECK(nan.IsIdentical(nanAgain));
        CHECK(!nan.IsIdentical(nanPayload));
        CHECK(!formatted.IsIdentical(formattedEight));
        CHECK(!formatted.IsIdentical(formattedRenamed));

        // 깊이 1로는 Format의 패턴(깊이 2)까지 가지 못하고, 작업 1로는 원문 byte를 비교하지 못한다.
        // 64를 넘는 깊이 한도는 다르다다. 같은 노드는 한도와 무관하게 같다.
        TextResolveLimits shallow;
        shallow.maxDepth = 1;
        CHECK(!formatted.IsIdentical(formattedAgain, shallow));
        TextResolveLimits tight;
        tight.maxWork = 1;
        CHECK(!plain.IsIdentical(plainAgain, tight));
        TextResolveLimits invalid;
        invalid.maxDepth = 65;
        CHECK(!plain.IsIdentical(plainAgain, invalid));
        CHECK(plain.IsIdentical(plain, invalid));

        const uint64 allocations = allocator.Stats().totalAllocations;
        CHECK(formatted.IsIdentical(formattedAgain));
        CHECK(allocator.Stats().totalAllocations == allocations);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}
} // namespace text_persist_tests_file
