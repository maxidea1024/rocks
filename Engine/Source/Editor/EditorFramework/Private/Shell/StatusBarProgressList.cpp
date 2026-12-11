#include "StatusBarProgressList.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/ProgressBar.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace {

// 줄 안 제목·문구와 막대 사이(UE 메뉴 줄 SStatusBarProgressWidget — 글 아래 2)·막대와 Cancel
// 사이다.
constexpr float ProgressListLineGap = 2.0f;
constexpr float ProgressListCancelGap = 8.0f;

// text를 빈 글자도 보이게 묶는다. 실패는 Warning이고 앞 글자를 둔다.
void BindRowText(ui::TextLabel& label, const SharedPtr<ui::TextShaper>& shaper,
                 const Text& text) noexcept {
    if (auto bound = label.BindText(ui::BlankIfEmpty(text), shaper, ui::FontStyle{}); !bound) {
        Log::Warning(LogEditorFramework, "A progress list text could not be shown ({Error})",
                     ErrorCodeName(bound.Error()));
    }
}

} // namespace

StatusBarProgressList::StatusBarProgressList(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                                             const StatusBarProgressListStyle& style,
                                             StringView cancelText,
                                             CancelAction&& onCancel) noexcept
    : allocator_(allocator), shaper_(Move(shaper)), style_(style), cancelText_(cancelText),
      onCancel_(Move(onCancel)), rows_(allocator) {
}

Result<SharedPtr<ui::Element>> StatusBarProgressList::Build() noexcept {
    if (!shaper_ || !(style_.width > 0.0f) || !(style_.barHeight > 0.0f) ||
        !(style_.rowSpacing >= 0.0f)) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::InvalidArgument);
    }

    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto size = SharedPtr<ui::SizeBox>::TryMake(allocator_, allocator_);
    auto frame = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!stack || !size || !frame) {
        return Result<SharedPtr<ui::Element>>::Failure(!stack  ? stack.Error()
                                                       : !size ? size.Error()
                                                               : frame.Error());
    }

    Result<void> built = size.Value()->TryAddChild(stack.Value());
    if (built) {
        built = size.Value()->SetWidthOverride(style_.width);
    }

    if (built) {
        built = frame.Value()->Construct(
            ui::Frame::Args{.content = size.Value(), .padding = style_.padding});
    }

    if (built) {
        built = frame.Value()->SetStyleBrush(style_.background);
    }

    if (!built) {
        return Result<SharedPtr<ui::Element>>::Failure(built.Error());
    }

    stack_ = stack.Value();
    root_ = frame.Value();
    return Result<SharedPtr<ui::Element>>::Success(frame.Value());
}

ProgressTaskId StatusBarProgressList::RowTask(usize index) const noexcept {
    return index < rows_.Size() ? rows_[index].id : NoProgressTask;
}

bool StatusBarProgressList::CanCancel(usize index) const noexcept {
    return index < rows_.Size() && rows_[index].cancel && rows_[index].cancel->IsEnabled();
}

bool StatusBarProgressList::PressCancel(usize index) noexcept {
    if (!CanCancel(index)) {
        return false;
    }

    onCancel_.ExecuteIfBound(rows_[index].id);
    return true;
}

void StatusBarProgressList::Update(Span<const BackgroundTaskRow> rows) noexcept {
    if (!stack_) {
        return;
    }

    if (!SameTasks(rows)) {
        if (auto rebuilt = Rebuild(rows); !rebuilt) {
            Log::Warning(LogEditorFramework,
                         "The progress list could not list every task ({Error})",
                         ErrorCodeName(rebuilt.Error()));
        }

        return;
    }

    for (usize index = 0; index < rows_.Size(); ++index) {
        Refresh(rows_[index], rows[index]);
    }
}

bool StatusBarProgressList::SameTasks(Span<const BackgroundTaskRow> rows) const noexcept {
    if (rows.Size() != rows_.Size()) {
        return false;
    }

    for (usize index = 0; index < rows.Size(); ++index) {
        // 취소 가능 여부가 바뀌면 단추 유무가 바뀌므로 다시 짓는다.
        if (rows[index].id != rows_[index].id ||
            rows[index].cancellable != static_cast<bool>(rows_[index].cancel)) {
            return false;
        }
    }

    return true;
}

