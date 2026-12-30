#include "AnimationCells.h"

#include "AnimationCellParts.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <ToolElements/PropertyGrid/PropertyGridConstants.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Popups/ToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace animation_cells {

using ElementResult = AnimationCells::ElementResult;

constexpr Vec2 IconSize{14.0f, 14.0f};
constexpr float IconGap = 4.0f;

ElementResult MakeToolTipElement(Allocator& allocator, const SharedPtr<ui::TextShaper>& shaper,
                                 const ui::Element& target, const Text& text) noexcept {
    auto label =
        ui::MakePlainLabel(allocator, shaper, ui::BlankIfEmpty(text), ui::ToolTipTextSize(target));
    auto tip = SharedPtr<ui::ToolTip>::TryMake(allocator, allocator);
    if (!label || !tip) {
        return ElementResult::Failure(!label ? label.Error() : tip.Error());
    }

    auto made = tip.Value()->Construct({.text = label.Value()});
    return made ? ElementResult::Success(Move(tip.Value())) : ElementResult::Failure(made.Error());
}

// ---- 칸의 상태 ----
//
// 목록이 상태를 쥐고, 상태는 요소를 약하게 가리킨다. 요소의 처리기도 상태를 약하게 잡으므로 목록을
// 비우면 남은 요소는 아무 일도 하지 않는다.

struct NumberState {
    AnimationNumberCell cell;
    WeakPtr<ui::NumericEntryBox> box;
    // 마지막으로 보인 값이다.
    Optional<double> shown{};
    DragSteps steps{};
    bool hasShown = false;
    bool showsMixed = false;
    // 값이 없는 칸에 친 글이 확정되는 중이다.
    bool isTyped = false;

    bool IsMixed(const Optional<double>& value) const noexcept {
        return !value && cell.mixed.IsBound() && cell.mixed.Execute();
    }

    Optional<double> Read() const noexcept {
        Optional<double> value = cell.read.Execute();
        if (value && !math::IsFinite(*value)) {
            value.Reset();
        }

        return value;
    }

    // reverts면 칸에 남은 글을 버리고 다시 보인다.
    void Show(bool reverts) noexcept {
        const SharedPtr<ui::NumericEntryBox> entry = box.Lock();
        if (!entry) {
            return;
        }

        const Optional<double> value = cell.read.Execute();
        const bool isMixed = IsMixed(value);
        entry->SetEnabled((value.HasValue() || isMixed) && IsEnabled(cell.enabled));
        const Optional<double> next = Read();
        if (cell.slider.IsBound()) {
            const Optional<InspectorSliderRange> range = cell.slider.Execute();
            WarnNotShown(range ? entry->SetSliderRange(range->low, range->high)
                               : entry->SetSliderRange({}, {}));
        }

        // 칸의 수는 치거나 끄는 동안 에셋과 다르다. 에셋의 값이 그대로면 건드리지 않는다.
        if (hasShown && !reverts && shown == next && showsMixed == isMixed) {
            return;
        }

        if (showsMixed != isMixed) {
            WarnNotShown(entry->SetUndeterminedText(isMixed ? Text(ui::PropertyGridMultipleValues)
                                                            : ui::BlankIfEmpty(Text())));
        }

        hasShown = true;
        showsMixed = isMixed;
        isTyped = false;
        shown = next;
        auto done = entry->SetValue(next);
        WarnNotShown(done ? entry->RevertText() : Move(done));
    }

    // 끄는 중의 값이다. 칸이 이미 보이는 수이므로 다시 넣지 않는다.
    void Change(double value) noexcept {
        const Optional<double> now = Read();
        if (now && IsEnabled(cell.enabled) && !IsSame(*now, value)) {
            cell.write.ExecuteIfBound(value);
            shown = Read();
        }
    }

    void Commit(double value, ui::SpinCommitReason reason) noexcept {
        // 보일 수 없는 값이면 칸이 비어 있다. 칸을 떠나며 오는 확정은 그 전에 보이던 수다.
        const Optional<double> now = Read();
        const bool isStale = !now && !isTyped && reason == ui::SpinCommitReason::FocusLost;
        if (!isStale && IsEnabled(cell.enabled) && (!now || !IsSame(*now, value))) {
            cell.write.ExecuteIfBound(value);
        }

        Show(true);
    }
};

struct CheckCellState {
    AnimationCheckCell cell;
    WeakPtr<ui::CheckBox> box;

