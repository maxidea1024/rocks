#include "AnimationTimelineMenuNumber.h"

#include "AnimationTimelineTrackArea.h"
#include "AnimationTimelineView.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <ToolElements/PropertyGrid/PropertyGridConstants.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Numeric/NumericKind.h>
#include <UiFramework/Popups/MenuAnchor.h>

namespace rocks::editor {

namespace animation_timeline_menu_number {

constexpr float BoxWidth = 80.0f;

struct State {
    Delegate<void(double)> onTyped{};
    WeakPtr<AnimationTimelineView> timeline;
    Optional<double> shown{};
};

// digits자리로 보이는 수다.
double RoundTo(double value, int32 digits) noexcept {
    double units = 1.0;
    for (int32 digit = 0; digit < digits; ++digit) {
        units *= 10.0;
    }

    return math::Round(value * units) / units;
}

void Commit(const SharedPtr<State>& state, double value, ui::SpinCommitReason reason) noexcept {
    const bool isEnter = reason == ui::SpinCommitReason::Enter;
    if (!isEnter && reason != ui::SpinCommitReason::FocusLost) {
        return;
    }

    // 알림이 창을 닫을 수 있다.
    const SharedPtr<AnimationTimelineView> timeline = state->timeline.Lock();
    if (!(state->shown == Optional<double>(value))) {
        state->shown = value;
        state->onTyped.ExecuteIfBound(value);
    }

    if (isEnter && timeline && timeline->TrackArea().Menu() != nullptr) {
        timeline->TrackArea().Menu()->Close();
    }
}

} // namespace animation_timeline_menu_number

Result<void> AddAnimationTimelineMenuNumber(ui::MenuBuilder& menu,
                                            const SharedPtr<AnimationTimelineView>& timeline,
                                            const SharedPtr<ui::TextShaper>& shaper,
                                            const ui::Platform& platform, Allocator& allocator,
                                            AnimationTimelineMenuNumber&& number) noexcept {
    using namespace animation_timeline_menu_number;
    auto made = SharedPtr<ui::NumericEntryBox>::TryMake(allocator, allocator, shaper, platform);
    auto state = SharedPtr<State>::TryMake(allocator);
    if (!made || !state) {
        return Result<void>::Failure(!made ? made.Error() : state.Error());
    }

    ui::NumericEntryBox& box = *made.Value();
    // 보이는 글과 값이 같아야 고치지 않은 확정을 가려낼 수 있다.
    const Optional<double> value =
        number.value ? Optional<double>(RoundTo(*number.value, number.digits)) : Optional<double>();
    const bool isWhole = number.digits == 0;
    auto ready = box.Initialize(ui::SmallFontSize, true);
    ready = ready ? box.SetNumericKind(isWhole ? ui::NumericKind::Int32 : ui::NumericKind::Double)
                  : Move(ready);
    ready = ready ? box.SetFractionalDigits(isWhole ? 0 : 1, number.digits) : Move(ready);
    ready = ready ? box.SetValueRange(number.minimum, number.maximum) : Move(ready);
    ready = ready ? box.SetUndeterminedText(Text(ui::PropertyGridMultipleValues)) : Move(ready);
    ready = ready ? box.Spin()->SetMinDesiredWidth(BoxWidth) : Move(ready);
    ready = ready ? box.SetValue(value) : Move(ready);
    if (!ready) {
        return ready;
    }

    box.Spin()->SetSliderEnabled(false);
    box.Spin()->SetWheelEnabled(false);
    box.Spin()->SetRevertTextOnEscape(true);
    state.Value()->onTyped = Move(number.onTyped);
    state.Value()->timeline = WeakPtr<AnimationTimelineView>(timeline);
    state.Value()->shown = box.Value();
    box.SetOnValueCommitted(Delegate<void(double, ui::SpinCommitReason)>::CreateLambda(
        [state = state.Value()](double typed, ui::SpinCommitReason reason) noexcept {
            // 메뉴를 닫으면 이 함수를 가진 칸이 사라진다.
            const SharedPtr<State> kept = state;
            Commit(kept, typed, reason);
        }));
    menu.AddWidget(number.label, SharedPtr<ui::Element>(made.Value()));
    return Result<void>::Success();
}

} // namespace rocks::editor
