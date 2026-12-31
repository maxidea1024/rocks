#include "AnimationNamePicker.h"

#include "../EditorAnimationLog.h"
#include "AnimationNamePickerRows.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Input/InputTypes.h>
#include <Localization/Loc.h>
#include <UiCore/KeyEvent.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Lists/ListView.h>

namespace rocks::editor {

namespace animation_name_picker {

constexpr float RowHeight = 22.0f;
constexpr float SearchPadding = 4.0f;

constexpr TextLiteral SearchHint =
    Loc("AnimationNames.Picker.Search", "Search or enter a new name");

} // namespace animation_name_picker

AnimationNamePicker::AnimationNamePicker(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                                         ui::Platform platform) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), platform_(platform),
      names_(allocator), filter_(allocator), rows_(allocator) {
}

AnimationNamePicker::~AnimationNamePicker() noexcept = default;

Result<void> AnimationNamePicker::Initialize(Array<String>&& names, Calls&& calls) noexcept {
    if (stack_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_ || !calls.verify.IsBound() || !calls.picked.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    names_ = Move(names);
    calls_ = Move(calls);
    if (auto collected = CollectRows(); !collected) {
        return collected;
    }

    return BuildParts();
}

Result<void> AnimationNamePicker::BuildParts() noexcept {
    using namespace animation_name_picker;
    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto search = SharedPtr<ui::SearchBox>::TryMake(allocator_, allocator_, shaper_, platform_);
    auto source = SharedPtr<AnimationNamePickerRows>::TryMake(allocator_, allocator_, *this);
    if (!stack || !search || !source) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto list = SharedPtr<ui::ListView>::TryMake(allocator_, allocator_, *source.Value());
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    // 목록이 글자를 바로 따라온다.
    auto ready =
        search.Value()->Initialize({.hint = Text(SearchHint),
                                    .fontSize = ui::NormalFontSize,
                                    .delayChanges = false,
                                    .onTextChanged = Delegate<void(StringView)>::CreateLambda(
                                        [this](StringView text) noexcept { SetFilter(text); })});
    if (ready) {
        search.Value()->Box()->Editor().SetOnKeyPreview(
            Delegate<ui::KeyReply(const ui::KeyEvent&)>::CreateLambda(
                [this](const ui::KeyEvent& key) noexcept { return PreviewKey(key); }));
        ready = list.Value()->SetRowHeight(RowHeight);
    }

    ready = ready ? stack.Value()->TryAddSlot(search.Value(),
                                              ui::StackSlot{.before = SearchPadding,
                                                            .after = SearchPadding,
                                                            .crossBefore = SearchPadding,
                                                            .crossAfter = SearchPadding})
                  : Move(ready);
    ready = ready ? stack.Value()->TryAddSlot(list.Value(), ui::Fill(1)) : Move(ready);
    ready = ready ? TryAddChild(stack.Value()) : Move(ready);
    if (!ready) {
        return ready;
    }

    list.Value()->SetRowStyle(ui::DefaultSimpleTableRowStyle());
    list.Value()->SetSelectionMode(ui::ListSelectionMode::Single);
    list.Value()->SetOnItemClicked(Delegate<void(uint64)>::CreateLambda(
        [this](uint64 key) noexcept { Pick(AnimationNamePickerRows::RowOf(key)); }));
    stack_ = stack.Value();
    search_ = search.Value();
    source_ = source.Value();
    list_ = list.Value();
    return Result<void>::Success();
}

// ---- 거르기 ----

void AnimationNamePicker::SetFilter(StringView text) noexcept {
    const StringView wanted = text.TrimAscii();
    if (!list_ || filter_.View() == wanted) {
        return;
    }

    auto done = filter_.TryAssign(wanted);
    done = done ? CollectRows() : Move(done);
    if (!done) {
        Log::Warning(LogEditorAnimation, "The list of names could not be filtered: {Error}",
                     ErrorCodeName(done.Error()));
        filter_.Clear();
        rows_.Clear();
        canCreate_ = false;
    }

    list_->ClearSelection();
    list_->Refresh();
    if (!filter_.View().IsEmpty() && RowCount() > 0) {
        // 있는 이름을 새로 만들지 않게 있는 것부터다.
        Highlight(canCreate_ && !rows_.IsEmpty() ? 1 : 0);
    } else if (auto scrolled = list_->SetScrollOffset(0); !scrolled) {
        Log::Warning(LogEditorAnimation, "The list of names could not scroll to its top: {Error}",
                     ErrorCodeName(scrolled.Error()));
    }

    InvalidateLayout();
}

Result<void> AnimationNamePicker::CollectRows() noexcept {
    rows_.Clear();
    canCreate_ = false;
    bool exists = false;
    for (usize index = 0; index < names_.Size(); ++index) {
        const StringView name = names_[index].View();
        exists = exists || EqualsIgnoringAsciiCase(name, filter_.View());
        if (!filter_.View().IsEmpty() && !name.Contains(filter_.View())) {
            continue;
        }

        if (auto added = rows_.TryPushBack(static_cast<uint32>(index)); !added) {
            return added;
        }
    }

    const bool isNew = !filter_.View().IsEmpty() && !exists;
    const Text problem = isNew ? calls_.verify.Execute(filter_.View()) : Text();
    canCreate_ = isNew && problem.IsEmpty();
    ShowProblem(problem);
    return Result<void>::Success();
}

void AnimationNamePicker::ShowProblem(const Text& problem) noexcept {
    if (!search_) {
        return;
    }

    if (auto shown = search_->Box()->SetError(problem); !shown) {
        Log::Warning(LogEditorAnimation, "The problem of a new name could not be shown: {Error}",
                     ErrorCodeName(shown.Error()));
    }
}

StringView AnimationNamePicker::NameAt(usize row) const noexcept {
    if (IsCreateRow(row)) {
        return filter_.View();
    }

    return row < RowCount() ? names_[rows_[row - (canCreate_ ? 1 : 0)]].View() : StringView();
}

// ---- 강조와 고르기 ----

ui::KeyReply AnimationNamePicker::PreviewKey(const ui::KeyEvent& key) noexcept {
    if (key.input.type != input::InputEventType::KeyDown) {
        return ui::KeyReply::Unhandled();
    }

    if (key.input.key == input::Key::Up || key.input.key == input::Key::Down) {
        MoveHighlight(key.input.key == input::Key::Up ? -1 : 1);
        return ui::KeyReply::Handled();
    }

    if (key.input.key != input::Key::Enter) {
        return ui::KeyReply::Unhandled();
    }

    if (!key.input.repeat) {
        PickHighlighted();
    }

    return ui::KeyReply::Handled();
}

usize AnimationNamePicker::Highlighted() const noexcept {
    const Optional<uint64> key = list_ ? list_->SelectedKey() : Optional<uint64>();
    return key ? AnimationNamePickerRows::RowOf(*key) : IndexNone;
}

void AnimationNamePicker::Highlight(usize row) noexcept {
    list_->ClearSelection();
    auto shown = list_->SetItemSelection(AnimationNamePickerRows::KeyOf(row), true);
    shown = shown ? list_->ScrollIndexIntoView(static_cast<uint32>(row)) : Move(shown);
    if (!shown) {
        Log::Warning(LogEditorAnimation, "A name could not be highlighted: {Error}",
                     ErrorCodeName(shown.Error()));
    }
}

void AnimationNamePicker::MoveHighlight(int32 step) noexcept {
    const int64 count = static_cast<int64>(RowCount());
    if (count == 0 || !list_) {
        return;
    }

    const usize now = Highlighted();
    const int64 next = now == IndexNone ? (step > 0 ? 0 : count - 1)
                                        : static_cast<int64>(now) + static_cast<int64>(step);
    Highlight(static_cast<usize>(math::Clamp(next, int64{0}, count - 1)));
}

void AnimationNamePicker::PickHighlighted() noexcept {
    if (const usize row = Highlighted(); row != IndexNone) {
        Pick(row);
    }
}

void AnimationNamePicker::Pick(usize row) noexcept {
    if (row >= RowCount()) {
        return;
    }

    // 받는 쪽이 메뉴를 닫아 이 요소를 트리에서 뗄 수 있다. 부르는 동안 자신을 쥔다.
    const SharedPtr<ui::Element> keep =
        Parent() != nullptr ? Parent()->FindChild(this) : SharedPtr<ui::Element>();
    calls_.picked.Execute(NameAt(row));
}

ui::SearchBox* AnimationNamePicker::Search() const noexcept {
    return search_.Get();
}

SharedPtr<ui::Element> AnimationNamePicker::FocusDelegate() const noexcept {
    return search_;
}

Vec2 AnimationNamePicker::ComputeDesiredSize(float) const noexcept {
    return Size;
}

Result<void> AnimationNamePicker::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    return stack_ ? stack_->ArrangeIfNeeded(
                        geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}))
                  : Result<void>::Success();
}

} // namespace rocks::editor