    void Show() noexcept {
        const SharedPtr<ui::CheckBox> check = box.Lock();
        if (!check) {
            return;
        }

        const Optional<bool> value = cell.read.Execute();
        const bool isMixed = !value && IsMixed(cell.mixed);
        check->SetEnabled((value || isMixed) && IsEnabled(cell.enabled));
        WarnNotShown(check->SetState(isMixed           ? ui::CheckState::Indeterminate
                                     : value && *value ? ui::CheckState::Checked
                                                       : ui::CheckState::Unchecked));
    }

    void Change(bool value) noexcept {
        if (!(cell.read.Execute() == Optional<bool>(value))) {
            cell.write.ExecuteIfBound(value);
        }

        Show();
    }
};

struct ChoiceState {
    AnimationChoiceCell cell;
    WeakPtr<ui::TextComboBox> box;
    Array<Text> labels;
    // 고른 것을 맞추는 중이다. 이때의 알림은 사용자가 고른 것이 아니다.
    bool isShowing = false;

    explicit ChoiceState(Allocator& allocator) noexcept : labels(allocator) {
    }

    int32 Selected() const noexcept {
        const Optional<uint32> value = cell.read.Execute();
        return value && *value < labels.Size() ? static_cast<int32>(*value) : -1;
    }

    void Show() noexcept {
        const SharedPtr<ui::TextComboBox> combo = box.Lock();
        if (!combo) {
            return;
        }

        combo->SetEnabled(IsEnabled(cell.enabled));
        const int32 selected = Selected();
        if (selected != combo->SelectedIndex()) {
            isShowing = true;
            WarnNotShown(combo->Select(selected));
            isShowing = false;
        }
    }

    void Choose(int32 index) noexcept {
        if (isShowing || index < 0 || index == Selected()) {
            return;
        }

        cell.write.ExecuteIfBound(static_cast<uint32>(index));
        Show();
    }
};

struct TextState {
    Delegate<Text()> text;
    SharedPtr<ui::TextShaper> shaper;
    float fontSize = 0.0f;
    WeakPtr<ui::TextLabel> label;

    void Show() noexcept {
        if (const SharedPtr<ui::TextLabel> shown = label.Lock()) {
            WarnNotShown(
                ui::BindPlainLabel(*shown, shaper, ui::BlankIfEmpty(text.Execute()), fontSize));
        }
    }
};

struct ButtonState {
    AnimationButtonCell cell;
    TextState text;
    WeakPtr<ui::Button> button;

    void Show() noexcept {
        const SharedPtr<ui::Button> shown = button.Lock();
        if (!shown) {
            return;
        }

        shown->SetEnabled(IsEnabled(cell.enabled));
        if (text.text.IsBound()) {
            text.Show();
        }
    }
};

template <class State>
Delegate<void()> MakeRefresh(const SharedPtr<State>& state) noexcept {
    return Delegate<void()>::CreateLambda([state]() noexcept { state->Show(); });
}

Result<SharedPtr<ui::TextLabel>> MakeLabel(Allocator& allocator,
                                           const InspectorRowUi& ui) noexcept {
    auto label = ui::MakePlainLabel(allocator, ui.shaper, ui::BlankIfEmpty(Text()), ui.fontSize);
    if (label) {
        if (auto shortened = ui::EnableEllipsis(*label.Value(), allocator, ui.shaper, ui.fontSize);
            !shortened) {
            return Result<SharedPtr<ui::TextLabel>>::Failure(shortened.Error());
        }
    }

    return label;
}

// 단추 안의 그림과 글이다.
ElementResult MakeButtonContent(Allocator& allocator, const Optional<ui::VectorImageKey>& icon,
                                const SharedPtr<ui::TextLabel>& label) noexcept {
    if (!icon) {
        return ElementResult::Success(label);
    }

    auto image = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    if (!image) {
        return ElementResult::Failure(image.Error());
    }

    image.Value()->SetDesiredSize(IconSize);
    if (auto drawn = image.Value()->SetStyleBrush(
            ui::StyleBrush::Svg(*icon, IconSize, ui::ThemeSlot::Foreground));
        !drawn) {
        return ElementResult::Failure(drawn.Error());
    }

    if (!label) {
        image.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
        return ElementResult::Success(Move(image.Value()));
    }

    auto line =
        SharedPtr<ui::StackPanel>::TryMake(allocator, allocator, ui::StackDirection::Horizontal);
    if (!line) {
        return ElementResult::Failure(line.Error());
    }

    auto placed =
        line.Value()->TryAddSlot(image.Value(), {.alignment = ui::StackAlignment::Center});
    if (placed) {
        placed = line.Value()->TryAddSlot(
            label, {.before = IconGap, .alignment = ui::StackAlignment::Center});
    }

    line.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    return placed ? ElementResult::Success(Move(line.Value()))
                  : ElementResult::Failure(placed.Error());
}

} // namespace animation_cells

