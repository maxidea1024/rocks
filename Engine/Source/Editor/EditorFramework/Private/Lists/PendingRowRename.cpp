#include <EditorFramework/Lists/PendingRowRename.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Lists/ListView.h>

namespace rocks::editor {

namespace pending_row_rename_file {

namespace {

// 새 행이 배치되기를 기다리는 프레임 수다(접힌 영역이면 생기지 않는다).
constexpr uint32 MaxFrames = 8;

} // namespace

} // namespace pending_row_rename_file

using namespace pending_row_rename_file;

PendingRowRename::PendingRowRename(FindEditor&& find) noexcept : find_(Move(find)) {
}

PendingRowRename::~PendingRowRename() noexcept {
    Cancel();
}

void PendingRowRename::Begin(const SharedPtr<ui::ListView>& list, uint32 row,
                             uint32 user) noexcept {
    Cancel();
    ui::Application* application = list ? ui::Application::Find(*list) : nullptr;
    auto timer = application != nullptr
                     ? application->StartFrameTimer(list, Delegate<void(double)>::CreateLambda(
                                                              [this](double) noexcept { Run(); }))
                     : Result<SharedPtr<ui::UiTimer>>::Failure(ErrorCode::NotReady);
    if (!timer) {
        Log::Warning(LogEditorFramework,
                     "The name of row {Row} could not be opened for editing: {Error}", row,
                     ErrorCodeName(timer.Error()));
        return;
    }

    timer_ = Move(timer.Value());
    list_ = list;
    row_ = row;
    user_ = user;
    frames_ = 0;
}

void PendingRowRename::Cancel() noexcept {
    // 타이머 콜백 안에서 놓아도 된다(다음 프레임부터 멈춘다).
    timer_.Reset();
    list_.Reset();
}

void PendingRowRename::Run() noexcept {
    ui::Application* const application = list_ ? ui::Application::Find(*list_) : nullptr;
    if (application == nullptr) {
        Cancel();
        return;
    }

    if (application->IsDragging(user_)) {
        Cancel();
        return;
    }

    if (application->HasAnyPointerCapture()) {
        return;
    }

    ui::InlineEditableText* editor = list_->IsRefreshPending() ? nullptr : find_.Execute(row_);
    if (editor == nullptr) {
        if (++frames_ > MaxFrames) {
            Log::Warning(LogEditorFramework, "List row {Row} is not visible and cannot be renamed",
                         row_);
            Cancel();
        }

        return;
    }

    const SharedPtr<ui::ListView> list = Move(list_);
    const uint32 user = user_;
    Cancel();
    if (auto focused = application->SetFocus(user, *list, ui::FocusCause::Direct); !focused) {
        Log::Warning(LogEditorFramework, "A list could not take the focus: {Error}",
                     ErrorCodeName(focused.Error()));
    }

    editor->EnterEditingMode(user);
}

} // namespace rocks::editor
