#include "AnimationCellParts.h"
#include "AnimationCells.h"

#include <Core/Move.h>
#include <ToolElements/PropertyGrid/PropertyGridConstants.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Controls/TextCommitReason.h>
#include <UiFramework/Controls/VectorInputBox.h>
#include <UiFramework/Controls/VectorInputOptions.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Text/PlainLabel.h>

// AnimationCells의 벡터 칸, 글 칸, 문제의 줄이다. 수명은 다른 칸과 같다: 목록이 상태를 쥐고, 상태와
// 요소는 서로를 약하게 가리킨다.
namespace rocks::editor {

namespace animation_blend_value_cells {

using namespace animation_cells;
using ElementResult = AnimationCells::ElementResult;

constexpr Vec2 IssueIconSize{14.0f, 14.0f};
constexpr float IssueIconGap = 4.0f;

struct VectorState {
    AnimationVectorCell cell;
    WeakPtr<ui::VectorInputBox> box;
    // 마지막으로 보인 값이다.
    Optional<double> shown[ui::MaxVectorComponents]{};
    DragSteps steps{};
    bool hasShown = false;

    Optional<double> Read(uint32 component) const noexcept {
        Optional<double> value = cell.read.Execute(component);
        if (value && !math::IsFinite(*value)) {
            value.Reset();
        }

        return value;
    }

    // 고치는 중이면 값이 밖에서 바뀐 축만 건드린다. reverts면 component의 남은 글도 버린다.
    void Show(Optional<uint32> reverts) noexcept {
        const SharedPtr<ui::VectorInputBox> vector = box.Lock();
        if (!vector) {
            return;
        }

        bool hasValue = false;
        for (uint32 component = 0; component < cell.componentCount; ++component) {
            const Optional<double> next = Read(component);
            hasValue = hasValue || next.HasValue();
            const bool isReverted = reverts && *reverts == component;
            if (hasShown && !isReverted && shown[component] == next) {
                continue;
            }

            shown[component] = next;
            auto done = vector->SetComponent(component, next);
            WarnNotShown(done ? vector->Entry(component)->RevertText() : Move(done));
        }

        hasShown = true;
        vector->SetEnabled(hasValue && IsEnabled(cell.enabled));
    }

    void Change(uint32 component, double value) noexcept {
        const Optional<double> now = Read(component);
        if (now && IsEnabled(cell.enabled) && !IsSame(*now, value)) {
            cell.write.ExecuteIfBound(component, value);
            // 칸이 이미 보이는 수이므로 다시 넣지 않는다.
            shown[component] = Read(component);
        }
    }

    void Commit(uint32 component, double value) noexcept {
        Change(component, value);
        Show(component);
    }
};

struct TextBoxState {
    explicit TextBoxState(Allocator& memory) noexcept : allocator(memory), seen(memory) {
    }

    // isForced가 아니면 고치는 중인 글은 덮지 않는다.
    void Show(bool isForced) noexcept {
        const SharedPtr<ui::EditableTextBox> shown = box.Lock();
        if (!shown) {
            return;
        }

        shown->SetEnabled(IsEnabled(cell.enabled));
        ui::EditableText& editor = shown->Editor();
        const bool isNowMixed = IsMixed(cell.mixed);
        if (isNowMixed != isMixed) {
            isMixed = isNowMixed;
            WarnNotShown(
                editor.SetHintText(isMixed ? Text(ui::PropertyGridMultipleValues) : Text()));
        }

        String now(allocator);
        if (auto read = isMixed ? Result<void>::Success() : cell.read.Execute(now); !read) {
            WarnNotShown(read);
            return;
        }

        const bool keepsText = !isForced && editor.IsFocused() && editor.GetText() != seen.View();
        seen = Move(now);
        if (!keepsText && editor.GetText() != seen.View()) {
            WarnNotShown(editor.SetText(seen.View()));
        }

        // 고치는 중이어도 Esc는 지금 글로 돌아간다.
        editor.SetRevertText(seen.View());
    }

    void Commit(StringView text, ui::TextCommitReason reason) noexcept {
        // 초점을 잃으면 고치지 않았어도 확정이 온다. 그 사이 밖에서 바뀐 글을 되쓰지 않는다.
        if (reason != ui::TextCommitReason::Cleared && text != seen.View() &&
            IsEnabled(cell.enabled)) {
            cell.write.ExecuteIfBound(text);
        }

        Show(true);
    }