AnimationCells::AnimationCells(Allocator& allocator) noexcept
    : allocator_(allocator), entries_(allocator) {
}

AnimationCells::~AnimationCells() noexcept = default;

Result<void> AnimationCells::Follow(const SharedPtr<ui::Element>& element,
                                    Delegate<void()>&& refresh,
                                    Delegate<void()>&& release) noexcept {
    // 사라진 칸을 여기서 뺀다. 화면을 다시 지을 때마다 불리므로 쌓이지 않는다.
    for (usize index = entries_.Size(); index-- > 0;) {
        if (entries_[index].element.IsExpired()) {
            (void)entries_.TryRemoveAt(index);
        }
    }

    refresh.ExecuteIfBound();
    return entries_.TryPushBack(
        {.element = element, .refresh = Move(refresh), .release = Move(release)});
}

void AnimationCells::Refresh() noexcept {
    for (const Entry& entry : entries_) {
        if (const SharedPtr<ui::Element> element = entry.element.Lock()) {
            entry.refresh.ExecuteIfBound();
        }
    }
}

void AnimationCells::Clear() noexcept {
    // release가 이 목록을 다시 볼 수 있어 먼저 비운다.
    const Array<Entry> cleared = Move(entries_);
    for (const Entry& entry : cleared) {
        if (const SharedPtr<ui::Element> element = entry.element.Lock()) {
            entry.release.ExecuteIfBound();
        }
    }
}

AnimationCells::ElementResult AnimationCells::MakeNumber(Allocator& allocator,
                                                         const InspectorRowUi& ui,
                                                         AnimationNumberCell&& cell) noexcept {
    using namespace animation_cells;
    auto state = SharedPtr<NumberState>::TryMake(allocator_);
    auto box =
        SharedPtr<ui::NumericEntryBox>::TryMake(allocator, allocator, ui.shaper, ui.platform);
    if (!state || !box) {
        return ElementResult::Failure(!state ? state.Error() : box.Error());
    }

    ui::NumericEntryBox& entry = *box.Value();
    auto ready = entry.Initialize(ui.fontSize, true);
    if (ready) {
        ready =
            entry.SetNumericKind(cell.isInteger ? ui::NumericKind::Int32 : ui::NumericKind::Double);
    }

    if (ready) {
        ready = entry.SetFractionalDigits(0, cell.isInteger ? 0 : NumberDigits);
    }

    // 숫자 칸의 처음 범위는 0–100이다. 범위가 없는 값을 끌거나 화살표로 바꿀 때 잘리지 않게 없앤다.
    if (ready && !cell.slider.IsBound()) {
        ready = entry.SetSliderRange({}, {});
    }

    if (ready && cell.minimum) {
        ready = entry.SetValueRange(cell.minimum, {});
    }

    // 값이 없는 것은 여러 값이 섞인 것("---")이 아니라 보일 수 없는 것이다.
    if (ready) {
        ready = entry.SetUndeterminedText(ui::BlankIfEmpty(Text()));
    }

    if (ready && cell.toolTip.IsBound()) {
        ready = SetToolTip(entry, allocator, ui, Move(cell.toolTip));
    }

    if (!ready) {
        return ElementResult::Failure(ready.Error());
    }

    const WeakPtr<NumberState> weak = state.Value();
    // 끌기를 취소해도 확정이 처음 값으로 온다. 값이 그대로라 쓰지 않는다.
    entry.SetOnValueCommitted(Delegate<void(double, ui::SpinCommitReason)>::CreateLambda(
        [weak](double value, ui::SpinCommitReason reason) noexcept {
            if (const SharedPtr<NumberState> self = weak.Lock()) {
                self->Commit(value, reason);
            }
        }));
    // 처리하지 않는다. 읽은 값은 위의 확정으로 온다.
    entry.SetOnUndeterminedCommitted(Delegate<bool(StringView, ui::SpinCommitReason)>::CreateLambda(
        [weak](StringView, ui::SpinCommitReason) noexcept {
            if (const SharedPtr<NumberState> self = weak.Lock()) {
                self->isTyped = self->IsMixed(self->Read());
            }

            return false;
        }));
    if (cell.isLive) {
        entry.SetOnValueChanged(Delegate<void(double)>::CreateLambda([weak](double value) noexcept {
            if (const SharedPtr<NumberState> self = weak.Lock()) {
                self->Change(value);
            }
        }));
        entry.SetOnDragBegin(Delegate<void()>::CreateLambda([weak]() noexcept {
            if (const SharedPtr<NumberState> self = weak.Lock()) {
                self->steps.Begin(self->cell.drag);
            }
        }));
        entry.SetOnDragEnd(Delegate<void(double)>::CreateLambda([weak](double) noexcept {
            if (const SharedPtr<NumberState> self = weak.Lock()) {
                self->steps.End(self->cell.drag);
            }
        }));
        entry.Spin()->SetOnDragCanceled(Delegate<void()>::CreateLambda([weak]() noexcept {
            if (const SharedPtr<NumberState> self = weak.Lock()) {
                self->steps.isCanceled = true;
            }
        }));
    }

    state.Value()->cell = Move(cell);
    state.Value()->box = box.Value();
    auto followed = Follow(
        box.Value(),
        Delegate<void()>::CreateLambda([state = state.Value()]() noexcept { state->Show(false); }));
    return followed ? ElementResult::Success(Move(box.Value()))
                    : ElementResult::Failure(followed.Error());
}

