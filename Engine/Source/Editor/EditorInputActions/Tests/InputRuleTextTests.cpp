#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/InputRuleText.h"

#include <Core/Memory/SystemAllocator.h>
#include <Localization/TextContext.h>
#include <TestSupport/Test.h>

// 액션의 트리거·모디파이어 요약 시험이다(Docs/Design/InputActions 9.4절 9).
using namespace rocks;
using input::InputModifier;
using input::InputModifierKind;
using input::InputTrigger;
using input::InputTriggerType;

namespace input_rule_text_tests_file {

namespace {

bool Shows(const Result<Text>& summary, StringView expected) noexcept {
    if (!summary) {
        return false;
    }

    auto shown = ResolveText(summary.Value(), TextContextSnapshot::Source());
    return shown && shown.Value().value.View() == expected;
}

InputTrigger Trigger(InputTriggerType type) noexcept {
    InputTrigger trigger;
    trigger.type = type;
    return trigger;
}

} // namespace

// 종류마다 제 시간과 횟수를 적고, 여럿은 쉼표로 잇는다. 비면 글이 없다.
TEST(InputRuleText_SummarizesTriggers) {
    const auto none = editor::SummarizeInputTriggers({});
    CHECK(none && none.Value().IsEmpty());

    InputTrigger list[] = {Trigger(InputTriggerType::Hold), Trigger(InputTriggerType::Released)};
    list[0].holdTime = 0.5f;
    CHECK(Shows(editor::SummarizeInputTriggers(list), "Hold (0.5 s), Released"));

    InputTrigger one[] = {Trigger(InputTriggerType::HoldAndRelease)};
    one[0].holdTime = 9;
    one[0].holdAndReleaseTime = 0.25f;
    CHECK(Shows(editor::SummarizeInputTriggers(one), "Hold and Release (0.25 s)"));
    one[0] = Trigger(InputTriggerType::Tap);
    one[0].tapReleaseTime = 0.2f;
    CHECK(Shows(editor::SummarizeInputTriggers(one), "Tap (0.2 s)"));
    one[0] = Trigger(InputTriggerType::Pulse);
    one[0].pulseInterval = 2;
    CHECK(Shows(editor::SummarizeInputTriggers(one), "Pulse (2 s)"));
    one[0] = Trigger(InputTriggerType::RepeatedTap);
    one[0].tapCount = 3;
    one[0].tapReleaseTime = 0.5f;
    CHECK(Shows(editor::SummarizeInputTriggers(one), "Repeated Tap (3 taps, 0.5 s)"));
}

// 모디파이어는 종류 이름만 적는다. 모르는 값은 번호다.
TEST(InputRuleText_SummarizesModifiers) {
    SystemAllocator allocator;
    InputModifier list[] = {InputModifier(allocator), InputModifier(allocator)};
    list[0].kind = InputModifierKind::Negate;
    list[1].kind = static_cast<InputModifierKind>(200);
    CHECK(Shows(editor::SummarizeInputModifiers(list), "Negate, 200"));
}

// 여덟 개까지는 모두 적고, 넘으면 나머지는 수만 적는다.
TEST(InputRuleText_CountsTheRest) {
    InputTrigger list[9];
    for (InputTrigger& trigger : list) {
        trigger.type = InputTriggerType::Down;
    }

    CHECK(Shows(editor::SummarizeInputTriggers(Span<const InputTrigger>(list, 8)),
                "Down, Down, Down, Down, Down, Down, Down, Down"));
    CHECK(Shows(editor::SummarizeInputTriggers(list),
                "Down, Down, Down, Down, Down, Down, Down, Down, and 1 more"));
}

} // namespace input_rule_text_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