Result<void> StatusBarProgressList::Rebuild(Span<const BackgroundTaskRow> rows) noexcept {
    for (RowParts& parts : rows_) {
        (void)stack_->RemoveSlot(*parts.root);
    }

    rows_.Clear();
    for (usize index = 0; index < rows.Size(); ++index) {
        auto parts = MakeRow(rows[index]);
        if (!parts) {
            return Result<void>::Failure(parts.Error());
        }

        ui::StackSlot slot = ui::Auto;
        slot.before = index == 0 ? 0.0f : style_.rowSpacing;
        if (auto added = stack_->TryAddSlot(parts.Value().root, slot); !added) {
            return added;
        }

        if (auto kept = rows_.TryPushBack(Move(parts.Value())); !kept) {
            return kept;
        }
    }

    return Result<void>::Success();
}

Result<StatusBarProgressList::RowParts>
StatusBarProgressList::MakeRow(const BackgroundTaskRow& row) noexcept {
    RowParts parts;
    parts.id = row.id;
    auto title =
        ui::MakeStyledLabel(allocator_, shaper_, ui::BlankIfEmpty(row.title), ui::FontStyle{});
    auto message =
        ui::MakeStyledLabel(allocator_, shaper_, ui::BlankIfEmpty(row.message), ui::FontStyle{});
    auto bar = SharedPtr<ui::ProgressBar>::TryMake(allocator_, allocator_);
    auto barRow = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto column = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    if (!title || !message || !bar || !barRow || !column) {
        const ErrorCode error = !title     ? title.Error()
                                : !message ? message.Error()
                                : !bar     ? bar.Error()
                                : !barRow  ? barRow.Error()
                                           : column.Error();
        return Result<RowParts>::Failure(error);
    }

    Result<void> built =
        bar.Value()->Construct(ui::ProgressBar::Args{.desiredSize = Vec2{0.0f, style_.barHeight}});
    if (built) {
        ui::StackSlot barSlot = ui::Fill(1);
        barSlot.alignment = ui::StackAlignment::Center;
        built = barRow.Value()->TryAddSlot(bar.Value(), barSlot);
    }

    if (built && row.cancellable) {
        auto label =
            ui::MakeStyledLabel(allocator_, shaper_, Text::FromValue(cancelText_), ui::FontStyle{});
        auto cancel = SharedPtr<ui::Button>::TryMake(allocator_, allocator_);
        if (!label || !cancel) {
            return Result<RowParts>::Failure(!label ? label.Error() : cancel.Error());
        }

        const ProgressTaskId id = row.id;
        CancelAction* action = &onCancel_;
        built = cancel.Value()->Construct(
            ui::Button::Args{.content = label.Value(),
                             .onClicked = Delegate<void()>::CreateLambda(
                                 [action, id]() noexcept { action->ExecuteIfBound(id); })});
        if (built) {
            ui::StackSlot cancelSlot = ui::Auto;
            cancelSlot.before = ProgressListCancelGap;
            cancelSlot.alignment = ui::StackAlignment::Center;
            built = barRow.Value()->TryAddSlot(cancel.Value(), cancelSlot);
        }

        parts.cancel = cancel.Value();
    }

    if (built) {
        built = column.Value()->TryAddSlot(title.Value(), ui::Auto);
    }

    if (built) {
        ui::StackSlot messageSlot = ui::Auto;
        messageSlot.before = ProgressListLineGap;
        built = column.Value()->TryAddSlot(message.Value(), messageSlot);
    }

    if (built) {
        ui::StackSlot barRowSlot = ui::Auto;
        barRowSlot.before = ProgressListLineGap;
        built = column.Value()->TryAddSlot(barRow.Value(), barRowSlot);
    }

    if (!built) {
        return Result<RowParts>::Failure(built.Error());
    }

    parts.root = column.Value();
    parts.title = title.Value();
    parts.message = message.Value();
    parts.bar = bar.Value();
    Refresh(parts, row);
    return Result<RowParts>::Success(Move(parts));
}

void StatusBarProgressList::Refresh(RowParts& parts, const BackgroundTaskRow& row) noexcept {
    BindRowText(*parts.title, shaper_, row.title);
    // 문구가 없으면(제목뿐인 작업) 문구 줄을 접는다.
    const bool hasMessage = row.message.IsValid() && !row.message.IsEmpty();
    parts.message->SetVisibility(hasMessage ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    if (hasMessage) {
        BindRowText(*parts.message, shaper_, row.message);
    }

    parts.bar->SetMarquee(row.marquee);
    if (!row.marquee) {
        (void)parts.bar->SetValue(row.fraction);
    }

    // 취소를 요청한 뒤에는 다시 누를 수 없다(UE SSlowTaskWidget GetCancelEnabledState).
    if (parts.cancel) {
        parts.cancel->SetEnabled(!row.cancelRequested);
    }
}

} // namespace rocks::editor