AnimationCells::ElementResult AnimationCells::MakeCheck(Allocator& allocator,
                                                        const InspectorRowUi& ui,
                                                        AnimationCheckCell&& cell) noexcept {
    using namespace animation_cells;
    (void)ui;
    auto state = SharedPtr<CheckCellState>::TryMake(allocator_);
    auto box = SharedPtr<ui::CheckBox>::TryMake(allocator, allocator);
    auto line =
        SharedPtr<ui::StackPanel>::TryMake(allocator, allocator, ui::StackDirection::Horizontal);
    if (!state || !box || !line) {
        return ElementResult::Failure(ErrorCode::OutOfMemory);
    }

    state.Value()->cell = Move(cell);
    state.Value()->box = box.Value();
    box.Value()->SetOnChanged(Delegate<void(ui::CheckState)>::CreateLambda(
        [weak = WeakPtr<CheckCellState>(state.Value())](ui::CheckState value) noexcept {
            if (const SharedPtr<CheckCellState> self = weak.Lock()) {
                self->Change(value == ui::CheckState::Checked);
            }
        }));
    // 칸의 폭을 다 쓰면 빈 곳을 눌러도 바뀐다.
    auto made = line.Value()->TryAddSlot(box.Value(), {.alignment = ui::StackAlignment::Center});
    if (made) {
        made = Follow(line.Value(), MakeRefresh(state.Value()));
    }

    return made ? ElementResult::Success(Move(line.Value())) : ElementResult::Failure(made.Error());
}

AnimationCells::ElementResult AnimationCells::MakeChoice(Allocator& allocator,
                                                         const InspectorRowUi& ui,
                                                         AnimationChoiceCell&& cell) noexcept {
    using namespace animation_cells;
    auto state = SharedPtr<ChoiceState>::TryMake(allocator_, allocator_);
    auto box = SharedPtr<ui::TextComboBox>::TryMake(allocator, allocator, ui.shaper);
    if (!state || !box) {
        return ElementResult::Failure(!state ? state.Error() : box.Error());
    }

    ChoiceState& values = *state.Value();
    Array<StringView> options(allocator_);
    for (const Text& option : cell.options) {
        auto added = values.labels.TryPushBack(option.Clone());
        added = added ? options.TryPushBack(option.SourcePattern()) : Move(added);
        if (!added) {
            return ElementResult::Failure(added.Error());
        }
    }

    values.cell = Move(cell);
    values.cell.options = {};
    values.box = box.Value();
    const WeakPtr<ChoiceState> weak = state.Value();
    auto made = box.Value()->Initialize(
        {.options = options.View(),
         .selected = values.Selected(),
         .fontSize = ui.fontSize,
         .onSelectionChanged = ui::TextComboBox::SelectionHandler::CreateLambda(
             [weak](int32 index, StringView, ui::SelectionCause) noexcept {
                 if (const SharedPtr<ChoiceState> self = weak.Lock()) {
                     self->Choose(index);
                 }
             }),
         .labelFor = ui::TextComboBox::LabelFactory::CreateLambda([weak](usize index) noexcept {
             const SharedPtr<ChoiceState> self = weak.Lock();
             return self && index < self->labels.Size() ? self->labels[index].Clone()
                                                        : Text::FromValue(StringView());
         }),
         .emptyText = values.cell.emptyText.Clone()});
    if (made) {
        made = Follow(box.Value(), MakeRefresh(state.Value()));
    }

    return made ? ElementResult::Success(Move(box.Value())) : ElementResult::Failure(made.Error());
}

