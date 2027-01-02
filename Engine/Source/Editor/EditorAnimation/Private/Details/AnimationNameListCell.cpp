#include "AnimationNameListCell.h"

#include "AnimationCellParts.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <ToolElements/Controls/SearchableComboBox.h>
#include <ToolElements/PropertyGrid/PropertyGridConstants.h>

namespace rocks::editor {

namespace animation_name_list_cell {

using ElementResult = AnimationCells::ElementResult;

constexpr StringView NoneName = "None";

struct State {
    explicit State(Allocator& allocator) noexcept : allocator(allocator), items(allocator) {
    }

    Allocator& allocator;
    AnimationNameListCell cell;
    WeakPtr<ui::SearchableComboBox> box;
    // 보이는 항목이다. None은 빈 이름이다.
    Array<Name> items;
    int32 selected = -1;
    bool hasShown = false;

    Result<void> Collect(Optional<Name> current, Array<Name>& out) const noexcept {
        auto done = cell.list.Execute(out);
        if (done && cell.allowsNone) {
            done = out.TryInsert(Name{}, 0);
        }

        // 지금 값이 목록에 없어도 보인다.
        return done && current && !out.Contains(*current) ? out.TryInsert(*current, 0) : Move(done);
    }

    Result<void> Fill(ui::SearchableComboBox& combo, Span<const Name> names,
                      int32 choice) noexcept {
        Array<String> texts(allocator);
        Array<StringView> views(allocator);
        for (const Name name : names) {
            String text(allocator);
            Result<void> copied = Result<void>::Success();
            if (name.IsNone()) {
                copied = text.TryAssign(NoneName);
            } else {
                const auto lease = cell.names->Acquire(name);
                copied = lease ? text.TryAssign(lease.Value().View())
                               : Result<void>::Failure(lease.Error());
            }

            if (copied) {
                copied = texts.TryPushBack(Move(text));
            }

            if (!copied) {
                return copied;
            }
        }

        // 글이 다 모인 뒤에 가리켜야 주소가 바뀌지 않는다.
        for (const String& text : texts) {
            if (auto added = views.TryPushBack(text.View()); !added) {
                return added;
            }
        }

        const usize pinned = !names.IsEmpty() && names[0].IsNone() ? 1 : 0;
        return combo.SetOptions({.names = views.View(), .pinned = pinned, .selected = choice});
    }

    Result<void> Update(ui::SearchableComboBox& combo) noexcept {
        const Optional<Name> current = cell.read.Execute();
        Array<Name> next(allocator);
        if (auto collected = Collect(current, next); !collected) {
            return collected;
        }

        const int32 choice = current ? static_cast<int32>(next.Find(*current)) : -1;
        // 목록을 다시 두면 펼친 목록이 닫힌다.
        if (hasShown && choice == selected && next == items) {
            return Result<void>::Success();
        }

        if (auto filled = Fill(combo, next.View(), choice); !filled) {
            return filled;
        }

        items = Move(next);
        selected = choice;
        hasShown = true;
        return Result<void>::Success();
    }

    void Show() noexcept {
        if (const SharedPtr<ui::SearchableComboBox> combo = box.Lock()) {
            combo->SetEnabled(animation_cells::IsEnabled(cell.enabled));
            animation_cells::WarnNotShown(Update(*combo));
        }
    }

    void Choose(int32 index) noexcept {
        if (index < 0 || static_cast<usize>(index) >= items.Size()) {
            return;
        }

        // 쓰는 동안 목록이 바뀔 수 있다.
        const Name name = items[static_cast<usize>(index)];
        const Optional<Name> current = cell.read.Execute();
        selected = index;
        if (animation_cells::IsEnabled(cell.enabled) && (!current || *current != name)) {
            cell.write.Execute(name);
        }

        Show();
    }
};

} // namespace animation_name_list_cell

AnimationCells::ElementResult MakeNameListCell(AnimationCells& cells, Allocator& allocator,
                                               const InspectorRowUi& ui,
                                               AnimationNameListCell&& cell) noexcept {
    using namespace animation_name_list_cell;
    if (cell.names == nullptr || !cell.list.IsBound() || !cell.read.IsBound() ||
        !cell.write.IsBound()) {
        return ElementResult::Failure(ErrorCode::InvalidArgument);
    }

    auto state = SharedPtr<State>::TryMake(allocator, allocator);
    auto box =
        SharedPtr<ui::SearchableComboBox>::TryMake(allocator, allocator, ui.shaper, ui.platform);
    if (!state || !box) {
        return ElementResult::Failure(!state ? state.Error() : box.Error());
    }

    state.Value()->cell = Move(cell);
    state.Value()->box = box.Value();
    const WeakPtr<State> weak = state.Value();
    auto made = box.Value()->Construct(
        {.fontSize = ui.fontSize,
         .onSelectionChanged = Delegate<void(int32, ui::SelectionCause)>::CreateLambda(
             [weak](int32 index, ui::SelectionCause cause) noexcept {
                 const SharedPtr<State> self = weak.Lock();
                 // 코드가 고른 것은 사용자의 편집이 아니다.
                 if (self && cause != ui::SelectionCause::Direct) {
                     self->Choose(index);
                 }
             }),
         .emptyText = Text(ui::PropertyGridMultipleValues)});
    if (made) {
        // 목록이 상태를 쥔다. 목록을 비우면 남은 칸은 아무 일도 하지 않는다.
        made = cells.Follow(box.Value(), Delegate<void()>::CreateLambda(
                                             [self = state.Value()]() noexcept { self->Show(); }));
    }

    return made ? ElementResult::Success(Move(box.Value())) : ElementResult::Failure(made.Error());
}

} // namespace rocks::editor
