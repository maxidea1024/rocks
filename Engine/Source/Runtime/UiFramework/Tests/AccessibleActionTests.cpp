#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/ProgressBar.h>
#include <UiFramework/Controls/SegmentedControl.h>
#include <UiFramework/Controls/Slider.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Scrolling/ScrollBar.h>
#include <UiFramework/Scrolling/ScrollView.h>

#include "BasicsBench.h"

// 부품이 내주는 접근성 값과 동작이다(Docs/Design/UiToolkit 53.14.3절): 동작마다 사람이 조작한 것과
// 같은 알림이 오는지, 꺼짐·읽기 전용·숨김에서는 하지 않는지 본다.

namespace rocks::ui::accessible_action_tests {

constexpr float ActionFontSize = 12.0f;

bool Perform(BasicsBench& bench, const SharedPtr<Element>& element, AccessibleAction action,
             const AccessibleArgument& argument = {}) noexcept {
    return bench.app.PerformAccessibleAction(element, action, argument);
}

TEST(UiFramework_AccessibleButtonInvokes) {
    BasicsBench bench;
    auto button = SharedPtr<Button>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(button && bench.Make(button.Value()));
    uint32 clicks = 0;
    button.Value()->SetOnClicked(
        Delegate<void()>::CreateLambda([&clicks]() noexcept { ++clicks; }));
    CHECK(Perform(bench, button.Value(), AccessibleAction::Invoke));
    CHECK(clicks == 1 && button.Value()->ActivatingCause() == FocusCause::Navigation);
    // 받지 않는 동작, 꺼짐, 입력을 받지 않음, 숨김, 트리 밖은 하지 않는다.
    CHECK(!Perform(bench, button.Value(), AccessibleAction::Toggle));
    button.Value()->SetEnabled(false);
    CHECK(!Perform(bench, button.Value(), AccessibleAction::Invoke));
    button.Value()->SetEnabled(true);
    bench.host->SetVisibility(Visibility::HitTestInvisible);
    CHECK(!Perform(bench, button.Value(), AccessibleAction::Invoke));
    bench.host->SetVisibility(Visibility::Hidden);
    CHECK(!Perform(bench, button.Value(), AccessibleAction::Invoke));
    bench.host->SetVisibility(Visibility::Visible);
    REQUIRE(bench.host->RemoveChild(*button.Value()));
    CHECK(!Perform(bench, button.Value(), AccessibleAction::Invoke));
    CHECK(!Perform(bench, {}, AccessibleAction::Invoke));
    CHECK(clicks == 1);
}

// 콜백이 자기 버튼을 떼도 안전하다.
TEST(UiFramework_AccessibleInvokeMayRemoveTheButton) {
    BasicsBench bench;
    auto button = SharedPtr<Button>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(button && bench.Make(button.Value()));
    WeakPtr<Element> weak{SharedPtr<Element>(button.Value())};
    Button* raw = button.Value().Get();
    raw->SetOnClicked(Delegate<void()>::CreateLambda(
        [&bench, raw]() noexcept { (void)bench.host->RemoveChild(*raw); }));
    button = Result<SharedPtr<Button>>::Success({});
    CHECK(Perform(bench, weak.Lock(), AccessibleAction::Invoke));
    CHECK(!weak.Lock());
}

TEST(UiFramework_AccessibleFocusAndCheck) {
    BasicsBench bench;
    auto check = SharedPtr<CheckBox>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(check && bench.Make(check.Value()));
    uint32 changes = 0;
    check.Value()->SetOnChanged(
        Delegate<void(CheckState)>::CreateLambda([&changes](CheckState) noexcept { ++changes; }));
    CHECK(Perform(bench, check.Value(), AccessibleAction::Focus));
    CHECK(bench.app.GetFocus(0).Get() == check.Value().Get());
    CHECK(bench.app.GetFocusCause(0) == FocusCause::Navigation);
    CHECK(!Perform(bench, check.Value(), AccessibleAction::Invoke));
    CHECK(Perform(bench, check.Value(), AccessibleAction::Toggle));
    CHECK(changes == 1 && check.Value()->GetState() == CheckState::Checked);
    CHECK(check.Value()->GetAccessibleState().checked ==
          Optional<AccessibleCheck>(AccessibleCheck::Checked));
    check.Value()->SetFocusable(false);
    CHECK(!Perform(bench, check.Value(), AccessibleAction::Focus));
}

// 라디오 칸은 Select, 여럿 고름은 Toggle이다. 이미 고른 라디오는 알림 없이 참이다.
TEST(UiFramework_AccessibleSegmentsSelect) {
    BasicsBench bench;
    bench.shaper = MakeShaper(bench.allocator);
    auto control =
        SharedPtr<SegmentedControl>::TryMake(bench.allocator, bench.allocator, bench.shaper);
    REQUIRE(bench.shaper && control);
    const SegmentOption options[] = {{.value = 1, .text = Text::FromValue("A")},
                                     {.value = 2, .text = Text::FromValue("B")}};
    REQUIRE(control.Value()->Initialize({.options = options, .fontSize = ActionFontSize}));
    REQUIRE(bench.Make(control.Value()));
    uint32 changes = 0;
    control.Value()->SetOnValueChanged(
        SegmentedControl::ValueHandler::CreateLambda([&changes](uint64) noexcept { ++changes; }));
    CHECK(control.Value()->GetAccessibleState().multiSelect == Optional<bool>(false));
    auto tree = bench.app.AccessibleTree();
    REQUIRE(tree);
    SharedPtr<Element> radios[2];
    usize count = 0;
    for (const AccessibleNode& node : tree.Value()) {
        if (node.role == AccessibleRole::RadioButton && count < 2) {
            CHECK(node.state.selected == Optional<bool>(count == 0));
            radios[count++] = node.native.Lock();
        }
    }

    REQUIRE(count == 2);
    CHECK(Perform(bench, radios[0], AccessibleAction::Select));
    CHECK(changes == 0);
    CHECK(Perform(bench, radios[1], AccessibleAction::Select));
    CHECK(changes == 1 && *control.Value()->Value() == 2);
    CHECK(!Perform(bench, radios[0], AccessibleAction::Toggle));
}

// 메뉴를 여는 버튼은 Expand·Collapse를 받고, 이미 그 상태면 아무 일 없이 참이다. 생성기가 없으면
// 버튼이다.
TEST(UiFramework_AccessibleMenuAnchorExpands) {
    BasicsBench bench;
    auto anchor = SharedPtr<MenuAnchor>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(anchor && bench.Make(anchor.Value()));
    CHECK(anchor.Value()->GetAccessibleActions() == AccessibleActions(AccessibleAction::Invoke));
    CHECK(!anchor.Value()->GetAccessibleState().expanded);
    anchor.Value()->SetMenuFactory(MenuAnchor::MenuFactory::CreateLambda([&bench]() noexcept {
        auto menu = SharedPtr<Frame>::TryMake(bench.allocator, bench.allocator);
        return menu ? Result<SharedPtr<Element>>::Success(menu.Value())
                    : Result<SharedPtr<Element>>::Failure(menu.Error());
    }));
    uint32 notices = 0;
    anchor.Value()->SetOnOpenChanged(
        Delegate<void(bool)>::CreateLambda([&notices](bool) noexcept { ++notices; }));
    CHECK(!Perform(bench, anchor.Value(), AccessibleAction::Invoke));
    CHECK(Perform(bench, anchor.Value(), AccessibleAction::Collapse) && notices == 0);
    CHECK(Perform(bench, anchor.Value(), AccessibleAction::Expand));
    CHECK(anchor.Value()->IsOpen() && notices == 1);
    CHECK(anchor.Value()->GetAccessibleState().expanded == Optional<bool>(true));
    CHECK(Perform(bench, anchor.Value(), AccessibleAction::Expand) && notices == 1);
    CHECK(Perform(bench, anchor.Value(), AccessibleAction::Collapse));
    CHECK(!anchor.Value()->IsOpen() && notices == 2);
}

TEST(UiFramework_AccessibleSliderSetsNumber) {
    BasicsBench bench;
    auto slider = SharedPtr<Slider>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(slider && slider.Value()->SetRange(10, 20) && slider.Value()->SetStep(2));
    REQUIRE(slider.Value()->SetValue(12) && bench.Make(slider.Value()));
    uint32 changes = 0;
    slider.Value()->SetOnChanged(
        Delegate<void(float)>::CreateLambda([&changes](float) noexcept { ++changes; }));
    AccessibleValue value(bench.allocator);
    REQUIRE(slider.Value()->GetAccessibleValue(value));
    CHECK(value.kind == AccessibleValueKind::Number && !value.readOnly);
    CHECK(value.number == 12 && value.minimum == 10 && value.maximum == 20 && value.step == 2);
    CHECK(Perform(bench, slider.Value(), AccessibleAction::SetNumber, {.number = 15}));
    CHECK(slider.Value()->GetValue() == 15 && changes == 1);
    // 범위 밖은 끝으로 맞춘다.
    CHECK(Perform(bench, slider.Value(), AccessibleAction::SetNumber, {.number = 1e300}));
    CHECK(slider.Value()->GetValue() == 20 && changes == 2);
    const double invalid = platform::PlatformMath::Infinity<double>();
    CHECK(!Perform(bench, slider.Value(), AccessibleAction::SetNumber, {.number = invalid}));
    slider.Value()->SetLocked(true);
    CHECK(!Perform(bench, slider.Value(), AccessibleAction::SetNumber, {.number = 11}));
    AccessibleValue locked(bench.allocator);
    REQUIRE(slider.Value()->GetAccessibleValue(locked));
    CHECK(locked.readOnly && slider.Value()->GetValue() == 20 && changes == 2);
}

TEST(UiFramework_AccessibleScrollBarUsesPercent) {
    BasicsBench bench;
    auto bar = SharedPtr<ScrollBar>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(bar && bar.Value()->SetState(0.25f, 0.5f) && bench.Make(bar.Value()));
    uint32 scrolls = 0;
    bar.Value()->SetOnScrolled(
        Delegate<void(float)>::CreateLambda([&scrolls](float) noexcept { ++scrolls; }));
    AccessibleValue value(bench.allocator);
    REQUIRE(bar.Value()->GetAccessibleValue(value));
    CHECK(value.number == 50 && value.maximum == 100 && !value.readOnly);
    CHECK(Perform(bench, bar.Value(), AccessibleAction::SetNumber, {.number = 100}));
    CHECK(bar.Value()->Offset() == 0.5f && scrolls == 1);
    // 넘치지 않으면 움직일 것이 없다.
    REQUIRE(bar.Value()->SetState(0, 1));
    CHECK(!Perform(bench, bar.Value(), AccessibleAction::SetNumber, {.number = 10}));
}

TEST(UiFramework_AccessibleProgressIsReadOnly) {
    BasicsBench bench;
    auto bar = SharedPtr<ProgressBar>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(bar && bar.Value()->SetValue(0.5f) && bench.Make(bar.Value()));
    AccessibleValue value(bench.allocator);
    REQUIRE(bar.Value()->GetAccessibleValue(value));
    CHECK(value.kind == AccessibleValueKind::Number && value.readOnly && value.number == 0.5);
    CHECK(!Perform(bench, bar.Value(), AccessibleAction::SetNumber, {.number = 1}));
    bar.Value()->SetMarquee(true);
    AccessibleValue unknown(bench.allocator);
    REQUIRE(bar.Value()->GetAccessibleValue(unknown));
    CHECK(unknown.kind == AccessibleValueKind::None);
}

// 숫자 칸은 글자로 넣고 Enter를 친 것과 같이 확정한다. 안쪽 편집기는 글자 모드에서만 트리에 있다.
TEST(UiFramework_AccessibleSpinBoxCommits) {
    BasicsBench bench;
    bench.shaper = MakeShaper(bench.allocator);
    auto spin =
        SharedPtr<SpinBox>::TryMake(bench.allocator, bench.allocator, bench.shaper, Platform{});
    REQUIRE(bench.shaper && spin && spin.Value()->Initialize(ActionFontSize));
    REQUIRE(spin.Value()->SetValueRange(0.0, 10.0) && spin.Value()->SetDelta(0.5));
    REQUIRE(spin.Value()->SetAccessibility(Text::FromValue("Width"), {}, AccessibleBehavior::Custom,
                                           AccessibleBehavior::Auto, true));
    REQUIRE(bench.Make(spin.Value()));
    uint32 commits = 0;
    spin.Value()->SetOnCommitted(Delegate<void(double, SpinCommitReason)>::CreateLambda(
        [&commits](double, SpinCommitReason reason) noexcept {
            commits += reason == SpinCommitReason::Enter ? 1u : 0u;
        }));
    const auto edits = [&bench]() noexcept {
        auto tree = bench.app.AccessibleTree();
        usize count = 0;
        for (usize i = 0; tree && i < tree.Value().Size(); ++i) {
            const AccessibleNode& node = tree.Value()[i];
            if (node.role == AccessibleRole::TextEdit) {
                // 숫자 칸의 이름을 이어받는다.
                count += node.name.View() == "Width" ? 1u : 100u;
            }
        }

        return count;
    };
    AccessibleValue value(bench.allocator);
    REQUIRE(spin.Value()->GetAccessibleValue(value));
    CHECK(value.minimum == 0 && value.maximum == 10 && value.step == 0.5);
    CHECK(edits() == 0);
    CHECK(Perform(bench, spin.Value(), AccessibleAction::SetNumber, {.number = 40}));
    CHECK(spin.Value()->Value() == 10 && commits == 1);
    // 초점을 받으면 다음 프레임에 글자 모드가 된다.
    CHECK(Perform(bench, spin.Value(), AccessibleAction::Focus));
    REQUIRE(bench.Frame());
    REQUIRE(spin.Value()->IsEditing());
    CHECK(edits() == 1);
    CHECK(Perform(bench, spin.Value(), AccessibleAction::SetNumber, {.number = 3}));
    CHECK(spin.Value()->Value() == 3 && commits == 2);
    CHECK(spin.Value()->Editor()->GetText() == "3.0");
}

// 글자 넣기는 전체를 골라 친 것과 같다: 변경을 알리고, 초점이 없으면 확정도 알리고, 되돌릴 수
// 있다.
TEST(UiFramework_AccessibleEditableTextSetsText) {
    BasicsBench bench;
    bench.shaper = MakeShaper(bench.allocator);
    auto editor = SharedPtr<EditableText>::TryMake(bench.allocator, bench.allocator, bench.shaper,
                                                   Platform{}, false);
    REQUIRE(bench.shaper && editor && editor.Value()->Initialize("old", ActionFontSize));
    REQUIRE(bench.Make(editor.Value()));
    uint32 changes = 0;
    uint32 commits = 0;
    editor.Value()->SetOnTextChanged(
        Delegate<void(StringView)>::CreateLambda([&changes](StringView) noexcept { ++changes; }));
    editor.Value()->SetOnTextCommitted(Delegate<void(StringView, TextCommitReason)>::CreateLambda(
        [&commits](StringView, TextCommitReason reason) noexcept {
            commits += reason == TextCommitReason::FocusLost ? 1u : 100u;
        }));
    AccessibleValue value(bench.allocator);
    REQUIRE(editor.Value()->GetAccessibleValue(value));
    CHECK(value.kind == AccessibleValueKind::Text && value.text.View() == "old");
    // 한 줄 칸이라 줄바꿈은 공백이 된다.
    CHECK(Perform(bench, editor.Value(), AccessibleAction::SetText, {.text = "a\r\nb"}));
    CHECK(editor.Value()->GetText() == "a b" && changes == 1 && commits == 1);
    // 같은 글자면 알리지 않는다.
    CHECK(Perform(bench, editor.Value(), AccessibleAction::SetText, {.text = "a b"}));
    CHECK(changes == 1 && commits == 1);
    // 초점이 있으면 확정은 사용자가 한다. 빈 글자도 넣을 수 있다.
    CHECK(Perform(bench, editor.Value(), AccessibleAction::Focus));
    CHECK(Perform(bench, editor.Value(), AccessibleAction::SetText, {.text = ""}));
    CHECK(editor.Value()->GetText().IsEmpty() && changes == 2 && commits == 1);
    const auto undo = input::InputEvent::KeyDown(input::Key::Z);
    (void)editor.Value()->SendKey(0, undo, {.key = input::Key::Z, .control = true});
    CHECK(editor.Value()->GetText() == "a b");
    editor.Value()->SetReadOnly(true);
    CHECK(!Perform(bench, editor.Value(), AccessibleAction::SetText, {.text = "no"}));
    CHECK(editor.Value()->GetText() == "a b");
}

TEST(UiFramework_AccessiblePasswordHidesText) {
    BasicsBench bench;
    bench.shaper = MakeShaper(bench.allocator);
    auto editor = SharedPtr<EditableText>::TryMake(bench.allocator, bench.allocator, bench.shaper,
                                                   Platform{}, false);
    REQUIRE(bench.shaper && editor && editor.Value()->Initialize("secret", ActionFontSize));
    REQUIRE(editor.Value()->SetPassword(true) && bench.Make(editor.Value()));
    AccessibleValue value(bench.allocator);
    REQUIRE(editor.Value()->GetAccessibleValue(value));
    CHECK(value.kind == AccessibleValueKind::Text && value.password && value.text.IsEmpty());
}

// 스크롤 밖 요소를 보이게 한다. 꺼진 요소도 한다. 스크롤하는 조상이 없으면 거짓이다.
TEST(UiFramework_AccessibleScrollIntoView) {
    BasicsBench bench;
    auto view = SharedPtr<ScrollView>::TryMake(bench.allocator, bench.allocator);
    auto stack = SharedPtr<VerticalStack>::TryMake(bench.allocator, bench.allocator);
    auto top = SharedPtr<Button>::TryMake(bench.allocator, bench.allocator);
    auto bottom = SharedPtr<Button>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(view && stack && top && bottom);
    top.Value()->SetDesiredSize({20, 300});
    bottom.Value()->SetDesiredSize({20, 30});
    REQUIRE(stack.Value()->TryAddSlot(top.Value(), {}));
    REQUIRE(stack.Value()->TryAddSlot(bottom.Value(), {}));
    REQUIRE(view.Value()->TryAddChild(stack.Value()) && bench.Make(view.Value()));
    CHECK(view.Value()->GetScrollOffset() == 0);
    bottom.Value()->SetEnabled(false);
    CHECK(Perform(bench, bottom.Value(), AccessibleAction::ScrollIntoView));
    REQUIRE(bench.Frame());
    CHECK(view.Value()->GetScrollOffset() == view.Value()->GetMaxScrollOffset());
    CHECK(!Perform(bench, view.Value(), AccessibleAction::ScrollIntoView));
}

} // namespace rocks::ui::accessible_action_tests