    Allocator& allocator;
    AnimationTextCell cell;
    WeakPtr<ui::EditableTextBox> box;
    // 마지막으로 보인 글이다.
    String seen;
    bool isMixed = false;
};

} // namespace animation_blend_value_cells

AnimationCells::ElementResult AnimationCells::MakeVector(Allocator& allocator,
                                                         const InspectorRowUi& ui,
                                                         AnimationVectorCell&& cell) noexcept {
    using namespace animation_blend_value_cells;
    auto state = SharedPtr<VectorState>::TryMake(allocator_);
    auto box = SharedPtr<ui::VectorInputBox>::TryMake(allocator, allocator, ui.shaper, ui.platform);
    if (!state || !box) {
        return ElementResult::Failure(!state ? state.Error() : box.Error());
    }

    ui::VectorInputBox& vector = *box.Value();
    auto ready = vector.Initialize(
        ui.fontSize,
        {.componentCount = cell.componentCount, .allowSpin = true, .colorAxisLabels = true});
    if (ready) {
        ready = vector.SetFractionalDigits(0, NumberDigits);
    }

    // 벡터 칸은 처음에 1씩 움직인다. 수 하나의 칸처럼 소수로 움직이게 한다.
    if (ready) {
        ready = vector.SetSpinDelta(0.0);
        vector.SetLinearDeltaSensitivity(0);
    }

    // 값이 없는 축은 여러 값이 섞인 것이 아니라 아직 모르는 것이다.
    for (uint32 component = 0; ready && component < cell.componentCount; ++component) {
        ready = vector.Entry(component)->SetUndeterminedText(ui::BlankIfEmpty(Text()));
    }

    if (!ready) {
        return ElementResult::Failure(ready.Error());
    }

    const WeakPtr<VectorState> weak = state.Value();
    vector.SetOnComponentChanged(Delegate<void(uint32, double)>::CreateLambda(
        [weak](uint32 component, double value) noexcept {
            if (const SharedPtr<VectorState> self = weak.Lock()) {
                self->Change(component, value);
            }
        }));
    vector.SetOnComponentCommitted(
        Delegate<void(uint32, double, ui::SpinCommitReason)>::CreateLambda(
            [weak](uint32 component, double value, ui::SpinCommitReason) noexcept {
                if (const SharedPtr<VectorState> self = weak.Lock()) {
                    self->Commit(component, value);
                }
            }));
    vector.SetOnDragBegin(Delegate<void(uint32)>::CreateLambda([weak](uint32) noexcept {
        if (const SharedPtr<VectorState> self = weak.Lock()) {
            self->steps.Begin(self->cell.drag);
        }
    }));
    vector.SetOnDragEnd(
        Delegate<void(uint32, double)>::CreateLambda([weak](uint32, double) noexcept {
            if (const SharedPtr<VectorState> self = weak.Lock()) {
                self->steps.End(self->cell.drag);
            }
        }));
    for (uint32 component = 0; component < cell.componentCount; ++component) {
        vector.Entry(component)->Spin()->SetOnDragCanceled(
            Delegate<void()>::CreateLambda([weak]() noexcept {
                if (const SharedPtr<VectorState> self = weak.Lock()) {
                    self->steps.isCanceled = true;
                }
            }));
    }

    state.Value()->cell = Move(cell);
    state.Value()->box = box.Value();
    auto followed = Follow(
        box.Value(),
        Delegate<void()>::CreateLambda([state = state.Value()]() noexcept { state->Show({}); }));
    return followed ? ElementResult::Success(Move(box.Value()))
                    : ElementResult::Failure(followed.Error());
}

AnimationCells::ElementResult AnimationCells::MakeTextBox(Allocator& allocator,
                                                          const InspectorRowUi& ui,
                                                          AnimationTextCell&& cell) noexcept {
    using namespace animation_blend_value_cells;
    auto state = SharedPtr<TextBoxState>::TryMake(allocator_, allocator_);
    auto box = SharedPtr<ui::EditableTextBox>::TryMake(allocator, allocator, ui.shaper, ui.platform,
                                                       false);
    if (!state || !box) {
        return ElementResult::Failure(!state ? state.Error() : box.Error());
    }

    if (auto ready = box.Value()->Initialize(
            {}, ui::FontStyle{.typeface = cell.isBold ? ui::Typeface::Bold : ui::Typeface::Regular,
                              .size = ui.fontSize});
        !ready) {
        return ElementResult::Failure(ready.Error());
    }

    const WeakPtr<TextBoxState> weak = state.Value();
    ui::EditableText& editor = box.Value()->Editor();
    editor.SetRevertTextOnEscape(true);
    editor.SetOnTextCommitted(Delegate<void(StringView, ui::TextCommitReason)>::CreateLambda(
        [weak](StringView text, ui::TextCommitReason reason) noexcept {
            if (const SharedPtr<TextBoxState> self = weak.Lock()) {
                self->Commit(text, reason);
            }
        }));
    state.Value()->cell = Move(cell);
    state.Value()->box = box.Value();
    auto followed = Follow(
        box.Value(),
        Delegate<void()>::CreateLambda([state = state.Value()]() noexcept { state->Show(false); }));
    return followed ? ElementResult::Success(Move(box.Value()))
                    : ElementResult::Failure(followed.Error());
}

AnimationCells::ElementResult AnimationCells::MakeIssue(Allocator& allocator,
                                                        const InspectorRowUi& ui,
                                                        Delegate<Text()>&& reason) noexcept {
    using namespace animation_blend_value_cells;
    auto icon = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    auto line =
        SharedPtr<ui::StackPanel>::TryMake(allocator, allocator, ui::StackDirection::Horizontal);
    auto text = MakeText(allocator, ui, Move(reason));
    if (!icon || !line || !text) {
        return ElementResult::Failure(!text ? text.Error() : ErrorCode::OutOfMemory);
    }

    icon.Value()->SetDesiredSize(IssueIconSize);
    auto made = icon.Value()->SetStyleBrush(
        ui::StyleBrush::Svg(ui::icons::Error, IssueIconSize, ui::ThemeSlot::Error));
    made = made ? line.Value()->TryAddSlot(icon.Value(), {.after = IssueIconGap,
                                                          .alignment = ui::StackAlignment::Center})
                : Move(made);
    made = made ? line.Value()->TryAddSlot(text.Value(), {.rule = ui::StackSizeRule::Fill,
                                                          .alignment = ui::StackAlignment::Center})
                : Move(made);
    return made ? ElementResult::Success(Move(line.Value())) : ElementResult::Failure(made.Error());
}

} // namespace rocks::editor
