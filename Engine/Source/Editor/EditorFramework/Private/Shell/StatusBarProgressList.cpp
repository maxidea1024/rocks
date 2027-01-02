#include "StatusBarProgressList.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/Separator.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace {

// 막대와 Cancel 사이다.
constexpr float ProgressListCancelGap = 8.0f;

// 줄 사이 선의 두께다(UE SSeparator Thickness 1).
constexpr float ProgressListLineThickness = 1.0f;

} // namespace

StatusBarProgressList::StatusBarProgressList(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                                             const StatusBarProgressListStyle& style,
                                             const Text& cancelText,
                                             CancelAction&& onCancel) noexcept
    : allocator_(allocator), shaper_(Move(shaper)), style_(style), cancelText_(cancelText.Clone()),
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
    while (stack_->ChildCount() > 0) {
        if (!stack_->RemoveSlot(*stack_->ChildAt(stack_->ChildCount() - 1))) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }
    }

    rows_.Clear();
    for (usize index = 0; index < rows.Size(); ++index) {
        auto parts = MakeRow(rows[index]);
        if (!parts) {
            return Result<void>::Failure(parts.Error());
        }

        if (index > 0) {
            auto line = SharedPtr<ui::Separator>::TryMake(allocator_, allocator_);
            Result<void> added = line ? line.Value()->SetThickness(ProgressListLineThickness)
                                      : Result<void>::Failure(line.Error());
            if (added) {
                added = stack_->TryAddSlot(line.Value(), {.before = style_.rowSpacing});
            }

            if (!added) {
                return added;
            }
        }

        ui::StackSlot slot = ui::Auto;
        slot.before = index == 0 ? 0.0f : style_.rowSpacing / 2;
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
    Result<void> built = parts.line.Build(allocator_, shaper_, style_.barHeight);
    auto line = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    if (built && !line) {
        built = Result<void>::Failure(line.Error());
    }

    if (built) {
        built = line.Value()->TryAddSlot(parts.line.Root(), ui::Fill(1));
    }

    if (built && row.cancellable) {
        auto label = ui::MakeStyledLabel(allocator_, shaper_, cancelText_, ui::FontStyle{});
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
            built = line.Value()->TryAddSlot(cancel.Value(), cancelSlot);
        }

        parts.cancel = cancel.Value();
    }

    if (!built) {
        return Result<RowParts>::Failure(built.Error());
    }

    parts.root = line.Value();
    Refresh(parts, row);
    return Result<RowParts>::Success(Move(parts));
}

void StatusBarProgressList::Refresh(RowParts& parts, const BackgroundTaskRow& row) noexcept {
    // 문구가 없으면 제목이다(UE FStatusBarProgress DisplayText는 글 하나다).
    const bool hasMessage = row.message.IsValid() && !row.message.IsEmpty();
    parts.line.Show(hasMessage ? row.message : row.title, row.marquee, row.fraction);

    // 취소를 요청한 뒤에는 다시 누를 수 없다(UE SSlowTaskWidget GetCancelEnabledState).
    if (parts.cancel) {
        parts.cancel->SetEnabled(!row.cancelRequested);
    }
}

} // namespace rocks::editor