AnimationCells::ElementResult AnimationCells::MakeButton(Allocator& allocator,
                                                         const InspectorRowUi& ui,
                                                         AnimationButtonCell&& cell) noexcept {
    using namespace animation_cells;
    auto state = SharedPtr<ButtonState>::TryMake(allocator_);
    auto button = SharedPtr<ui::Button>::TryMake(allocator, allocator);
    auto label = cell.text.IsBound() ? MakeLabel(allocator, ui)
                                     : Result<SharedPtr<ui::TextLabel>>::Success({});
    if (!state || !button || !label) {
        return ElementResult::Failure(ErrorCode::OutOfMemory);
    }

    auto content = MakeButtonContent(allocator, cell.icon, label.Value());
    if (!content) {
        return content;
    }

    ButtonState& values = *state.Value();
    values.text.text = Move(cell.text);
    values.text.shaper = ui.shaper;
    values.text.fontSize = ui.fontSize;
    values.text.label = label.Value();
    values.button = button.Value();
    const WeakPtr<ButtonState> weak = state.Value();
    auto made =
        button.Value()->Construct({.content = content.Value(),
                                   .horizontalAlignment = ui::StackAlignment::Center,
                                   .verticalAlignment = ui::StackAlignment::Center,
                                   .onClicked = Delegate<void()>::CreateLambda([weak]() noexcept {
                                       // 단추의 일이 화면을 다시 짓거나 메뉴를 닫을 수 있다.
                                       if (const SharedPtr<ButtonState> self = weak.Lock();
                                           self && IsEnabled(self->cell.enabled)) {
                                           self->cell.run.ExecuteIfBound();
                                       }
                                   })});
    if (made) {
        made = button.Value()->SetThemeStyle(ui::SimpleButtonStyleName, ui::SimpleButtonStyle);
    }

    if (made && cell.toolTip.IsBound()) {
        if (!label.Value()) {
            // 그림만 있는 단추의 이름이다.
            made = button.Value()->SetAccessibility(cell.toolTip.Execute(), {},
                                                    ui::AccessibleBehavior::Custom,
                                                    ui::AccessibleBehavior::Auto, false);
        }

        if (made) {
            made = SetToolTip(*button.Value(), allocator, ui, Move(cell.toolTip));
        }
    }

    values.cell = Move(cell);
    if (made) {
        made = Follow(button.Value(), MakeRefresh(state.Value()));
    }

    return made ? ElementResult::Success(Move(button.Value()))
                : ElementResult::Failure(made.Error());
}

Result<void> AnimationCells::SetToolTip(ui::Element& target, Allocator& allocator,
                                        const InspectorRowUi& ui,
                                        Delegate<Text()>&& text) noexcept {
    const Text description = text.Execute();
    auto shared = SharedPtr<Delegate<Text()>>::TryMake(allocator, Move(text));
    if (!shared) {
        return Result<void>::Failure(shared.Error());
    }

    // 툴팁은 target이 쥔다. target이 먼저 사라지지 않는다.
    return target.SetToolTipFactory(
        ui::Element::ToolTipFactory::CreateLambda([text = shared.Value(), shaper = ui.shaper,
                                                   target = &target, &allocator]() noexcept {
            return animation_cells::MakeToolTipElement(allocator, shaper, *target, text->Execute());
        }),
        description);
}

AnimationCells::ElementResult AnimationCells::MakeText(Allocator& allocator,
                                                       const InspectorRowUi& ui,
                                                       Delegate<Text()>&& text) noexcept {
    using namespace animation_cells;
    auto state = SharedPtr<TextState>::TryMake(allocator_);
    auto label = MakeLabel(allocator, ui);
    if (!state || !label) {
        return ElementResult::Failure(!state ? state.Error() : label.Error());
    }

    TextState& values = *state.Value();
    values.text = Move(text);
    values.shaper = ui.shaper;
    values.fontSize = ui.fontSize;
    values.label = label.Value();
    auto followed = Follow(label.Value(), MakeRefresh(state.Value()));
    return followed ? ElementResult::Success(Move(label.Value()))
                    : ElementResult::Failure(followed.Error());
}

} // namespace rocks::editor
