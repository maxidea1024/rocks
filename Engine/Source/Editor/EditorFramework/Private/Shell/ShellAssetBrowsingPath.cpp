#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <EditorFramework/Shell/ShellExtensions.h>

#include <Core/Diagnostics/Log.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Text/CommonText.h>

// 셸 에셋 브라우저 연결의 경로 대화상자 몫이다(Docs/Design/RocksStrata 38장 세부 5 — UE
// SDlgPickPath·SDlgPickAssetPath).
namespace rocks::editor {

namespace {

// 단추 번호다(OK, Cancel 순).
constexpr usize PathDialogOkButton = 0;

} // namespace

bool ShellAssetBrowsing::CanOpenPathDialog() const noexcept {
    return !pathDialogOpen_ && extensions_ != nullptr && extensions_->HasPathPicker() &&
           pickerArgs_.allocator != nullptr && pickerArgs_.assets != nullptr && pickerArgs_.shaper;
}

void ShellAssetBrowsing::KeepPathChoice(uint64 generation, StringView path, bool ready) noexcept {
    if (generation != pathGeneration_) {
        return;
    }

    if (auto kept = pathChoice_.TryAssign(path); !kept) {
        Log::Warning(LogEditorFramework, "The path dialog could not keep the chosen path ({Error})",
                     ErrorCodeName(kept.Error()));
        pathChoice_.Clear();
        ready = false;
    }

    pathReady_ = ready;
    if (auto dialog = pathDialog_.Lock()) {
        if (auto enabled = dialog->SetButtonEnabled(PathDialogOkButton, ready); !enabled) {
            Log::Warning(LogEditorFramework,
                         "The path dialog OK button could not be updated ({Error})",
                         ErrorCodeName(enabled.Error()));
        }
    }
}

void ShellAssetBrowsing::HandlePathDialogClosed(int32 result) noexcept {
    pathDialogOpen_ = false;
    // 닫힌 선택기는 창이 빠질 때까지 배치될 수 있다 — 그 알림은 다음 대화상자 상태를 덮지 않는다.
    ++pathGeneration_;
    PathDialogCallback done = Move(pathDone_);
    if (result != static_cast<int32>(PathDialogOkButton)) {
        Log::Info(LogEditorFramework, "The path dialog was canceled");
        return;
    }

    if (!pathReady_) {
        Log::Warning(LogEditorFramework, "The path dialog closed with OK but no usable path");
        return;
    }

    // 받는 쪽이 새 대화상자를 열 수 있으므로 경로를 옮겨 둔다.
    String chosen = Move(pathChoice_);
    pathChoice_ = String(allocator_);
    if (done.IsBound()) {
        done.Execute(chosen.View());
    }
}

Result<void> ShellAssetBrowsing::OpenPathDialog(const ui::Element& owner,
                                                const ShellPathDialogArgs& args,
                                                PathDialogCallback&& done) noexcept {
    if (pathDialogOpen_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!CanOpenPathDialog()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 선택기가 Initialize 끝에 처음 값을 알린다 — 그 전에 상태를 비운다(대화상자가 아직 없어 단추
    // 켜짐은 아래에서 처음 값으로 준다).
    pathChoice_.Clear();
    pathReady_ = false;
    pathDialog_ = {};
    ShellAssetBrowsing* self = this;
    const uint64 generation = ++pathGeneration_;
    PathPickerConfig config{
        .mode = args.mode, .initialFolder = args.defaultFolder, .initialName = args.defaultName};
    config.onChanged =
        PathPickerChanged::CreateLambda([self, generation](StringView path, bool ready) noexcept {
            self->KeepPathChoice(generation, path, ready);
        });
    // 이름 상자 Enter는 OK다(꺼져 있거나 닫힌 대화상자의 선택기면 아무것도 하지 않는다).
    config.onConfirmed = Delegate<void()>::CreateLambda([self, generation]() noexcept {
        if (generation != self->pathGeneration_) {
            return;
        }

        if (auto dialog = self->pathDialog_.Lock(); dialog && self->pathReady_) {
            (void)dialog->Close(static_cast<int32>(PathDialogOkButton));
        }
    });
    auto picker = extensions_->MakePathPicker(pickerArgs_, Move(config));
    if (!picker) {
        return Result<void>::Failure(picker.Error());
    }

    auto dialog = SharedPtr<ui::CustomDialog>::TryMake(allocator_, allocator_, pickerArgs_.shaper);
    if (!dialog) {
        return Result<void>::Failure(dialog.Error());
    }

    ui::CustomDialogButton buttons[] = {
        {.text = ui::CommonText::Ok,
         .role = ui::CustomDialogButtonRole::Confirm,
         .primary = true,
         .enabled = pathReady_},
        {.text = ui::CommonText::Cancel, .role = ui::CustomDialogButtonRole::Cancel}};
    auto ready = dialog.Value()->Initialize({.title = args.title.Clone(),
                                             .content = picker.Value(),
                                             .buttons = buttons,
                                             .useScrollBox = false,
                                             .clientSize = PathDialogSize});
    if (!ready) {
        return ready;
    }

    pathDialog_ = WeakPtr<ui::CustomDialog>(dialog.Value());
    auto shown = dialog.Value()->Show(
        owner, ui::CustomDialog::ClosedCallback::CreateLambda(
                   [self](int32 result) noexcept { self->HandlePathDialogClosed(result); }));
    if (!shown) {
        pathDialog_ = {};
        return shown;
    }

    pathDone_ = Move(done);
    pathDialogOpen_ = true;
    // 선택기가 처음 초점 자리를 FocusDelegate로 넘긴다(이름 방식이면 이름 상자).
    if (ui::Application* app = ui::Application::Find(*picker.Value())) {
        if (auto focused = app->SetFocus(0, picker.Value()); !focused) {
            Log::Debug(LogEditorFramework, "The path picker could not take focus ({Error})",
                       ErrorCodeName(focused.Error()));
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
